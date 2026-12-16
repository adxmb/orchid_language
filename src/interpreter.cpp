#include "orchid/interpreter.hpp"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <unordered_map>
#include <utility>

#include "builtins.hpp"
#include "orchid/parser.hpp"

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace orchid {

using namespace ast;

// ---------- Scopes ----------

struct Slot {
  const std::string* name;  // points into the syntax tree, or into a Function
  Value value;
  bool is_mut;
};

struct Env {
  std::shared_ptr<Env> parent;
  std::vector<Slot> slots;

  ~Env() {
    for (Slot& s : slots) s.value.release();
    detail::release(parent);
  }
};

namespace {

using EnvPtr = std::shared_ptr<Env>;

Slot* find_slot(Env* env, const std::string& name) {
  for (; env != nullptr; env = env->parent.get()) {
    for (size_t i = env->slots.size(); i-- > 0;)
      if (*env->slots[i].name == name) return &env->slots[i];
  }
  return nullptr;
}

std::string join_path(const std::vector<std::string>& module, const std::string& name) {
  std::string out;
  for (const std::string& m : module) out += m + ".";
  return out + name;
}

std::string module_name(const std::vector<std::string>& module) {
  std::string out;
  for (size_t i = 0; i < module.size(); ++i) out += (i ? "." : "") + module[i];
  return out;
}

// ---------- Integer arithmetic with overflow checks ----------

constexpr int64_t kMin = std::numeric_limits<int64_t>::min();
constexpr int64_t kMax = std::numeric_limits<int64_t>::max();

bool add_overflows(int64_t a, int64_t b, int64_t& r) {
  if ((b > 0 && a > kMax - b) || (b < 0 && a < kMin - b)) return true;
  r = a + b;
  return false;
}
bool sub_overflows(int64_t a, int64_t b, int64_t& r) {
  if ((b < 0 && a > kMax + b) || (b > 0 && a < kMin + b)) return true;
  r = a - b;
  return false;
}
bool mul_overflows(int64_t a, int64_t b, int64_t& r) {
  if (a > 0) {
    if (b > 0 ? a > kMax / b : b < kMin / a) return true;
  } else if (a < 0) {
    if (b > 0 ? a < kMin / b : (b != 0 && b < kMax / a)) return true;
  }
  r = a * b;
  return false;
}

// The address of the current stack frame. It is only used to measure how much stack the
// script uses. (The address of a local variable is not good for this, because an address
// sanitizer can move locals to a different memory area.)
uintptr_t stack_position() {
#if defined(_MSC_VER)
  return reinterpret_cast<uintptr_t>(_AddressOfReturnAddress());
#else
  return reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
#endif
}

struct TailCall {
  const Expr* body = nullptr;
  EnvPtr env;
  std::string function;  // for the stack trace
};

}  // namespace

// ---------- The interpreter state ----------

struct Interpreter::Impl {
  struct GlobalSlot {
    Value value;
    bool is_mut = false;
  };

  explicit Impl(Interpreter& owner) : self(owner) {
    ctors = {{"None", false}, {"Some", true}, {"Ok", true}, {"Error", true}};
    out = [](std::string_view text) { std::fwrite(text.data(), 1, text.size(), stdout); };
  }

  Interpreter& self;
  std::unordered_map<std::string, GlobalSlot> globals;
  std::unordered_map<std::string, std::unordered_map<std::string, Value>> modules;
  std::unordered_map<std::string, bool> ctors;     // name -> takes an argument
  std::vector<std::shared_ptr<Program>> programs;  // the code must live as long as the values
  std::function<void(std::string_view)> out;
  Limits limits;

  uintptr_t stack_base = 0;  // the stack position where the host called the interpreter
  int entries = 0;           // how many host calls are active (a built-in can call back)
  std::vector<StackFrame> frames;
  std::optional<RuntimeError> error;
  // An exit request is an `error` (so that everything stops the same way), with an exit code.
  // It is turned into `RunResult::exit_code` at the end of the run.
  std::optional<int> exit_code;
  Span call_span;  // the call that is running now, for errors in built-in functions

  // ---- Errors ----

  Value fail(const Span& span, std::string message) {
    if (!error) {
      RuntimeError e;
      e.message = std::move(message);
      e.span = span;
      e.trace.assign(frames.rbegin(), frames.rend());
      error = std::move(e);
    }
    return Value();
  }

  void request_exit(const Span& span, int code) {
    if (error) return;  // the first stop counts
    exit_code = code;
    fail(span, "the script asked to exit with code " + std::to_string(code));
  }

  // Marks the place where the host calls the interpreter. The stack budget counts from
  // the outermost entry.
  struct EntryScope {
    Impl& m;
    explicit EntryScope(Impl& impl) : m(impl) {
      if (m.entries++ == 0) {
        m.stack_base = stack_position();
        // A new outermost call starts clean. An error from an earlier call is gone, unless
        // the host read it with `take_error()` first.
        m.error.reset();
        m.exit_code.reset();
        m.frames.clear();
      }
    }
    ~EntryScope() { --m.entries; }
  };

  bool out_of_stack() const {
    uintptr_t here = stack_position();
    size_t used = static_cast<size_t>(here > stack_base ? here - stack_base : stack_base - here);
    return used > limits.max_stack_bytes;
  }

  struct FrameScope {
    Impl& m;
    bool active = false;
    explicit FrameScope(Impl& impl) : m(impl) {}
    ~FrameScope() {
      if (active) m.frames.pop_back();
    }
    void enter(const std::string& function, const Span& site) {
      if (active)
        m.frames.back() = StackFrame{function, site};  // a tail call replaces the frame
      else
        m.frames.push_back(StackFrame{function, site});
      active = true;
    }
  };

  // ---- Functions ----

  std::shared_ptr<Function> make_closure(std::string name, const std::vector<Param>* params,
                                         const Expr* body, EnvPtr env, bool binds_self) {
    auto f = std::make_shared<Function>();
    f->kind = Function::Kind::Closure;
    f->name = std::move(name);
    f->params = params;
    f->arity = params->size();
    f->body = body;
    f->env = std::move(env);
    f->binds_self = binds_self;
    return f;
  }

  EnvPtr make_call_env(const std::shared_ptr<Function>& f, std::vector<Value>& args) {
    auto env = std::make_shared<Env>();
    env->parent = f->env;
    env->slots.reserve(args.size() + 1);
    if (f->binds_self) {
      std::shared_ptr<Function> target = f->original ? f->original : f;
      env->slots.push_back(Slot{&target->name, Value::function(target), false});
    }
    for (size_t i = 0; i < args.size(); ++i)
      env->slots.push_back(Slot{&(*f->params)[i].name, std::move(args[i]), false});
    return env;
  }

  // Gives the arguments to a function value. It returns true when the call is complete
  // (the result is in `result`, or an error is set). It returns false when the call is a
  // closure call that is ready to run: `tail` has the body and the scope, and the caller
  // runs them (and can do that as a tail call).
  bool apply_step(Value fv, std::vector<Value> args, const Span& site, Value& result,
                  TailCall& tail) {
    for (;;) {
      if (!fv.is_function()) {
        result = fail(site, "cannot call " + describe_value(fv) + "; it is not a function");
        return true;
      }
      std::shared_ptr<Function> f = fv.as_function();
      size_t have = f->bound.size() + args.size();
      if (have < f->arity) {  // partial application
        auto partial = std::make_shared<Function>(*f);
        partial->original = f->original ? f->original : f;
        for (Value& a : args) partial->bound.push_back(std::move(a));
        result = Value::function(std::move(partial));
        return true;
      }
      size_t need = f->arity - f->bound.size();
      std::vector<Value> call_args = f->bound;
      for (size_t i = 0; i < need; ++i) call_args.push_back(args[i]);
      bool last = args.size() == need;
      std::vector<Value> rest;
      if (!last) rest.assign(args.begin() + static_cast<std::ptrdiff_t>(need), args.end());

      switch (f->kind) {
        case Function::Kind::Builtin:
          call_span = site;
          result = f->fn(self, call_args);
          if (error) {
            result = Value();
            return true;
          }
          break;
        case Function::Kind::Constructor:
          result = Value::ctor(f->name, std::move(call_args[0]));
          break;
        case Function::Kind::Closure: {
          EnvPtr env = make_call_env(f, call_args);
          if (last) {
            tail.body = f->body;
            tail.env = std::move(env);
            tail.function = f->name;
            return false;
          }
          result = run_tail(f->name, f->body, std::move(env), site);
          if (error) return true;
          break;
        }
      }
      if (last) return true;
      fv = std::move(result);  // the result must be a function that takes the other arguments
      args = std::move(rest);
    }
  }

  Value run_tail(const std::string& function, const Expr* body, EnvPtr env, const Span& site) {
    frames.push_back(StackFrame{function, site});
    Value v = eval(body, std::move(env));
    frames.pop_back();
    return v;
  }

  Value apply_value(Value fv, std::vector<Value> args, const Span& site) {
    Value result;
    TailCall tail;
    if (apply_step(std::move(fv), std::move(args), site, result, tail)) return result;
    return run_tail(tail.function, tail.body, std::move(tail.env), site);
  }

  // ---- Lazy values ----

  Value force_lazy(const std::shared_ptr<Lazy>& l, const Span& span) {
    if (l->state == Lazy::State::Done) return l->value;
    if (l->state == Lazy::State::Forcing)
      return fail(span, "this lazy value needs its own value to compute its value");
    l->state = Lazy::State::Forcing;
    EnvPtr env = l->env;
    Value v = eval(l->expr, std::move(env));
    if (error) {
      l->state = Lazy::State::Pending;
      return Value();
    }
    l->value = v;
    l->state = Lazy::State::Done;
    l->expr = nullptr;
    detail::release(l->env);
    return v;
  }

  // ---- Operators ----

  Value arithmetic(BinaryOp op, const Value& a, const Value& b, const Span& span) {
    if (!a.is_number() || !b.is_number()) {
      std::string message = "cannot use '" + std::string(to_string(op)) + "' with " +
                            describe_value(a) + " and " + describe_value(b);
      if (op == BinaryOp::Add && a.is_string() && b.is_string())
        message += "; to join strings, use '^'";
      return fail(span, message);
    }
    if (a.is_int() && b.is_int()) {
      int64_t x = a.as_int(), y = b.as_int(), r = 0;
      switch (op) {
        case BinaryOp::Add:
          if (add_overflows(x, y, r))
            return fail(span,
                        "integer overflow in " + std::to_string(x) + " + " + std::to_string(y));
          return Value::integer(r);
        case BinaryOp::Sub:
          if (sub_overflows(x, y, r))
            return fail(span,
                        "integer overflow in " + std::to_string(x) + " - " + std::to_string(y));
          return Value::integer(r);
        case BinaryOp::Mul:
          if (mul_overflows(x, y, r))
            return fail(span,
                        "integer overflow in " + std::to_string(x) + " * " + std::to_string(y));
          return Value::integer(r);
        case BinaryOp::Div:
          if (y == 0) return fail(span, "division by zero");
          if (x == kMin && y == -1)
            return fail(span, "integer overflow in " + std::to_string(x) + " / -1");
          return Value::integer(x / y);
        case BinaryOp::Mod:
          if (y == 0) return fail(span, "division by zero");
          if (y == -1) return Value::integer(0);
          return Value::integer(x % y);
        default: break;
      }
    }
    if (op == BinaryOp::Mod)
      return fail(
          span, "'mod' needs two ints, but got " + describe_value(a) + " and " + describe_value(b));
    double x = a.as_number(), y = b.as_number();
    switch (op) {
      case BinaryOp::Add: return Value::real(x + y);
      case BinaryOp::Sub: return Value::real(x - y);
      case BinaryOp::Mul: return Value::real(x * y);
      case BinaryOp::Div: return Value::real(x / y);
      default: return Value();
    }
  }

  Value comparison(BinaryOp op, const Value& a, const Value& b, const Span& span) {
    int order = 0;  // -1, 0, 1
    if (a.is_int() && b.is_int()) {
      order = a.as_int() < b.as_int() ? -1 : (a.as_int() > b.as_int() ? 1 : 0);
    } else if (a.is_number() && b.is_number()) {
      double x = a.as_number(), y = b.as_number();
      if (x != x || y != y) return Value::boolean(false);  // nan is not ordered
      order = x < y ? -1 : (x > y ? 1 : 0);
    } else if (a.is_string() && b.is_string()) {
      int c = a.as_string().compare(b.as_string());
      order = c < 0 ? -1 : (c > 0 ? 1 : 0);
    } else {
      return fail(span, "cannot compare " + describe_value(a) + " and " + describe_value(b) +
                            " with '" + std::string(to_string(op)) + "'");
    }
    switch (op) {
      case BinaryOp::Less: return Value::boolean(order < 0);
      case BinaryOp::Greater: return Value::boolean(order > 0);
      case BinaryOp::LessEq: return Value::boolean(order <= 0);
      default: return Value::boolean(order >= 0);
    }
  }

  Value binary(BinaryOp op, const Value& a, const Value& b, const Span& span) {
    switch (op) {
      case BinaryOp::Add:
      case BinaryOp::Sub:
      case BinaryOp::Mul:
      case BinaryOp::Div:
      case BinaryOp::Mod: return arithmetic(op, a, b, span);
      case BinaryOp::Eq:
      case BinaryOp::NotEq: {
        Equality r = values_equal(a, b);
        if (r == Equality::Incomparable)
          return fail(span, "cannot compare " + describe_value(a) + " and " + describe_value(b) +
                                " with '" + std::string(to_string(op)) +
                                "'; functions and lazy values cannot be compared");
        return Value::boolean((r == Equality::Equal) == (op == BinaryOp::Eq));
      }
      case BinaryOp::Less:
      case BinaryOp::Greater:
      case BinaryOp::LessEq:
      case BinaryOp::GreaterEq: return comparison(op, a, b, span);
      case BinaryOp::Cons:
        if (!b.is_list())
          return fail(span,
                      "the right side of '::' must be a list, but it is " + describe_value(b));
        return Value::cons(a, b.as_list());
      case BinaryOp::Append: {
        if (!a.is_list() || !b.is_list())
          return fail(span, "'@' needs two lists, but got " + describe_value(a) + " and " +
                                describe_value(b));
        List result = b.as_list();
        std::vector<Value> items = a.list_items();
        for (size_t i = items.size(); i-- > 0;) result = Value::cons(items[i], result).as_list();
        return Value::from_list(std::move(result));
      }
      case BinaryOp::Concat:
        if (!a.is_string() || !b.is_string())
          return fail(span, "'^' needs two strings, but got " + describe_value(a) + " and " +
                                describe_value(b) + "; to join other values, use \"${x}\"");
        return Value::string(a.as_string() + b.as_string());
      case BinaryOp::And:
      case BinaryOp::Or: break;  // handled in eval, with short-circuit
    }
    return Value();
  }

  // ---- Patterns ----

  bool match_pattern(const Pattern& p, const Value& v, Env& out_scope) {
    if (std::holds_alternative<PWild>(p.node)) return true;
    if (const auto* n = std::get_if<PVar>(&p.node)) {
      out_scope.slots.push_back(Slot{&n->name, v, false});
      return true;
    }
    if (std::holds_alternative<PUnit>(p.node)) return v.is_unit();
    if (const auto* n = std::get_if<PBool>(&p.node)) return v.is_bool() && v.as_bool() == n->value;
    if (const auto* n = std::get_if<PInt>(&p.node)) return v.is_int() && v.as_int() == n->value;
    if (const auto* n = std::get_if<PFloat>(&p.node))
      return v.is_float() && v.as_float() == n->value;
    if (const auto* n = std::get_if<PString>(&p.node))
      return v.is_string() && v.as_string() == n->value;
    if (const auto* n = std::get_if<PCon>(&p.node)) {
      if (!v.is_ctor()) return false;
      const Ctor& c = v.as_ctor();
      if (c.name != n->name) return false;
      if (n->arg) return c.has_arg && match_pattern(*n->arg, c.arg, out_scope);
      return !c.has_arg;
    }
    if (const auto* n = std::get_if<PTuple>(&p.node)) {
      if (!v.is_tuple()) return false;
      const auto& items = v.as_tuple().items;
      if (items.size() != n->elems.size()) return false;
      for (size_t i = 0; i < items.size(); ++i)
        if (!match_pattern(*n->elems[i], items[i], out_scope)) return false;
      return true;
    }
    if (const auto* n = std::get_if<PList>(&p.node)) {
      if (!v.is_list()) return false;
      const Cons* cell = v.as_list().head.get();
      for (const PatternPtr& elem : n->elems) {
        if (cell == nullptr || !match_pattern(*elem, cell->head, out_scope)) return false;
        cell = cell->tail.head.get();
      }
      return cell == nullptr;
    }
    if (const auto* n = std::get_if<PCons>(&p.node)) {
      if (!v.is_list() || v.as_list().head == nullptr) return false;
      const Cons& cell = *v.as_list().head;
      return match_pattern(*n->head, cell.head, out_scope) &&
             match_pattern(*n->tail, Value::from_list(cell.tail), out_scope);
    }
    if (const auto* n = std::get_if<PRecord>(&p.node)) {
      if (!v.is_record()) return false;
      for (const PRecord::Field& f : n->fields) {
        const Value* field = v.as_record().find(f.name);
        if (field == nullptr) return false;
        if (f.pattern) {
          if (!match_pattern(*f.pattern, *field, out_scope)) return false;
        } else {
          out_scope.slots.push_back(Slot{&f.name, *field, false});
        }
      }
      return true;
    }
    if (const auto* n = std::get_if<PAnnot>(&p.node))
      return match_pattern(*n->pattern, v, out_scope);
    return false;
  }

  // ---- Variables and assignment ----

  Value lookup(const EVar& n, Env* env, const Span& span) {
    if (!n.module.empty()) {
      auto m = modules.find(module_name(n.module));
      if (m != modules.end()) {
        auto f = m->second.find(n.name);
        if (f != m->second.end()) return f->second;
      }
      return fail(span, "unknown name '" + join_path(n.module, n.name) + "'");
    }
    if (Slot* s = find_slot(env, n.name)) return s->value;
    auto g = globals.find(n.name);
    if (g != globals.end()) return g->second.value;
    return fail(span, "unknown name '" + n.name + "'");
  }

  Value assign(const EAssign& n, const EnvPtr& env, const Span& span) {
    Value v = eval(n.value.get(), env);
    if (error) return Value();
    const Expr& target = *n.target;
    if (const auto* var = std::get_if<EVar>(&target.node)) {
      Value* slot = nullptr;
      bool is_mut = false;
      if (Slot* s = find_slot(env.get(), var->name)) {
        slot = &s->value;
        is_mut = s->is_mut;
      } else if (auto g = globals.find(var->name); g != globals.end()) {
        slot = &g->second.value;
        is_mut = g->second.is_mut;
      }
      if (slot == nullptr) return fail(target.span, "unknown name '" + var->name + "'");
      if (is_mut) {
        *slot = std::move(v);
      } else if (slot->is_ref()) {
        slot->as_ref().value = std::move(v);
      } else {
        return fail(target.span, "cannot assign to '" + var->name + "', because it is " +
                                     describe_value(*slot) + "; use 'let mut' or a ref (ref x)");
      }
      return Value();
    }
    if (const auto* field = std::get_if<EField>(&target.node)) {
      Value object = eval(field->object.get(), env);
      if (error) return Value();
      if (!object.is_record())
        return fail(target.span,
                    "cannot read field '" + field->name + "' of " + describe_value(object));
      const Value* f = object.as_record().find(field->name);
      if (f == nullptr) return fail(target.span, "the record has no field '" + field->name + "'");
      if (!f->is_ref())
        return fail(target.span, "cannot assign to the field '" + field->name +
                                     "', because it is not a ref; records do not change");
      f->as_ref().value = std::move(v);
      return Value();
    }
    return fail(span, "cannot assign to this expression");
  }

  // ---- Records ----

  Value make_record(const ERecord& n, const EnvPtr& env, const Span& span) {
    std::vector<std::pair<std::string, Value>> fields;
    if (n.base) {
      Value base = eval(n.base.get(), env);
      if (error) return Value();
      if (!base.is_record())
        return fail(span, "'with' needs a record, but got " + describe_value(base));
      fields = base.as_record().fields;
    }
    for (const ERecord::Field& f : n.fields) {
      Value v = eval(f.value.get(), env);
      if (error) return Value();
      bool found = false;
      for (auto& existing : fields) {
        if (existing.first == f.name) {
          existing.second = v;
          found = true;
          break;
        }
      }
      if (!found) {
        if (n.base) return fail(f.value->span, "the record has no field '" + f.name + "'");
        fields.emplace_back(f.name, std::move(v));
      }
    }
    return Value::record(std::move(fields));
  }

  // ---- Evaluation ----

  Value eval(const Expr* e, EnvPtr env) {
    if (out_of_stack())
      return fail(
          e->span,
          "the program is nested too deeply (it used more than " +
              std::to_string(limits.max_stack_bytes / 1024) +
              " KB of stack). Write a loop as a tail call, or ask the host to raise the limit");
    FrameScope frame(*this);

    for (;;) {
      if (error) return Value();
      const Span& span = e->span;

      if (const auto* n = std::get_if<EInt>(&e->node)) return Value::integer(n->value);
      if (const auto* n = std::get_if<EVar>(&e->node)) return lookup(*n, env.get(), span);

      if (const auto* n = std::get_if<EApply>(&e->node)) {
        Value fv = eval(n->fn.get(), env);
        if (error) return Value();
        std::vector<Value> args;
        args.reserve(n->args.size());
        for (const ExprPtr& a : n->args) {
          args.push_back(eval(a.get(), env));
          if (error) return Value();
        }
        Value result;
        TailCall tail;
        if (apply_step(std::move(fv), std::move(args), span, result, tail)) return result;
        frame.enter(tail.function,
                    span);  // a tail call: the frame is replaced, the stack does not grow
        e = tail.body;
        env = std::move(tail.env);
        continue;
      }

      if (const auto* n = std::get_if<EBinary>(&e->node)) {
        if (n->op == BinaryOp::And || n->op == BinaryOp::Or) {
          Value a = eval(n->lhs.get(), env);
          if (error) return Value();
          if (!a.is_bool())
            return fail(n->lhs->span, "'" + std::string(to_string(n->op)) +
                                          "' needs a bool, but got " + describe_value(a));
          if (a.as_bool() == (n->op == BinaryOp::Or)) return a;  // the result is known
          e = n->rhs.get();  // the result is the right side, which must be a bool
          Value b = eval(e, env);
          if (error) return Value();
          if (!b.is_bool())
            return fail(n->rhs->span, "'" + std::string(to_string(n->op)) +
                                          "' needs a bool, but got " + describe_value(b));
          return b;
        }
        Value a = eval(n->lhs.get(), env);
        if (error) return Value();
        Value b = eval(n->rhs.get(), env);
        if (error) return Value();
        return binary(n->op, a, b, span);
      }

      if (const auto* n = std::get_if<EIf>(&e->node)) {
        Value c = eval(n->cond.get(), env);
        if (error) return Value();
        if (!c.is_bool())
          return fail(n->cond->span, "'if' needs a bool, but got " + describe_value(c));
        if (c.as_bool()) {
          e = n->then_branch.get();
          continue;
        }
        if (!n->else_branch) return Value();
        e = n->else_branch.get();
        continue;
      }

      if (const auto* n = std::get_if<ELet>(&e->node)) {
        const Binding& b = n->binding;
        Value v;
        if (!b.params.empty()) {
          v = Value::function(make_closure(b.name, &b.params, b.body.get(), env, b.recursive));
        } else {
          v = eval(b.body.get(), env);
          if (error) return Value();
          if (b.recursive && v.is_function() && v.as_function()->kind == Function::Kind::Closure &&
              v.as_function()->bound.empty()) {
            v.as_function()->name =
                b.name;  // `let f = fn x -> ... f ...`: the function can call itself
            v.as_function()->binds_self = true;
          }
        }
        auto scope = std::make_shared<Env>();
        scope->parent = std::move(env);
        if (b.name != "_") scope->slots.push_back(Slot{&b.name, std::move(v), b.is_mut});
        env = std::move(scope);
        e = n->body.get();
        continue;
      }

      if (const auto* n = std::get_if<ESeq>(&e->node)) {
        for (size_t i = 0; i + 1 < n->exprs.size(); ++i) {
          eval(n->exprs[i].get(), env);
          if (error) return Value();
        }
        e = n->exprs.back().get();
        continue;
      }

      if (const auto* n = std::get_if<EMatch>(&e->node)) {
        Value scrutinee = eval(n->scrutinee.get(), env);
        if (error) return Value();
        auto scope = std::make_shared<Env>();
        scope->parent = env;
        const MatchCase* chosen = nullptr;
        for (const MatchCase& c : n->cases) {
          if (scope.use_count() > 1) {  // a closure kept the scope of the last try
            scope = std::make_shared<Env>();
            scope->parent = env;
          } else {
            scope->slots.clear();
          }
          if (!match_pattern(*c.pattern, scrutinee, *scope)) continue;
          if (c.guard) {
            Value g = eval(c.guard.get(), scope);
            if (error) return Value();
            if (!g.is_bool())
              return fail(c.guard->span,
                          "a 'when' guard needs a bool, but got " + describe_value(g));
            if (!g.as_bool()) continue;
          }
          chosen = &c;
          break;
        }
        if (chosen == nullptr)
          return fail(span, "no pattern matches the value " + show_value(scrutinee));
        env = std::move(scope);
        e = chosen->body.get();
        continue;
      }

      if (const auto* n = std::get_if<EAnnot>(&e->node)) {
        e = n->expr.get();  // type annotations are not checked yet
        continue;
      }

      return eval_simple(e, env);
    }
  }

  // The expressions that are not in tail position.
  Value eval_simple(const Expr* e, const EnvPtr& env) {
    const Span& span = e->span;
    if (std::holds_alternative<EUnit>(e->node)) return Value();
    if (const auto* n = std::get_if<EBool>(&e->node)) return Value::boolean(n->value);
    if (const auto* n = std::get_if<EFloat>(&e->node)) return Value::real(n->value);
    if (const auto* n = std::get_if<EString>(&e->node)) return Value::string(n->value);

    if (const auto* n = std::get_if<EInterp>(&e->node)) {
      std::string text = n->strings[0];
      for (size_t i = 0; i < n->exprs.size(); ++i) {
        Value v = eval(n->exprs[i].get(), env);
        if (error) return Value();
        text += display_value(v);
        text += n->strings[i + 1];
      }
      return Value::string(std::move(text));
    }

    if (const auto* n = std::get_if<ECon>(&e->node)) {
      auto c = ctors.find(n->name);
      if (!n->module.empty() || c == ctors.end())
        return fail(span, "unknown constructor '" + join_path(n->module, n->name) + "'");
      if (!c->second) return Value::ctor(n->name);
      auto f = std::make_shared<Function>();
      f->kind = Function::Kind::Constructor;
      f->name = n->name;
      f->arity = 1;
      return Value::function(std::move(f));
    }

    if (const auto* n = std::get_if<EField>(&e->node)) {
      Value object = eval(n->object.get(), env);
      if (error) return Value();
      if (!object.is_record())
        return fail(span, "cannot read the field '" + n->name + "' of " + describe_value(object));
      const Value* f = object.as_record().find(n->name);
      if (f == nullptr) return fail(span, "the record has no field '" + n->name + "'");
      return *f;
    }

    if (const auto* n = std::get_if<ELambda>(&e->node))
      return Value::function(make_closure("<fn>", &n->params, n->body.get(), env, false));

    if (const auto* n = std::get_if<EUnary>(&e->node)) {
      Value v = eval(n->operand.get(), env);
      if (error) return Value();
      switch (n->op) {
        case UnaryOp::Neg:
          if (v.is_int()) {
            if (v.as_int() == kMin)
              return fail(span, "integer overflow in -" + std::to_string(kMin));
            return Value::integer(-v.as_int());
          }
          if (v.is_float()) return Value::real(-v.as_float());
          return fail(span, "cannot negate " + describe_value(v));
        case UnaryOp::Not:
          if (!v.is_bool()) return fail(span, "'not' needs a bool, but got " + describe_value(v));
          return Value::boolean(!v.as_bool());
        case UnaryOp::Deref:
          if (!v.is_ref())
            return fail(span, "'!' needs a ref, but got " + describe_value(v) +
                                  "; a 'let mut' variable is read by its name");
          return v.as_ref().value;
      }
    }

    if (const auto* n = std::get_if<EAssign>(&e->node)) return assign(*n, env, span);

    if (const auto* n = std::get_if<ETuple>(&e->node)) {
      std::vector<Value> items;
      items.reserve(n->elems.size());
      for (const ExprPtr& x : n->elems) {
        items.push_back(eval(x.get(), env));
        if (error) return Value();
      }
      return Value::tuple(std::move(items));
    }

    if (const auto* n = std::get_if<EList>(&e->node)) {
      std::vector<Value> items;
      items.reserve(n->elems.size());
      for (const ExprPtr& x : n->elems) {
        items.push_back(eval(x.get(), env));
        if (error) return Value();
      }
      return Value::list(std::move(items));
    }

    if (const auto* n = std::get_if<ERecord>(&e->node)) return make_record(*n, env, span);

    if (const auto* n = std::get_if<ELazy>(&e->node)) {
      auto l = std::make_shared<Lazy>();
      l->expr = n->expr.get();
      l->env = env;
      return Value::lazy(std::move(l));
    }

    return fail(span, "this kind of expression cannot be run");
  }

  // ---- Programs ----

  void execute(const Program& program, RunResult& result) {
    EntryScope entry(*this);
    error.reset();
    exit_code.reset();
    frames.clear();

    // Types and top-level functions exist from the start, as the name checker assumes.
    for (const Item& item : program.items) {
      if (const auto* t = std::get_if<IType>(&item.node)) {
        for (const Variant& v : t->variants) ctors[v.name] = v.arg != nullptr;
      } else if (const auto* let = std::get_if<ILet>(&item.node)) {
        const Binding& b = let->binding;
        if (!b.recursive || b.name == "_") continue;
        Value f;
        if (!b.params.empty()) {
          f = Value::function(make_closure(b.name, &b.params, b.body.get(), nullptr, false));
        } else {
          f = eval(b.body.get(), nullptr);  // an `fn`: making a closure has no effect
          if (error) break;
          if (f.is_function()) f.as_function()->name = b.name;
        }
        globals[b.name] = GlobalSlot{std::move(f), false};
      }
    }

    for (const Item& item : program.items) {
      if (error) break;
      if (const auto* let = std::get_if<ILet>(&item.node)) {
        const Binding& b = let->binding;
        if (b.recursive) continue;  // created above
        Value v = eval(b.body.get(), nullptr);
        if (error) break;
        if (b.name != "_") globals[b.name] = GlobalSlot{std::move(v), b.is_mut};
      } else if (const auto* ex = std::get_if<IExpr>(&item.node)) {
        result.value = eval(ex->expr.get(), nullptr);
      }
    }
    if (error) {
      if (exit_code) {
        result.exit_code = exit_code;
      } else {
        result.error = std::move(error);
      }
      error.reset();
      exit_code.reset();
      result.value = Value();
    }
  }
};

// ---------- Public functions ----------

Interpreter::Interpreter() : impl_(std::make_unique<Impl>(*this)) { register_builtins(*this); }
Interpreter::~Interpreter() = default;

RunResult Interpreter::run(std::string_view source) {
  RunResult result;
  ParseResult parsed = parse(source);
  result.diagnostics = std::move(parsed.diagnostics);
  if (has_errors(result.diagnostics)) return result;

  auto program = std::make_shared<Program>(std::move(parsed.program));
  std::vector<Diagnostic> names = resolve(*program, resolve_options());
  result.diagnostics.insert(result.diagnostics.end(), names.begin(), names.end());
  if (has_errors(result.diagnostics)) return result;

  impl_->programs.push_back(program);
  impl_->execute(*program, result);
  return result;
}

void Interpreter::set_output(std::function<void(std::string_view)> sink) {
  impl_->out = std::move(sink);
}
Limits& Interpreter::limits() { return impl_->limits; }

ResolveOptions Interpreter::resolve_options() const {
  ResolveOptions options;
  for (const auto& g : impl_->globals) options.globals.insert(g.first);
  for (const auto& m : impl_->modules)
    for (const auto& f : m.second) options.modules[m.first].insert(f.first);
  return options;
}

void Interpreter::define_global(const std::string& name, Value value) {
  impl_->globals[name] = Impl::GlobalSlot{std::move(value), false};
}

namespace {
Value make_builtin(const std::string& name, size_t arity, BuiltinFn fn) {
  auto f = std::make_shared<Function>();
  f->kind = Function::Kind::Builtin;
  f->name = name;
  f->arity = arity;
  f->fn = std::move(fn);
  return Value::function(std::move(f));
}
}  // namespace

void Interpreter::define_function(const std::string& name, size_t arity, BuiltinFn fn) {
  define_global(name, make_builtin(name, arity, std::move(fn)));
}

void Interpreter::define_module_function(const std::string& module, const std::string& name,
                                         size_t arity, BuiltinFn fn) {
  impl_->modules[module][name] = make_builtin(module + "." + name, arity, std::move(fn));
}

std::optional<Value> Interpreter::global(const std::string& name) const {
  auto it = impl_->globals.find(name);
  if (it == impl_->globals.end()) return std::nullopt;
  return it->second.value;
}

Value Interpreter::call(const Value& fn, std::vector<Value> args) {
  Impl::EntryScope entry(*impl_);
  return impl_->apply_value(fn, std::move(args), impl_->call_span);
}

Value Interpreter::force(const Value& value) {
  if (!value.is_lazy()) return value;
  Impl::EntryScope entry(*impl_);
  return impl_->force_lazy(value.as_lazy(), impl_->call_span);
}

void Interpreter::fail(std::string message) { impl_->fail(impl_->call_span, std::move(message)); }
void Interpreter::request_exit(int code) { impl_->request_exit(impl_->call_span, code); }
std::optional<int> Interpreter::exit_code() const { return impl_->exit_code; }
bool Interpreter::failed() const { return impl_->error.has_value(); }
std::optional<RuntimeError> Interpreter::take_error() {
  std::optional<RuntimeError> e = std::move(impl_->error);
  impl_->error.reset();
  impl_->exit_code.reset();
  return e;
}
void Interpreter::write(std::string_view text) { impl_->out(text); }

void print_runtime_error(std::ostream& out, std::string_view filename, std::string_view source,
                         const RuntimeError& error) {
  print_diagnostic(out, filename, source, Diagnostic{Severity::Error, error.span, error.message});
  constexpr size_t kHead = 10, kTail = 5;
  const size_t n = error.trace.size();
  for (size_t i = 0; i < n; ++i) {
    if (n > kHead + kTail && i == kHead) {
      out << "  ... " << (n - kHead - kTail) << " more calls\n";
      i = n - kTail - 1;
      continue;
    }
    const StackFrame& f = error.trace[i];
    out << "  in '" << f.function << "' (called at " << filename << ':' << f.call_site.line << ':'
        << f.call_site.col << ")\n";
  }
}

}  // namespace orchid
