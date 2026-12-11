#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "orchid/ast.hpp"

namespace orchid {

class Interpreter;
class Value;
struct Env;  // a scope at run time (defined in the interpreter)

// ---------- Heap objects ----------

struct Cons;
struct Tuple;
struct Record;
struct Ctor;
struct Function;
struct Ref;
struct Lazy;

// A list is a chain of cons cells. `head == nullptr` is the empty list.
struct List {
  std::shared_ptr<Cons> head;
};

// ---------- Releasing values ----------

// A value can be nested very deeply or be very long (a list with a million items, or a
// chain of a million `Some`). The default destructors would recurse and overflow the
// stack. The functions below keep the recursion shallow: after a fixed depth, they put
// the rest in a list and free it later in a loop.
namespace detail {
constexpr unsigned kMaxReleaseDepth = 64;
unsigned& release_depth();
void push_pending(std::shared_ptr<const void> p);
void drain_pending();

template <class T>
void release(std::shared_ptr<T>& p) {
  if (!p) return;
  if (p.use_count() > 1) {
    p.reset();
    return;
  }
  if (release_depth() >= kMaxReleaseDepth) {
    push_pending(std::move(p));
    return;
  }
  ++release_depth();
  p.reset();
  --release_depth();
  if (release_depth() == 0) drain_pending();
}
}  // namespace detail

// ---------- Value ----------

// A value of an Orchid program. A Value is small and cheap to copy. Heap objects are shared.
// Lists, tuples, records and constructor values never change after they are made. Only a
// `Ref` (and a mutable variable) changes.
//
// A Value that holds a function or a lazy value points into the code of the interpreter
// that made it. A Value must not live longer than that interpreter.
class Value {
 public:
  // The order is the order of the alternatives in `Data`.
  enum class Kind : uint8_t {
    Unit,
    Bool,
    Int,
    Float,
    String,
    List,
    Tuple,
    Record,
    Ctor,
    Function,
    Ref,
    Lazy
  };

  Value() = default;  // unit

  static Value unit() { return Value(); }
  static Value boolean(bool b);
  static Value integer(int64_t i);
  static Value real(double d);
  static Value string(std::string s);
  static Value empty_list();
  static Value list(std::vector<Value> items);
  static Value from_list(List l);
  static Value cons(Value head, const List& tail);
  static Value tuple(std::vector<Value> items);
  static Value record(std::vector<std::pair<std::string, Value>> fields);
  static Value ctor(std::string name);             // a constructor without an argument
  static Value ctor(std::string name, Value arg);  // a constructor with an argument
  static Value ref(Value content);
  static Value function(std::shared_ptr<Function> f);
  static Value lazy(std::shared_ptr<Lazy> l);

  Kind kind() const { return static_cast<Kind>(data_.index()); }
  bool is_unit() const { return kind() == Kind::Unit; }
  bool is_bool() const { return kind() == Kind::Bool; }
  bool is_int() const { return kind() == Kind::Int; }
  bool is_float() const { return kind() == Kind::Float; }
  bool is_number() const { return is_int() || is_float(); }
  bool is_string() const { return kind() == Kind::String; }
  bool is_list() const { return kind() == Kind::List; }
  bool is_tuple() const { return kind() == Kind::Tuple; }
  bool is_record() const { return kind() == Kind::Record; }
  bool is_ctor() const { return kind() == Kind::Ctor; }
  bool is_function() const { return kind() == Kind::Function; }
  bool is_ref() const { return kind() == Kind::Ref; }
  bool is_lazy() const { return kind() == Kind::Lazy; }

  // The as_* functions need the right kind. Check with is_* first.
  bool as_bool() const { return std::get<bool>(data_); }
  int64_t as_int() const { return std::get<int64_t>(data_); }
  double as_float() const { return std::get<double>(data_); }
  double as_number() const { return is_int() ? static_cast<double>(as_int()) : as_float(); }
  const std::string& as_string() const { return *std::get<StringPtr>(data_); }
  const List& as_list() const { return std::get<List>(data_); }
  Tuple& as_tuple() const { return *std::get<std::shared_ptr<Tuple>>(data_); }
  Record& as_record() const { return *std::get<std::shared_ptr<Record>>(data_); }
  Ctor& as_ctor() const { return *std::get<std::shared_ptr<Ctor>>(data_); }
  const std::shared_ptr<Function>& as_function() const {
    return std::get<std::shared_ptr<Function>>(data_);
  }
  Ref& as_ref() const { return *std::get<std::shared_ptr<Ref>>(data_); }
  const std::shared_ptr<Lazy>& as_lazy() const { return std::get<std::shared_ptr<Lazy>>(data_); }

  // The items of a list, in order.
  std::vector<Value> list_items() const;

  // Frees the content in a way that cannot overflow the stack, and makes this value unit.
  void release();

 private:
  using StringPtr = std::shared_ptr<const std::string>;
  using Data = std::variant<std::monostate, bool, int64_t, double, StringPtr, List,
                            std::shared_ptr<Tuple>, std::shared_ptr<Record>, std::shared_ptr<Ctor>,
                            std::shared_ptr<Function>, std::shared_ptr<Ref>, std::shared_ptr<Lazy>>;
  Data data_;
};

struct Cons {
  Value head;
  List tail;
  ~Cons();
};

struct Tuple {
  std::vector<Value> items;
  ~Tuple();
};

struct Record {
  std::vector<std::pair<std::string, Value>> fields;
  const Value* find(std::string_view name) const;
  ~Record();
};

struct Ctor {
  std::string name;
  bool has_arg = false;
  Value arg;
  ~Ctor();
};

struct Ref {
  Value value;
  ~Ref();
};

// A value that is computed when it is first needed (`lazy e`, then `force`).
struct Lazy {
  enum class State : uint8_t { Pending, Forcing, Done };
  State state = State::Pending;
  const ast::Expr* expr = nullptr;  // the code, while Pending
  std::shared_ptr<Env> env;         // the scope of the code, while Pending
  Value value;                      // the result, when Done
  ~Lazy();
};

// The type of the C++ function behind a built-in function. It gets exactly `arity`
// arguments. To report an error, call `interp.fail(...)` and return any value.
using BuiltinFn = std::function<Value(Interpreter&, std::vector<Value>&)>;

// A function value: a closure (code from a script), a built-in (C++ code), or a constructor
// used as a function. Arguments that are already given (partial application) are in `bound`.
struct Function : std::enable_shared_from_this<Function> {
  enum class Kind : uint8_t { Closure, Builtin, Constructor };

  Kind kind = Kind::Closure;
  std::string name;  // for messages and stack traces
  size_t arity = 0;  // all parameters, including the bound ones
  std::vector<Value> bound;

  // For a closure:
  const std::vector<ast::Param>* params = nullptr;
  const ast::Expr* body = nullptr;
  std::shared_ptr<Env> env;  // the scope where the function was made (null at top level)
  bool binds_self = false;   // a local recursive function: the call binds `name` to itself
  std::shared_ptr<Function> original;  // set in a partial application of a `binds_self` function

  // For a built-in:
  BuiltinFn fn;

  ~Function();
};

// ---------- Text and comparison ----------

// How a value looks in a program: strings have quotes. For example `[1, "a"]`.
std::string show_value(const Value& v);
// How a value looks in output: a string is the text itself. Lists and tuples use show_value
// for their items.
std::string display_value(const Value& v);
// A float as text that reads back to the same number, and always has `.` or `e`: "3.0", "0.1".
std::string format_float(double d);
// The name of the type of a value: "int", "string", "list", "function", ...
std::string type_name(const Value& v);
// For error messages: `int 5`, `string "ab"`, `list [1, 2]`, `a function`, `Some 1`.
std::string describe_value(const Value& v);

enum class Equality : uint8_t { Equal, NotEqual, Incomparable };
// Structural equality (like `==` in a script). An int and a float with the same number
// are equal. Functions and lazy values cannot be compared. A value that is nested too
// deeply is also Incomparable.
Equality values_equal(const Value& a, const Value& b);

}  // namespace orchid
