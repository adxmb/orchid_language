#pragma once

// Semantic types.
//
// `ast::Type` is what the user wrote. `Ty` is what the type checker, the standard library,
// and the C++ host API work with. One representation serves all three, so a signature
// written in C++ or in the library means the same as an annotation in a script.
//
// Status: this header is the design for step 2. Nothing here changes how programs run.

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "orchid/ast.hpp"
#include "orchid/diagnostics.hpp"

namespace orchid {

class Ty;
using TyPtr = std::shared_ptr<const Ty>;

// ---------- Primitive types ----------

// `Number` is the family of all numeric types. `Int` and `Float` are its members.
// To add a member later (Int32, UInt8, Float32, ...), add a value here and update the three
// functions below. No other code needs to know the list of members.
enum class Prim : uint8_t { Unit, Bool, String, Int, Float, Number };

bool is_numeric(Prim p);                // Int, Float, Number
bool numeric_fits(Prim from, Prim to);  // a `from` value is a member of `to` (Int fits Number)
Prim numeric_join(Prim a, Prim b);      // the type of `a + b`: (Int, Int) -> Int,
                                        // (Int, Float) -> Float, (Number, _) -> Number

// ---------- Types ----------

// An immutable type. Create types with the static functions. Types are shared, so copying a
// TyPtr is cheap.
class Ty {
 public:
  enum class Kind : uint8_t {
    Dyn,    // dyn: any value. It matches every type (see `compatible`).
    Prim,   // unit, bool, string, int, float, number
    Con,    // a named type with arguments: int list, 'a option, person, (int, string) result
    Fun,    // from -> to (functions are curried: a -> b -> c is a -> (b -> c))
    Tuple,  // int * string
    Var     // an inference variable, or a quantified variable inside a Scheme
  };

  Kind kind() const { return kind_; }

  // Kind::Prim
  Prim prim() const { return prim_; }
  // Kind::Con: the name. User types and built-in types (list, option, ref, result, thunk) both
  // use Con. A type is identified by its name, so `type a = {x : int}` and `type b = {x : int}`
  // are different types.
  const std::string& name() const { return name_; }
  // Kind::Con: the type arguments. Kind::Tuple: the elements. Kind::Fun: {from, to}.
  const std::vector<TyPtr>& args() const { return args_; }
  const TyPtr& from() const { return args_[0]; }
  const TyPtr& to() const { return args_[1]; }
  // Kind::Var
  uint32_t var() const { return var_; }

  static TyPtr dyn();
  static TyPtr prim(Prim p);
  static TyPtr con(std::string name, std::vector<TyPtr> args = {});
  static TyPtr fun(TyPtr from, TyPtr to);
  static TyPtr fun(const std::vector<TyPtr>& params, TyPtr result);  // curried
  static TyPtr tuple(std::vector<TyPtr> elems);
  static TyPtr variable(uint32_t id);

  // Shortcuts for the built-in types.
  static TyPtr unit();
  static TyPtr boolean();
  static TyPtr string();
  static TyPtr integer();
  static TyPtr real();  // float
  static TyPtr number();
  static TyPtr list(TyPtr item);
  static TyPtr option(TyPtr item);
  static TyPtr ref(TyPtr item);
  static TyPtr thunk(TyPtr item);  // the type of `lazy e`
  static TyPtr result(TyPtr ok, TyPtr error);

 private:
  Ty() = default;
  static std::shared_ptr<Ty> make(Kind kind);
  Kind kind_ = Kind::Dyn;
  Prim prim_ = Prim::Unit;
  uint32_t var_ = 0;
  std::string name_;
  std::vector<TyPtr> args_;
};

// A type with quantified variables, for example `('a -> 'b) -> 'a list -> 'b list`.
// The variables in `vars` are the ones that can be replaced by any type.
struct Scheme {
  std::vector<uint32_t> vars;
  TyPtr type;
};

// The type as text, in Orchid syntax: `int list`, `int -> string`, `int * string`,
// `('a -> 'b) -> 'a list -> 'b list`. Variables are named 'a, 'b, ... in order of
// appearance. Used in error messages.
std::string to_string(const Ty& t);
std::string to_string(const Scheme& s);

// ---------- Declared types ----------

// One constructor of a variant type: `Circle of float`.
struct VariantDef {
  std::string name;
  TyPtr arg;  // null when the constructor has no argument
};
struct FieldDef {
  std::string name;
  TyPtr type;
};

// A type that a program (or the host) declares, or a built-in type.
// Parameters are the variables 0 .. arity-1 inside `variants` and `fields`.
struct TypeDef {
  std::string name;
  size_t arity = 0;
  bool is_builtin = false;
  bool is_record = false;
  std::vector<VariantDef> variants;  // `type t = A | B of int`
  std::vector<FieldDef> fields;      // `type t = { a : int }`
};

// What a constructor like `Some` or `Circle` means.
struct ConstructorInfo {
  std::string name;
  std::string type_name;  // the type that it makes: "option", "shape"
  Scheme scheme;          // Some: 'a -> 'a option. None: 'a option. Circle: float -> shape
  bool has_arg = false;
};

// All type names and constructors that a piece of code can use. A new TypeEnv has the
// built-in types: unit, bool, string, int, float, number, dyn, list, option, ref, result,
// thunk, and the constructors None, Some, Ok, Error.
class TypeEnv {
 public:
  TypeEnv();

  // Returns false when the name is already used (the caller reports the error).
  bool add_type(TypeDef def);

  const TypeDef* find_type(std::string_view name) const;
  const ConstructorInfo* find_constructor(std::string_view name) const;

 private:
  std::map<std::string, TypeDef, std::less<>> types_;
  std::map<std::string, ConstructorInfo, std::less<>> constructors_;
};

// ---------- Unification ----------

// Inference variables and what they stand for. Used by the type checker (step 5). Types stay
// immutable. The Unifier keeps a separate table of what each variable is bound to, so a
// failed unification can be undone.
class Unifier {
 public:
  TyPtr fresh();  // a new, unbound variable

  // Makes `a` and `b` equal by binding variables. `dyn` matches anything without binding.
  // Returns false when two known types conflict. Then no variable changes.
  bool unify(const TyPtr& a, const TyPtr& b);

  // Replaces every bound variable by what it stands for.
  TyPtr resolve(const TyPtr& t) const;

  // Turns ALL the unbound variables of `t` into quantified variables.
  // This is not yet the full Hindley-Milner rule. It is correct for a closed top-level type,
  // such as a signature. The type checker's `let` needs two more rules:
  // - Do not quantify a variable that the surrounding environment still uses.
  // - The value restriction: generalise only when the bound expression is a value
  //   (`fun`, a constant, a constructor applied to values). `ref []` has the type
  //   `'a list ref`, and quantifying `'a` would make the cell unsafe.
  // A later change will add an environment (and the value test) to this function.
  Scheme generalise(const TyPtr& t) const;
  // Replaces the quantified variables by fresh ones.
  TyPtr instantiate(const Scheme& s);

 private:
  TyPtr prune(const TyPtr& t) const;  // follows bound variables at the top only
  bool occurs(uint32_t var, const TyPtr& t) const;
  bool unify_in(const TyPtr& a, const TyPtr& b, std::vector<uint32_t>& trail);

  std::vector<TyPtr> bindings_;  // index = variable id; null = unbound
};

// ---------- Compatibility (gradual typing) ----------

// Can a value of type `from` be used where `to` is expected?
enum class Compat : uint8_t {
  Yes,         // always: no run-time check
  NeedsCheck,  // maybe: the type checker inserts a run-time check (dyn -> int, number -> int)
  No           // never: a type error
};

// Rules (both types must be resolved first):
// - `to` is dyn: Yes. `from` is dyn: NeedsCheck, except when `to` is dyn too.
// - A variable on either side: Yes. (The unifier decides later.)
// - Equal primitives: Yes. A member fits its family (int -> number): Yes.
//   A family to a member (number -> int): NeedsCheck.
// - int -> float: Yes, and the value is converted to a float (as in mixed arithmetic).
//   This holds only for the value itself. Inside a list, a tuple, a function or another
//   constructed type it is No, because the whole structure would need a copy
//   (`int list` is not a `float list`).
//   float -> int: No. Nothing converts a float to an int without a call that says so.
// - Con with the same name and arity: compare the arguments one by one. The worst result wins.
//   `ref` is the exception: its argument is compared both ways, because a `ref` is read and
//   written (`int ref` -> `number ref` needs a check).
// - Fun: the parameter is compared the other way round (contravariant), the result as it is.
// - Tuple: the same length, then one by one.
// - Anything else: No.
Compat compatible(const Ty& from, const Ty& to);

// ---------- From syntax ----------

// Names of type variables ('a) in one declaration or signature, and the variable for each.
using TyVarNames = std::map<std::string, TyPtr>;

// Converts a type that the user wrote. Reports unknown names, wrong numbers of arguments,
// and so on, as diagnostics. An error gives `dyn`, so that one mistake does not cause many
// more. A new 'a is added to `vars` as a fresh variable from `unifier`.
TyPtr from_syntax(const ast::Type& type, const TypeEnv& env, Unifier& unifier, TyVarNames& vars,
                  std::vector<Diagnostic>& diagnostics);

// Reads a signature in Orchid syntax and quantifies its variables. This is how the standard
// library and the host API describe functions:
//
//   parse_signature("('a -> 'b) -> 'a list -> 'b list", env)
//
// Returns nothing when the text is not a valid type. `error` (if not null) says why.
std::optional<Scheme> parse_signature(std::string_view text, const TypeEnv& env,
                                      std::string* error = nullptr);

}  // namespace orchid