#include "orchid/types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

#include "orchid/parser.hpp"

namespace orchid {

// ---------- Numeric rules ----------

bool is_numeric(Prim p) { return p == Prim::Int || p == Prim::Float || p == Prim::Number; }

bool numeric_fits(Prim from, Prim to) {
  if (!is_numeric(from) || !is_numeric(to)) return false;
  return from == to || to == Prim::Number;
}

Prim numeric_join(Prim a, Prim b) {
  if (a == Prim::Number || b == Prim::Number) return Prim::Number;
  if (a == b) return a;
  return Prim::Float;  // one is Int and the other is Float
}

// ---------- Making types ----------

std::shared_ptr<Ty> Ty::make(Kind kind) {
  std::shared_ptr<Ty> t(new Ty());
  t->kind_ = kind;
  return t;
}

TyPtr Ty::dyn() {
  static const TyPtr t = make(Kind::Dyn);
  return t;
}

TyPtr Ty::prim(Prim p) {
  static const std::array<TyPtr, 6> table = [] {
    std::array<TyPtr, 6> a;
    for (size_t i = 0; i < a.size(); ++i) {
      std::shared_ptr<Ty> t = make(Kind::Prim);
      t->prim_ = static_cast<Prim>(i);
      a[i] = t;
    }
    return a;
  }();
  return table[static_cast<size_t>(p)];
}

TyPtr Ty::con(std::string name, std::vector<TyPtr> args) {
  std::shared_ptr<Ty> t = make(Kind::Con);
  t->name_ = std::move(name);
  t->args_ = std::move(args);
  return t;
}

TyPtr Ty::fun(TyPtr from, TyPtr to) {
  std::shared_ptr<Ty> t = make(Kind::Fun);
  t->args_ = {std::move(from), std::move(to)};
  return t;
}

TyPtr Ty::fun(const std::vector<TyPtr>& params, TyPtr result) {
  TyPtr t = std::move(result);
  for (size_t i = params.size(); i-- > 0;) t = fun(params[i], std::move(t));
  return t;
}

TyPtr Ty::tuple(std::vector<TyPtr> elems) {
  if (elems.empty()) return unit();
  if (elems.size() == 1) return elems[0];
  std::shared_ptr<Ty> t = make(Kind::Tuple);
  t->args_ = std::move(elems);
  return t;
}

TyPtr Ty::variable(uint32_t id) {
  std::shared_ptr<Ty> t = make(Kind::Var);
  t->var_ = id;
  return t;
}

TyPtr Ty::unit() { return prim(Prim::Unit); }
TyPtr Ty::boolean() { return prim(Prim::Bool); }
TyPtr Ty::string() { return prim(Prim::String); }
TyPtr Ty::integer() { return prim(Prim::Int); }
TyPtr Ty::real() { return prim(Prim::Float); }
TyPtr Ty::number() { return prim(Prim::Number); }
TyPtr Ty::list(TyPtr item) { return con("list", {std::move(item)}); }
TyPtr Ty::option(TyPtr item) { return con("option", {std::move(item)}); }
TyPtr Ty::ref(TyPtr item) { return con("ref", {std::move(item)}); }
TyPtr Ty::thunk(TyPtr item) { return con("thunk", {std::move(item)}); }
TyPtr Ty::result(TyPtr ok, TyPtr error) { return con("result", {std::move(ok), std::move(error)}); }

// ---------- Text ----------

namespace {

const char* prim_name(Prim p) {
  switch (p) {
    case Prim::Unit: return "unit";
    case Prim::Bool: return "bool";
    case Prim::String: return "string";
    case Prim::Int: return "int";
    case Prim::Float: return "float";
    case Prim::Number: return "number";
  }
  return "?";
}

// How tightly a type binds when it is written: `a -> b` is the loosest, `a * b` is next,
// and everything else (a name, `x list`, `(a, b) result`) is the tightest.
constexpr int kPrecFun = 0;
constexpr int kPrecTuple = 1;
constexpr int kPrecAtom = 2;

class Printer {
 public:
  std::string text(const Ty& t) {
    std::string out;
    write(out, t, kPrecFun);
    return out;
  }

 private:
  // 'a, 'b, ... 'z, 'a1, 'b1, ... in order of first appearance.
  std::string variable_name(uint32_t id) {
    for (const auto& entry : names_)
      if (entry.first == id) return entry.second;
    size_t index = names_.size();
    std::string name = "'";
    name += static_cast<char>('a' + index % 26);
    if (index >= 26) name += std::to_string(index / 26);
    names_.emplace_back(id, name);
    return name;
  }

  static int precedence(const Ty& t) {
    if (t.kind() == Ty::Kind::Fun) return kPrecFun;
    if (t.kind() == Ty::Kind::Tuple) return kPrecTuple;
    return kPrecAtom;
  }

  void write(std::string& out, const Ty& t, int min_precedence) {
    bool parens = precedence(t) < min_precedence;
    if (parens) out += '(';
    switch (t.kind()) {
      case Ty::Kind::Dyn: out += "dyn"; break;
      case Ty::Kind::Prim: out += prim_name(t.prim()); break;
      case Ty::Kind::Var: out += variable_name(t.var()); break;
      case Ty::Kind::Fun:
        write(out, *t.from(), kPrecTuple);  // a function on the left needs parentheses
        out += " -> ";
        write(out, *t.to(), kPrecFun);
        break;
      case Ty::Kind::Tuple:
        for (size_t i = 0; i < t.args().size(); ++i) {
          if (i > 0) out += " * ";
          write(out, *t.args()[i], kPrecAtom);
        }
        break;
      case Ty::Kind::Con:
        if (t.args().size() == 1) {
          write(out, *t.args()[0], kPrecAtom);
          out += ' ';
        } else if (t.args().size() > 1) {
          out += '(';
          for (size_t i = 0; i < t.args().size(); ++i) {
            if (i > 0) out += ", ";
            write(out, *t.args()[i], kPrecFun);
          }
          out += ") ";
        }
        out += t.name();
        break;
    }
    if (parens) out += ')';
  }

  std::vector<std::pair<uint32_t, std::string>> names_;
};

}  // namespace

std::string to_string(const Ty& t) { return Printer().text(t); }

std::string to_string(const Scheme& s) { return s.type ? to_string(*s.type) : "?"; }

// ---------- Declared types ----------

TypeEnv::TypeEnv() {
  auto builtin = [this](const char* name, size_t arity) {
    TypeDef def;
    def.name = name;
    def.arity = arity;
    def.is_builtin = true;
    types_.emplace(def.name, std::move(def));
  };
  builtin("unit", 0);
  builtin("bool", 0);
  builtin("string", 0);
  builtin("int", 0);
  builtin("float", 0);
  builtin("number", 0);
  builtin("dyn", 0);
  builtin("list", 1);
  builtin("option", 1);
  builtin("ref", 1);
  builtin("thunk", 1);
  builtin("result", 2);

  auto constructor = [this](const char* name, const char* type_name, bool has_arg, TyPtr arg,
                            TyPtr made, std::vector<uint32_t> vars) {
    ConstructorInfo info;
    info.name = name;
    info.type_name = type_name;
    info.has_arg = has_arg;
    info.scheme = Scheme{std::move(vars), has_arg ? Ty::fun(std::move(arg), made) : made};
    constructors_.emplace(info.name, std::move(info));
  };
  TyPtr a = Ty::variable(0);
  TyPtr b = Ty::variable(1);
  constructor("None", "option", false, nullptr, Ty::option(a), {0});
  constructor("Some", "option", true, a, Ty::option(a), {0});
  constructor("Ok", "result", true, a, Ty::result(a, b), {0, 1});
  constructor("Error", "result", true, b, Ty::result(a, b), {0, 1});
}

bool TypeEnv::add_type(TypeDef def) {
  if (types_.count(def.name) > 0) return false;
  for (const auto& v : def.variants)
    if (constructors_.count(v.name) > 0) return false;
  // The constructors of `type ('a, 'b) t = A of 'a | B`: A : 'a -> ('a, 'b) t, B : ('a, 'b) t.
  std::vector<uint32_t> vars;
  std::vector<TyPtr> params;
  for (size_t i = 0; i < def.arity; ++i) {
    vars.push_back(static_cast<uint32_t>(i));
    params.push_back(Ty::variable(static_cast<uint32_t>(i)));
  }
  TyPtr made = Ty::con(def.name, params);
  for (const auto& v : def.variants) {
    ConstructorInfo info;
    info.name = v.name;
    info.type_name = def.name;
    info.has_arg = v.arg != nullptr;
    info.scheme = Scheme{vars, v.arg ? Ty::fun(v.arg, made) : made};
    constructors_.emplace(info.name, std::move(info));
  }
  std::string name = def.name;
  types_.emplace(std::move(name), std::move(def));
  return true;
}

const TypeDef* TypeEnv::find_type(std::string_view name) const {
  auto it = types_.find(name);
  return it == types_.end() ? nullptr : &it->second;
}

const ConstructorInfo* TypeEnv::find_constructor(std::string_view name) const {
  auto it = constructors_.find(name);
  return it == constructors_.end() ? nullptr : &it->second;
}

// ---------- Unification ----------

TyPtr Unifier::fresh() {
  bindings_.push_back(nullptr);
  return Ty::variable(static_cast<uint32_t>(bindings_.size() - 1));
}

TyPtr Unifier::prune(const TyPtr& t) const {
  TyPtr cur = t;
  while (cur->kind() == Ty::Kind::Var && cur->var() < bindings_.size() &&
         bindings_[cur->var()] != nullptr)
    cur = bindings_[cur->var()];
  return cur;
}

bool Unifier::occurs(uint32_t var, const TyPtr& t) const {
  TyPtr p = prune(t);
  if (p->kind() == Ty::Kind::Var) return p->var() == var;
  for (const auto& a : p->args())
    if (occurs(var, a)) return true;
  return false;
}

bool Unifier::unify_in(const TyPtr& a, const TyPtr& b, std::vector<uint32_t>& trail) {
  TyPtr x = prune(a);
  TyPtr y = prune(b);
  if (x->kind() == Ty::Kind::Dyn || y->kind() == Ty::Kind::Dyn) return true;
  if (x->kind() == Ty::Kind::Var && y->kind() == Ty::Kind::Var && x->var() == y->var()) return true;
  if (x->kind() == Ty::Kind::Var || y->kind() == Ty::Kind::Var) {
    const TyPtr& var = x->kind() == Ty::Kind::Var ? x : y;
    const TyPtr& other = x->kind() == Ty::Kind::Var ? y : x;
    if (occurs(var->var(), other)) return false;  // 'a = 'a list has no finite solution
    if (var->var() >= bindings_.size()) bindings_.resize(var->var() + 1);
    bindings_[var->var()] = other;
    trail.push_back(var->var());
    return true;
  }
  if (x->kind() != y->kind()) return false;
  switch (x->kind()) {
    case Ty::Kind::Prim: return x->prim() == y->prim();
    case Ty::Kind::Con:
      if (x->name() != y->name() || x->args().size() != y->args().size()) return false;
      break;
    case Ty::Kind::Tuple:
      if (x->args().size() != y->args().size()) return false;
      break;
    default: break;  // Fun always has two parts
  }
  for (size_t i = 0; i < x->args().size(); ++i)
    if (!unify_in(x->args()[i], y->args()[i], trail)) return false;
  return true;
}

bool Unifier::unify(const TyPtr& a, const TyPtr& b) {
  std::vector<uint32_t> trail;
  if (unify_in(a, b, trail)) return true;
  for (uint32_t id : trail) bindings_[id] = nullptr;  // undo: no variable changes
  return false;
}

TyPtr Unifier::resolve(const TyPtr& t) const {
  TyPtr p = prune(t);
  switch (p->kind()) {
    case Ty::Kind::Dyn:
    case Ty::Kind::Prim:
    case Ty::Kind::Var: return p;
    default: break;
  }
  std::vector<TyPtr> args;
  for (const auto& a : p->args()) args.push_back(resolve(a));
  if (p->kind() == Ty::Kind::Con) return Ty::con(p->name(), std::move(args));
  if (p->kind() == Ty::Kind::Fun) return Ty::fun(args[0], args[1]);
  return Ty::tuple(std::move(args));
}

namespace {

void collect_vars(const TyPtr& t, std::vector<uint32_t>& out) {
  if (t->kind() == Ty::Kind::Var) {
    for (uint32_t v : out)
      if (v == t->var()) return;
    out.push_back(t->var());
    return;
  }
  for (const auto& a : t->args()) collect_vars(a, out);
}

TyPtr substitute(const TyPtr& t, const std::vector<std::pair<uint32_t, TyPtr>>& map) {
  switch (t->kind()) {
    case Ty::Kind::Dyn:
    case Ty::Kind::Prim: return t;
    case Ty::Kind::Var:
      for (const auto& entry : map)
        if (entry.first == t->var()) return entry.second;
      return t;
    default: break;
  }
  std::vector<TyPtr> args;
  for (const auto& a : t->args()) args.push_back(substitute(a, map));
  if (t->kind() == Ty::Kind::Con) return Ty::con(t->name(), std::move(args));
  if (t->kind() == Ty::Kind::Fun) return Ty::fun(args[0], args[1]);
  return Ty::tuple(std::move(args));
}

}  // namespace

Scheme Unifier::generalise(const TyPtr& t) const {
  Scheme s;
  s.type = resolve(t);
  collect_vars(s.type, s.vars);
  return s;
}

TyPtr Unifier::instantiate(const Scheme& s) {
  std::vector<std::pair<uint32_t, TyPtr>> map;
  for (uint32_t v : s.vars) map.emplace_back(v, fresh());
  return substitute(s.type, map);
}

// ---------- Compatibility ----------

namespace {

Compat worst(Compat a, Compat b) {
  return static_cast<Compat>(std::max(static_cast<int>(a), static_cast<int>(b)));
}

Compat compat_in(const Ty& from, const Ty& to, bool nested) {
  if (to.kind() == Ty::Kind::Dyn) return Compat::Yes;
  if (from.kind() == Ty::Kind::Dyn) return Compat::NeedsCheck;
  if (from.kind() == Ty::Kind::Var || to.kind() == Ty::Kind::Var) return Compat::Yes;
  if (from.kind() != to.kind()) return Compat::No;

  switch (from.kind()) {
    case Ty::Kind::Prim: {
      Prim f = from.prim(), t = to.prim();
      if (f == t || numeric_fits(f, t)) return Compat::Yes;
      if (numeric_fits(t, f)) return Compat::NeedsCheck;  // number -> int
      if (f == Prim::Int && t == Prim::Float) return nested ? Compat::No : Compat::Yes;
      return Compat::No;
    }
    case Ty::Kind::Con: {
      if (from.name() != to.name() || from.args().size() != to.args().size()) return Compat::No;
      Compat result = Compat::Yes;
      for (size_t i = 0; i < from.args().size(); ++i) {
        result = worst(result, compat_in(*from.args()[i], *to.args()[i], true));
        if (from.name() == "ref")  // read and written: compare the other way too
          result = worst(result, compat_in(*to.args()[i], *from.args()[i], true));
      }
      return result;
    }
    case Ty::Kind::Fun:
      return worst(compat_in(*to.from(), *from.from(), true),
                   compat_in(*from.to(), *to.to(), true));
    case Ty::Kind::Tuple: {
      if (from.args().size() != to.args().size()) return Compat::No;
      Compat result = Compat::Yes;
      for (size_t i = 0; i < from.args().size(); ++i)
        result = worst(result, compat_in(*from.args()[i], *to.args()[i], true));
      return result;
    }
    default: return Compat::No;
  }
}

}  // namespace

Compat compatible(const Ty& from, const Ty& to) { return compat_in(from, to, false); }

// ---------- From syntax ----------

namespace {

std::optional<Prim> builtin_prim(std::string_view name) {
  if (name == "unit") return Prim::Unit;
  if (name == "bool") return Prim::Bool;
  if (name == "string") return Prim::String;
  if (name == "int") return Prim::Int;
  if (name == "float") return Prim::Float;
  if (name == "number") return Prim::Number;
  return std::nullopt;
}

std::string plural(size_t n, const char* word) {
  return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
}

void report(std::vector<Diagnostic>& out, const Span& span, std::string message) {
  Diagnostic d;
  d.severity = Severity::Error;
  d.span = span;
  d.message = std::move(message);
  out.push_back(std::move(d));
}

}  // namespace

TyPtr from_syntax(const ast::Type& type, const TypeEnv& env, Unifier& unifier, TyVarNames& vars,
                  std::vector<Diagnostic>& diagnostics) {
  if (const auto* var = std::get_if<ast::TypeVar>(&type.node)) {
    auto it = vars.find(var->name);
    if (it != vars.end()) return it->second;
    TyPtr v = unifier.fresh();
    vars.emplace(var->name, v);
    return v;
  }
  if (const auto* fun = std::get_if<ast::TypeFun>(&type.node)) {
    TyPtr from = from_syntax(*fun->from, env, unifier, vars, diagnostics);
    TyPtr to = from_syntax(*fun->to, env, unifier, vars, diagnostics);
    return Ty::fun(std::move(from), std::move(to));
  }
  if (const auto* tuple = std::get_if<ast::TypeTuple>(&type.node)) {
    std::vector<TyPtr> elems;
    for (const auto& e : tuple->elems)
      elems.push_back(from_syntax(*e, env, unifier, vars, diagnostics));
    return Ty::tuple(std::move(elems));
  }

  const auto& con = std::get<ast::TypeCon>(type.node);
  // Convert the arguments first, so that errors inside them are reported too.
  std::vector<TyPtr> args;
  for (const auto& a : con.args) args.push_back(from_syntax(*a, env, unifier, vars, diagnostics));

  const TypeDef* def = env.find_type(con.name);
  if (def == nullptr) {
    report(diagnostics, type.span, "unknown type '" + con.name + "'");
    return Ty::dyn();
  }
  if (def->arity != args.size()) {
    report(diagnostics, type.span,
           "the type '" + con.name + "' takes " + plural(def->arity, "type argument") +
               ", but it has " + std::to_string(args.size()));
    return Ty::dyn();
  }
  if (def->is_builtin) {
    if (con.name == "dyn") return Ty::dyn();
    if (auto p = builtin_prim(con.name)) return Ty::prim(*p);
  }
  return Ty::con(con.name, std::move(args));
}

std::optional<Scheme> parse_signature(std::string_view text, const TypeEnv& env,
                                      std::string* error) {
  auto fail = [error](const std::string& message) -> std::optional<Scheme> {
    if (error != nullptr) *error = message;
    return std::nullopt;
  };
  ParseTypeResult parsed = parse_type(text);
  if (!parsed.type) {
    return fail(parsed.diagnostics.empty() ? "not a valid type" : parsed.diagnostics[0].message);
  }
  Unifier unifier;
  TyVarNames names;
  std::vector<Diagnostic> diagnostics;
  TyPtr type = from_syntax(*parsed.type, env, unifier, names, diagnostics);
  if (has_errors(diagnostics)) return fail(diagnostics[0].message);
  return unifier.generalise(type);
}

}  // namespace orchid