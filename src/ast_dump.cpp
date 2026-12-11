#include <sstream>

#include "orchid/ast.hpp"

namespace orchid::ast {
namespace {

template <class... Ts>
struct Overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

std::string quote(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '\n')
      out += "\\n";
    else if (c == '"')
      out += "\\\"";
    else if (c == '\\')
      out += "\\\\";
    else
      out += c;
  }
  return out + "\"";
}

std::string number(double d) {
  std::ostringstream os;
  os << d;
  std::string s = os.str();
  if (s.find_first_of(".en") == std::string::npos) s += ".0";  // keep floats visible
  return s;
}

std::string qualified(const std::vector<std::string>& module, const std::string& name) {
  std::string out;
  for (const std::string& m : module) out += m + ".";
  return out + name;
}

std::string join(const std::vector<std::string>& parts) {
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) out += (i ? " " : "") + parts[i];
  return out;
}

std::string params_text(const std::vector<Param>& params) {
  std::vector<std::string> parts;
  for (const Param& p : params) parts.push_back(p.type ? p.name + ":" + dump(*p.type) : p.name);
  return "(" + join(parts) + ")";
}

std::string binding_text(const Binding& b) {
  std::string out = b.is_mut ? "mut " : "";
  if (b.recursive) out += "rec ";
  out += b.name + " " + params_text(b.params);
  if (b.return_type) out += " :" + dump(*b.return_type);
  return out + " " + dump(*b.body);
}

}  // namespace

std::string_view to_string(BinaryOp op) {
  switch (op) {
    case BinaryOp::Add: return "+";
    case BinaryOp::Sub: return "-";
    case BinaryOp::Mul: return "*";
    case BinaryOp::Div: return "/";
    case BinaryOp::Mod: return "mod";
    case BinaryOp::Eq: return "==";
    case BinaryOp::NotEq: return "<>";
    case BinaryOp::Less: return "<";
    case BinaryOp::Greater: return ">";
    case BinaryOp::LessEq: return "<=";
    case BinaryOp::GreaterEq: return ">=";
    case BinaryOp::And: return "&&";
    case BinaryOp::Or: return "||";
    case BinaryOp::Cons: return "::";
    case BinaryOp::Append: return "@";
    case BinaryOp::Concat: return "^";
  }
  return "?";
}

std::string dump(const Type& t) {
  return std::visit(
      Overloaded{
          [](const TypeCon& c) {
            if (c.args.empty()) return c.name;
            std::string out = "(" + c.name;
            for (const TypePtr& a : c.args) out += " " + dump(*a);
            return out + ")";
          },
          [](const TypeVar& v) { return "'" + v.name; },
          [](const TypeFun& f) { return "(-> " + dump(*f.from) + " " + dump(*f.to) + ")"; },
          [](const TypeTuple& t2) {
            std::string out = "(*";
            for (const TypePtr& e : t2.elems) out += " " + dump(*e);
            return out + ")";
          },
      },
      t.node);
}

std::string dump(const Pattern& p) {
  return std::visit(
      Overloaded{
          [](const PWild&) -> std::string { return "_"; },
          [](const PVar& v) { return v.name; },
          [](const PUnit&) -> std::string { return "()"; },
          [](const PBool& b) -> std::string { return b.value ? "true" : "false"; },
          [](const PInt& i) { return std::to_string(i.value); },
          [](const PFloat& f) { return number(f.value); },
          [](const PString& s) { return quote(s.value); },
          [](const PCon& c) { return c.arg ? "(" + c.name + " " + dump(*c.arg) + ")" : c.name; },
          [](const PTuple& t) {
            std::string out = "(tuple";
            for (const PatternPtr& e : t.elems) out += " " + dump(*e);
            return out + ")";
          },
          [](const PList& l) {
            std::string out = "(list";
            for (const PatternPtr& e : l.elems) out += " " + dump(*e);
            return out + ")";
          },
          [](const PCons& c) { return "(:: " + dump(*c.head) + " " + dump(*c.tail) + ")"; },
          [](const PRecord& r) {
            std::string out = "(record";
            for (const auto& f : r.fields)
              out += f.pattern ? " (" + f.name + " " + dump(*f.pattern) + ")" : " " + f.name;
            return out + ")";
          },
          [](const PAnnot& a) { return "(: " + dump(*a.pattern) + " " + dump(*a.type) + ")"; },
      },
      p.node);
}

std::string dump(const Expr& e) {
  return std::visit(
      Overloaded{
          [](const EUnit&) -> std::string { return "()"; },
          [](const EBool& b) -> std::string { return b.value ? "true" : "false"; },
          [](const EInt& i) { return std::to_string(i.value); },
          [](const EFloat& f) { return number(f.value); },
          [](const EString& s) { return quote(s.value); },
          [](const EInterp& i) {
            std::string out = "(interp " + quote(i.strings[0]);
            for (size_t k = 0; k < i.exprs.size(); ++k)
              out += " " + dump(*i.exprs[k]) + " " + quote(i.strings[k + 1]);
            return out + ")";
          },
          [](const EVar& v) { return qualified(v.module, v.name); },
          [](const ECon& c) { return qualified(c.module, c.name); },
          [](const EField& f) { return "(. " + dump(*f.object) + " " + f.name + ")"; },
          [](const ELambda& l) {
            return "(fn " + params_text(l.params) + " " + dump(*l.body) + ")";
          },
          [](const EApply& a) {
            std::string out = "(app " + dump(*a.fn);
            for (const ExprPtr& x : a.args) out += " " + dump(*x);
            return out + ")";
          },
          [](const EUnary& u) {
            const char* name = u.op == UnaryOp::Neg ? "neg" : u.op == UnaryOp::Not ? "not" : "!";
            return std::string("(") + name + " " + dump(*u.operand) + ")";
          },
          [](const EBinary& b) {
            return "(" + std::string(to_string(b.op)) + " " + dump(*b.lhs) + " " + dump(*b.rhs) +
                   ")";
          },
          [](const EAssign& a) { return "(:= " + dump(*a.target) + " " + dump(*a.value) + ")"; },
          [](const ESeq& s) {
            std::string out = "(;";
            for (const ExprPtr& x : s.exprs) out += " " + dump(*x);
            return out + ")";
          },
          [](const EIf& i) {
            std::string out = "(if " + dump(*i.cond) + " " + dump(*i.then_branch);
            if (i.else_branch) out += " " + dump(*i.else_branch);
            return out + ")";
          },
          [](const ELet& l) {
            return "(let " + binding_text(l.binding) + " " + dump(*l.body) + ")";
          },
          [](const EMatch& m) {
            std::string out = "(match " + dump(*m.scrutinee);
            for (const MatchCase& c : m.cases) {
              out += " (" + dump(*c.pattern);
              if (c.guard) out += " when " + dump(*c.guard);
              out += " " + dump(*c.body) + ")";
            }
            return out + ")";
          },
          [](const ETuple& t) {
            std::string out = "(tuple";
            for (const ExprPtr& x : t.elems) out += " " + dump(*x);
            return out + ")";
          },
          [](const EList& l) {
            std::string out = "(list";
            for (const ExprPtr& x : l.elems) out += " " + dump(*x);
            return out + ")";
          },
          [](const ERecord& r) {
            std::string out = r.base ? "(record-with " + dump(*r.base) : "(record";
            for (const auto& f : r.fields) out += " (" + f.name + " " + dump(*f.value) + ")";
            return out + ")";
          },
          [](const EAnnot& a) { return "(: " + dump(*a.expr) + " " + dump(*a.type) + ")"; },
          [](const ELazy& l) { return "(lazy " + dump(*l.expr) + ")"; },
      },
      e.node);
}

std::string dump(const Item& item) {
  return std::visit(Overloaded{
                        [](const ILet& l) { return "(def " + binding_text(l.binding) + ")"; },
                        [](const IType& t) {
                          std::string out = "(type";
                          for (const std::string& p : t.params) out += " '" + p;
                          out += " " + t.name;
                          if (t.is_record) {
                            out += " (record";
                            for (const RecordField& f : t.fields)
                              out += " (" + f.name + " " + dump(*f.type) + ")";
                            out += ")";
                          } else {
                            for (const Variant& v : t.variants)
                              out += v.arg ? " (" + v.name + " " + dump(*v.arg) + ")"
                                           : " (" + v.name + ")";
                          }
                          return out + ")";
                        },
                        [](const IImport& i) { return "(import " + i.module + ")"; },
                        [](const IExpr& x) { return dump(*x.expr); },
                    },
                    item.node);
}

std::string dump(const Program& program) {
  std::string out;
  for (const Item& item : program.items) out += dump(item) + "\n";
  return out;
}

}  // namespace orchid::ast
