#include "orchid/types.hpp"

#include <array>
#include <cstddef>
#include <utility>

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

}  // namespace orchid