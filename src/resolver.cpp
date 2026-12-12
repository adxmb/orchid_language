#include "orchid/resolver.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "orchid/parser.hpp"

namespace orchid {
namespace {

using namespace ast;

// ---------- Small helpers ----------

std::string lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

// The number of edits (insert, delete, change, or swap of two neighbours) from a to b.
size_t edit_distance(std::string_view a, std::string_view b) {
  std::vector<size_t> older(b.size() + 1), prev(b.size() + 1), cur(b.size() + 1);
  for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
  for (size_t i = 1; i <= a.size(); ++i) {
    cur[0] = i;
    for (size_t j = 1; j <= b.size(); ++j) {
      size_t same = prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1);
      cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, same});
      if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
        cur[j] = std::min(cur[j], older[j - 2] + 1);
    }
    older = prev;
    prev = cur;
  }
  return prev[b.size()];
}

// "; did you mean 'x'?" when a similar name exists, and "" otherwise.
std::string suggest(const std::string& name, const std::vector<std::string>& candidates) {
  if (name.size() < 3) return "";
  size_t limit = name.size() <= 4 ? 1 : 2;
  std::string wanted = lower(name);
  std::string best;
  size_t best_distance = limit + 1;
  for (const std::string& c : candidates) {
    if (c.size() < 3 || c[0] == '$' || c == name) continue;
    size_t d = edit_distance(wanted, lower(c));
    if (d < best_distance) {
      best = c;
      best_distance = d;
    }
  }
  return best.empty() ? "" : "; did you mean '" + best + "'?";
}

std::string join(const std::vector<std::string>& path) {
  std::string out;
  for (size_t i = 0; i < path.size(); ++i) out += (i ? "." : "") + path[i];
  return out;
}

// The number of type arguments of the built-in types.
const std::unordered_map<std::string, size_t>& builtin_types() {
  static const std::unordered_map<std::string, size_t> table = {
      {"int", 0}, {"float", 0}, {"number", 0}, {"string", 0}, {"bool", 0},   {"unit", 0},
      {"dyn", 0}, {"list", 1},  {"option", 1}, {"ref", 1},    {"result", 2}, {"thunk", 1},
  };
  return table;
}

// The built-in constructors. The value is true when the constructor takes an argument.
const std::unordered_map<std::string, bool>& builtin_constructors() {
  static const std::unordered_map<std::string, bool> table = {
      {"None", false}, {"Some", true}, {"Ok", true}, {"Error", true}};
  return table;
}

std::string plural(size_t n, const char* word) {
  return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
}

// ---------- The resolver ----------

enum class Kind { Value, Mut, Function };

struct Symbol {
  Kind kind;
};

struct CtorInfo {
  bool has_arg;
  uint32_t line;  // 0 for a built-in constructor
};

class Resolver {
 public:
  explicit Resolver(const ResolveOptions& options) : opt_(options) { scopes_.emplace_back(); }

  void run(const Program& program) {
    collect(program);
    for (const Item& item : program.items) {
      if (const auto* let = std::get_if<ILet>(&item.node)) {
        top_level_let(let->binding);
      } else if (const auto* type = std::get_if<IType>(&item.node)) {
        type_declaration(*type, item.span);
      } else if (const auto* imp = std::get_if<IImport>(&item.node)) {
        import_item(*imp, item.span);
      } else if (const auto* ex = std::get_if<IExpr>(&item.node)) {
        if (fits(*ex->expr)) expr(*ex->expr);
      }
    }
  }

  void run_expression(const Expr& e) {
    if (fits(e)) expr(e);
  }

  std::vector<Diagnostic> finish() {
    std::stable_sort(diags_.begin(), diags_.end(), [](const Diagnostic& a, const Diagnostic& b) {
      return a.span.offset < b.span.offset;
    });
    return std::move(diags_);
  }

 private:
  const ResolveOptions& opt_;
  std::vector<std::unordered_map<std::string, Symbol>> scopes_;  // scopes_[0] is the top level
  std::unordered_map<std::string, CtorInfo> ctors_;
  std::unordered_map<std::string, std::pair<size_t, uint32_t>> types_;  // arity, line
  std::unordered_map<std::string, uint32_t> top_values_;  // top-level values, and their line
  std::unordered_map<std::string, uint32_t> imported_;    // module, line of the import
  std::string defining_;  // the top-level value whose definition we check now
  std::vector<Diagnostic> diags_;

  void error(const Span& span, std::string message) {
    diags_.push_back({Severity::Error, span, std::move(message)});
  }
  void warning(const Span& span, std::string message) {
    diags_.push_back({Severity::Warning, span, std::move(message)});
  }

  // The tree comes from the parser, so it is not taller than the limit. A tree that
  // someone built by hand can be taller. The check is cheap, so we do it.
  bool fits(const Expr& e) {
    if (e.height <= kMaxTreeHeight) return true;
    error(e.span, "this expression has too many levels to check");
    return false;
  }

  // ---------- Scopes ----------

  void push() { scopes_.emplace_back(); }
  void pop() { scopes_.pop_back(); }
  void define(const std::string& name, Kind kind) {
    if (name != "_") scopes_.back()[name] = Symbol{kind};
  }

  const Symbol* find_symbol(const std::string& name) const {
    for (size_t i = scopes_.size(); i-- > 0;) {
      auto it = scopes_[i].find(name);
      if (it != scopes_[i].end()) return &it->second;
    }
    return nullptr;
  }

  bool is_known(const std::string& name) const {
    return find_symbol(name) != nullptr || opt_.globals.count(name) > 0;
  }

  std::vector<std::string> visible_names() const {
    std::vector<std::string> names(opt_.globals.begin(), opt_.globals.end());
    for (const auto& scope : scopes_)
      for (const auto& entry : scope) names.push_back(entry.first);
    return names;
  }

  // ---------- Collecting the top-level names ----------

  void collect(const Program& program) {
    struct TopDef {
      uint32_t line;
      bool is_function;
    };
    std::unordered_map<std::string, TopDef> defs;

    for (const Item& item : program.items) {
      if (const auto* type = std::get_if<IType>(&item.node)) {
        collect_type(*type, item.span);
      } else if (const auto* let = std::get_if<ILet>(&item.node)) {
        const Binding& b = let->binding;
        if (b.name == "_") continue;
        auto it = defs.find(b.name);
        if (it != defs.end() && (it->second.is_function || b.recursive)) {
          error(b.span, "'" + b.name + "' is already defined on line " +
                            std::to_string(it->second.line) +
                            "; a function cannot be defined twice, and a value cannot reuse "
                            "the name of a function");
        }
        defs[b.name] = TopDef{b.span.line, b.recursive};
        if (b.recursive) {
          scopes_[0][b.name] = Symbol{Kind::Function};  // visible in the whole file
        } else {
          top_values_.emplace(b.name, b.span.line);  // keeps the first line
        }
      }
    }
  }

  void collect_type(const IType& type, const Span& span) {
    if (builtin_types().count(type.name) > 0) {
      error(span, "'" + type.name + "' is a built-in type, so you cannot define it again");
    } else if (auto it = types_.find(type.name); it != types_.end()) {
      error(span, "the type '" + type.name + "' is already defined on line " +
                      std::to_string(it->second.second));
    } else {
      types_[type.name] = {type.params.size(), span.line};
    }
    for (const Variant& v : type.variants) {
      if (builtin_constructors().count(v.name) > 0) {
        error(v.span,
              "the constructor '" + v.name + "' is built in, so you cannot define it again");
      } else if (auto it = ctors_.find(v.name); it != ctors_.end()) {
        error(v.span, "the constructor '" + v.name + "' is already defined on line " +
                          std::to_string(it->second.line));
      } else {
        ctors_[v.name] = CtorInfo{v.arg != nullptr, v.span.line};
      }
    }
  }

  // Finds a constructor, built in or from a `type` item.
  bool find_constructor(const std::string& name, CtorInfo& out) const {
    if (auto it = ctors_.find(name); it != ctors_.end()) {
      out = it->second;
      return true;
    }
    if (auto it = builtin_constructors().find(name); it != builtin_constructors().end()) {
      out = CtorInfo{it->second, 0};
      return true;
    }
    return false;
  }

  std::vector<std::string> constructor_names() const {
    std::vector<std::string> names;
    for (const auto& c : builtin_constructors()) names.push_back(c.first);
    for (const auto& c : ctors_) names.push_back(c.first);
    return names;
  }

  // ---------- Items ----------

  void top_level_let(const Binding& b) {
    if (!fits(*b.body)) return;
    defining_ = b.recursive ? "" : b.name;
    binding(b);
    defining_.clear();
    if (!b.recursive && b.name != "_")
      scopes_[0][b.name] = Symbol{b.is_mut ? Kind::Mut : Kind::Value};
  }

  void type_declaration(const IType& type, const Span& span) {
    std::set<std::string> vars;
    for (const std::string& p : type.params)
      if (!vars.insert(p).second) error(span, "the type parameter '" + p + " is used twice");
    for (const Variant& v : type.variants)
      if (v.arg) check_type(*v.arg, &vars);
    std::unordered_set<std::string> seen;
    for (const RecordField& f : type.fields) {
      if (!seen.insert(f.name).second)
        error(span, "the field '" + f.name + "' is used twice in this type");
      check_type(*f.type, &vars);
    }
  }

  void import_item(const IImport& imp, const Span& span) {
    if (opt_.modules.count(imp.module) == 0) {
      std::vector<std::string> names;
      for (const auto& m : opt_.modules) names.push_back(m.first);
      error(span, "cannot find the module '" + imp.module + "'" + suggest(imp.module, names));
    } else if (auto it = imported_.find(imp.module); it != imported_.end()) {
      warning(span,
              "'" + imp.module + "' is already imported on line " + std::to_string(it->second));
    } else {
      imported_[imp.module] = span.line;
    }
  }

  // ---------- Types ----------

  void check_type(const Type& t, const std::set<std::string>* vars) {
    if (const auto* con = std::get_if<TypeCon>(&t.node)) {
      for (const TypePtr& a : con->args) check_type(*a, vars);
      check_type_name(*con, t.span);
    } else if (const auto* var = std::get_if<TypeVar>(&t.node)) {
      if (vars && vars->count(var->name) == 0)
        error(t.span, "the type variable '" + var->name + " is not a parameter of this type");
    } else if (const auto* fun = std::get_if<TypeFun>(&t.node)) {
      check_type(*fun->from, vars);
      check_type(*fun->to, vars);
    } else if (const auto* tuple = std::get_if<TypeTuple>(&t.node)) {
      for (const TypePtr& e : tuple->elems) check_type(*e, vars);
    }
  }

  void check_type_name(const TypeCon& con, const Span& span) {
    size_t arity = 0;
    if (auto it = builtin_types().find(con.name); it != builtin_types().end()) {
      arity = it->second;
    } else if (auto it2 = types_.find(con.name); it2 != types_.end()) {
      arity = it2->second.first;
    } else {
      std::vector<std::string> names;
      for (const auto& b : builtin_types()) names.push_back(b.first);
      for (const auto& u : types_) names.push_back(u.first);
      error(span, "unknown type '" + con.name + "'" + suggest(con.name, names));
      return;
    }
    if (con.args.size() != arity) {
      if (arity == 0)
        error(span, "the type '" + con.name + "' takes no type arguments");
      else
        error(span, "the type '" + con.name + "' takes " + plural(arity, "type argument") +
                        ", but it has " + std::to_string(con.args.size()));
    }
  }

  // ---------- Bindings, parameters and patterns ----------

  void params(const std::vector<Param>& list) {
    std::unordered_set<std::string> seen;
    for (const Param& p : list) {
      if (p.name != "_" && !seen.insert(p.name).second)
        error(p.span, "the parameter '" + p.name + "' is used twice");
      define(p.name, Kind::Value);
      if (p.type) check_type(*p.type, nullptr);
    }
  }

  // Checks the parameters and the body of a binding. The name of a recursive binding is
  // already visible: at the top level it is a hoisted function, and a local `let` defines
  // it before it calls this.
  void binding(const Binding& b) {
    push();
    params(b.params);
    if (b.return_type) check_type(*b.return_type, nullptr);
    expr(*b.body);
    pop();
  }

  using Names = std::vector<std::string>;

  void bind_name(const std::string& name, const Span& span, Names& names,
                 std::unordered_set<std::string>& seen) {
    if (!seen.insert(name).second)
      error(span, "the name '" + name + "' is used twice in this pattern");
    else
      names.push_back(name);
  }

  void pattern(const Pattern& p, Names& names, std::unordered_set<std::string>& seen) {
    if (const auto* var = std::get_if<PVar>(&p.node)) {
      bind_name(var->name, p.span, names, seen);
    } else if (const auto* con = std::get_if<PCon>(&p.node)) {
      CtorInfo info{};
      if (!find_constructor(con->name, info)) {
        error(p.span,
              "unknown constructor '" + con->name + "'" + suggest(con->name, constructor_names()));
      } else if (info.has_arg && !con->arg) {
        error(p.span, "the constructor '" + con->name + "' needs an argument in a pattern");
      } else if (!info.has_arg && con->arg) {
        error(p.span, "the constructor '" + con->name + "' takes no argument");
      }
      if (con->arg) pattern(*con->arg, names, seen);
    } else if (const auto* tuple = std::get_if<PTuple>(&p.node)) {
      for (const PatternPtr& e : tuple->elems) pattern(*e, names, seen);
    } else if (const auto* list = std::get_if<PList>(&p.node)) {
      for (const PatternPtr& e : list->elems) pattern(*e, names, seen);
    } else if (const auto* cons = std::get_if<PCons>(&p.node)) {
      pattern(*cons->head, names, seen);
      pattern(*cons->tail, names, seen);
    } else if (const auto* rec = std::get_if<PRecord>(&p.node)) {
      std::unordered_set<std::string> fields;
      for (const PRecord::Field& f : rec->fields) {
        if (!fields.insert(f.name).second)
          error(p.span, "the field '" + f.name + "' is used twice in this pattern");
        if (f.pattern)
          pattern(*f.pattern, names, seen);
        else
          bind_name(f.name, p.span, names, seen);
      }
    } else if (const auto* annot = std::get_if<PAnnot>(&p.node)) {
      pattern(*annot->pattern, names, seen);
      check_type(*annot->type, nullptr);
    }
  }

  // ---------- Expressions ----------

  void expr(const Expr& e) {
    std::visit([&](const auto& node) { on(node, e.span); }, e.node);
  }

  // Leaves (unit, booleans, numbers, strings) have nothing to check.
  template <class T>
  void on(const T&, const Span&) {}

  void on(const EVar& n, const Span& span) {
    if (!n.module.empty()) {
      check_module_member(n.module, n.name, span);
    } else if (!is_known(n.name)) {
      unknown_name(n.name, span);
    }
  }

  void unknown_name(const std::string& name, const Span& span) {
    auto later = top_values_.find(name);
    if (name == defining_) {
      error(span, "unknown name '" + name +
                      "'; a value cannot use itself in its own definition "
                      "(a function can, so write 'let " +
                      name + " x = ...')");
    } else if (later != top_values_.end()) {
      error(span, "unknown name '" + name + "'; it is defined on line " +
                      std::to_string(later->second) +
                      ", but a value must be defined before you use it");
    } else {
      error(span, "unknown name '" + name + "'" + suggest(name, visible_names()));
    }
  }

  // `Math.area`: the module must exist, and it must have the name. For a constructor
  // (`Math.Some`) only the module is checked, because the resolver does not know the
  // constructors of other modules.
  void check_module_member(const std::vector<std::string>& path, const std::string& member,
                           const Span& span, bool is_constructor = false) {
    std::string module = join(path);
    auto it = opt_.modules.find(module);
    if (it == opt_.modules.end()) {
      std::vector<std::string> names;
      for (const auto& m : opt_.modules) names.push_back(m.first);
      error(span, "unknown module '" + module + "'" + suggest(module, names));
    } else if (!is_constructor && it->second.count(member) == 0) {
      std::vector<std::string> names(it->second.begin(), it->second.end());
      error(span, "the module '" + module + "' has no '" + member + "'" + suggest(member, names));
    }
  }

  void on(const ECon& n, const Span& span) {
    if (!n.module.empty()) {
      check_module_member(n.module, n.name, span, true);
      return;
    }
    CtorInfo info{};
    if (!find_constructor(n.name, info))
      error(span, "unknown constructor '" + n.name + "'" + suggest(n.name, constructor_names()));
  }

  void on(const EInterp& n, const Span&) {
    for (const ExprPtr& e : n.exprs) expr(*e);
  }
  void on(const EField& n, const Span&) { expr(*n.object); }

  void on(const ELambda& n, const Span&) {
    push();
    params(n.params);
    expr(*n.body);
    pop();
  }

  void on(const EApply& n, const Span& span) {
    expr(*n.fn);
    for (const ExprPtr& a : n.args) expr(*a);
    const auto* con = std::get_if<ECon>(&n.fn->node);
    CtorInfo info{};
    if (!con || !con->module.empty() || !find_constructor(con->name, info)) return;
    if (!info.has_arg) {
      error(span, "the constructor '" + con->name + "' takes no argument");
    } else if (n.args.size() > 1) {
      error(span, "the constructor '" + con->name + "' takes one argument, but it has " +
                      std::to_string(n.args.size()) +
                      "; to give more values, use a tuple: " + con->name + " (a, b)");
    }
  }

  void on(const EUnary& n, const Span&) { expr(*n.operand); }
  void on(const EBinary& n, const Span&) {
    expr(*n.lhs);
    expr(*n.rhs);
  }

  void on(const EAssign& n, const Span&) {
    const Expr& target = *n.target;
    if (const auto* var = std::get_if<EVar>(&target.node)) {
      if (var->module.empty()) {
        const Symbol* sym = find_symbol(var->name);
        if (sym && sym->kind == Kind::Function)
          error(target.span, "cannot assign to the function '" + var->name + "'");
      } else {
        error(target.span, "cannot assign to '" + join(var->module) + "." + var->name +
                               "', because it belongs to another module");
      }
      expr(target);
    } else if (std::holds_alternative<EField>(target.node)) {
      expr(target);
    } else {
      error(target.span,
            "the left side of ':=' must be a variable or a field, like 'x := 1' or 'r.count := 1'");
      expr(target);
    }
    expr(*n.value);
  }

  void on(const ESeq& n, const Span&) {
    for (const ExprPtr& e : n.exprs) expr(*e);
  }

  void on(const EIf& n, const Span&) {
    expr(*n.cond);
    expr(*n.then_branch);
    if (n.else_branch) expr(*n.else_branch);
  }

  void on(const ELet& n, const Span&) {
    const Binding& b = n.binding;
    Kind kind = b.recursive ? Kind::Function : (b.is_mut ? Kind::Mut : Kind::Value);
    push();
    if (b.recursive) define(b.name, kind);  // the function can call itself
    binding(b);
    if (!b.recursive) define(b.name, kind);  // a value is visible only in the `in` part
    expr(*n.body);
    pop();
  }

  void on(const EMatch& n, const Span&) {
    expr(*n.scrutinee);
    for (const MatchCase& c : n.cases) {
      Names names;
      std::unordered_set<std::string> seen;
      pattern(*c.pattern, names, seen);
      push();
      for (const std::string& name : names) define(name, Kind::Value);
      if (c.guard) expr(*c.guard);
      expr(*c.body);
      pop();
    }
  }

  void on(const ETuple& n, const Span&) {
    for (const ExprPtr& e : n.elems) expr(*e);
  }
  void on(const EList& n, const Span&) {
    for (const ExprPtr& e : n.elems) expr(*e);
  }

  void on(const ERecord& n, const Span& span) {
    if (n.base) expr(*n.base);
    std::unordered_set<std::string> seen;
    for (const ERecord::Field& f : n.fields) {
      if (!seen.insert(f.name).second)
        error(f.value ? f.value->span : span, "the field '" + f.name + "' is used twice");
      expr(*f.value);
    }
  }

  void on(const EAnnot& n, const Span&) {
    expr(*n.expr);
    check_type(*n.type, nullptr);
  }
  void on(const ELazy& n, const Span&) { expr(*n.expr); }
};

}  // namespace

ResolveOptions ResolveOptions::standard() {
  ResolveOptions o;
  o.globals = {"print", "ref", "force", "ignore", "fst", "snd", "failwith"};
  o.modules["List"] = {"map",    "filter", "iter", "fold", "sum",   "range",
                       "length", "rev",    "head", "tail", "append"};
  o.modules["String"] = {"length", "upper", "lower", "split", "join", "contains", "trim"};
  return o;
}

std::vector<Diagnostic> resolve(const Program& program, const ResolveOptions& options) {
  Resolver r(options);
  r.run(program);
  return r.finish();
}

std::vector<Diagnostic> resolve_expression(const Expr& expr, const ResolveOptions& options) {
  Resolver r(options);
  r.run_expression(expr);
  return r.finish();
}

}  // namespace orchid
