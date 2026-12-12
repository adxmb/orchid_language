#include "orchid/parser.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>

#include "orchid/lexer.hpp"

namespace orchid {
namespace {

using namespace ast;
using K = TokenKind;

constexpr int kMaxDepth = 200;                   // limit for nested expressions, patterns and types
constexpr uint32_t kMaxHeight = kMaxTreeHeight;  // limit for the height of the tree

// ---------- Tree height ----------

// The height of a node is 1 + the largest height of its children. The parser needs the
// height of chains like `a + b + c + ...`, which grow to the left, and of nested chains,
// where the heights add up. Nesting alone is limited by kMaxDepth.
struct Height {
  uint32_t h = 0;
  void add(const ExprPtr& p) {
    if (p) h = std::max(h, p->height);
  }
  void add(const PatternPtr& p) {
    if (p) h = std::max(h, p->height);
  }
  void add(const TypePtr& p) {
    if (p) h = std::max(h, p->height);
  }
  template <class T>
  void add(const std::vector<T>& v) {
    for (const T& x : v) add(x);
  }
  void add(const Param& p) { add(p.type); }
  void add(const Binding& b) {
    add(b.params);
    add(b.return_type);
    add(b.body);
  }
  void add(const MatchCase& c) {
    add(c.pattern);
    add(c.guard);
    add(c.body);
  }
  void add(const ERecord::Field& f) { add(f.value); }
  void add(const PRecord::Field& f) { add(f.pattern); }
};

// Nodes without children (and without an overload below) have height 1.
template <class T>
void children(Height&, const T&) {}

void children(Height& x, const EInterp& n) { x.add(n.exprs); }
void children(Height& x, const EField& n) { x.add(n.object); }
void children(Height& x, const ELambda& n) { x.add(n.params), x.add(n.body); }
void children(Height& x, const EApply& n) { x.add(n.fn), x.add(n.args); }
void children(Height& x, const EUnary& n) { x.add(n.operand); }
void children(Height& x, const EBinary& n) { x.add(n.lhs), x.add(n.rhs); }
void children(Height& x, const EAssign& n) { x.add(n.target), x.add(n.value); }
void children(Height& x, const ESeq& n) { x.add(n.exprs); }
void children(Height& x, const EIf& n) {
  x.add(n.cond), x.add(n.then_branch), x.add(n.else_branch);
}
void children(Height& x, const ELet& n) { x.add(n.binding), x.add(n.body); }
void children(Height& x, const EMatch& n) { x.add(n.scrutinee), x.add(n.cases); }
void children(Height& x, const ETuple& n) { x.add(n.elems); }
void children(Height& x, const EList& n) { x.add(n.elems); }
void children(Height& x, const ERecord& n) { x.add(n.base), x.add(n.fields); }
void children(Height& x, const EAnnot& n) { x.add(n.expr), x.add(n.type); }
void children(Height& x, const ELazy& n) { x.add(n.expr); }

void children(Height& x, const PCon& n) { x.add(n.arg); }
void children(Height& x, const PTuple& n) { x.add(n.elems); }
void children(Height& x, const PList& n) { x.add(n.elems); }
void children(Height& x, const PCons& n) { x.add(n.head), x.add(n.tail); }
void children(Height& x, const PRecord& n) { x.add(n.fields); }
void children(Height& x, const PAnnot& n) { x.add(n.pattern), x.add(n.type); }

void children(Height& x, const TypeCon& n) { x.add(n.args); }
void children(Height& x, const TypeFun& n) { x.add(n.from), x.add(n.to); }
void children(Height& x, const TypeTuple& n) { x.add(n.elems); }

template <class Node>
uint32_t node_height(const Node& node) {
  return std::visit(
      [](const auto& n) {
        Height x;
        children(x, n);
        return x.h + 1;
      },
      node);
}

// The height of a whole item.
uint32_t item_height(const Item& item) {
  Height x;
  if (auto* let = std::get_if<ILet>(&item.node)) {
    x.add(let->binding);
  } else if (auto* type = std::get_if<IType>(&item.node)) {
    for (const Variant& v : type->variants) x.add(v.arg);
    for (const RecordField& f : type->fields) x.add(f.type);
  } else if (auto* ex = std::get_if<IExpr>(&item.node)) {
    x.add(ex->expr);
  }
  return x.h + 1;
}

// Returns from the current function with nullptr when `expr` gives a null pointer.
#define ORCHID_TRY(var, expr) \
  auto var = (expr);          \
  if (!var) return nullptr

Span cover(const Span& a, const Span& b) {
  return {a.offset, b.offset + b.length - a.offset, a.line, a.col};
}

template <class T>
ExprPtr mk(Span span, T&& node) {
  auto e = std::make_unique<Expr>();
  e->span = span;
  e->node = std::forward<T>(node);
  e->height = node_height(e->node);
  return e;
}
template <class T>
PatternPtr mkp(Span span, T&& node) {
  auto p = std::make_unique<Pattern>();
  p->span = span;
  p->node = std::forward<T>(node);
  p->height = node_height(p->node);
  return p;
}
template <class T>
TypePtr mkt(Span span, T&& node) {
  auto t = std::make_unique<Type>();
  t->span = span;
  t->node = std::forward<T>(node);
  t->height = node_height(t->node);
  return t;
}

// `f a` with one more argument `b` gives `f a b`, not `(f a) b`.
ExprPtr make_apply(ExprPtr fn, ExprPtr arg) {
  Span span = cover(fn->span, arg->span);
  if (auto* app = std::get_if<EApply>(&fn->node)) {
    fn->height = std::max(fn->height, arg->height + 1);
    app->args.push_back(std::move(arg));
    fn->span = span;
    return fn;
  }
  EApply a;
  a.fn = std::move(fn);
  a.args.push_back(std::move(arg));
  return mk(span, std::move(a));
}

ExprPtr make_seq(std::vector<ExprPtr> parts) {
  if (parts.size() == 1) return std::move(parts[0]);
  Span span = cover(parts.front()->span, parts.back()->span);
  return mk(span, ESeq{std::move(parts)});
}

struct OpInfo {
  int prec;
  bool right;
};

// The precedence table. Level 1 is ';' and is handled in parse_seq.
bool binary_op_info(K kind, OpInfo& out) {
  switch (kind) {
    case K::ColonEq: out = {2, true}; return true;
    case K::PipeRight: out = {3, false}; return true;
    case K::Compose: out = {4, false}; return true;
    case K::OrOr: out = {5, true}; return true;
    case K::AndAnd: out = {6, true}; return true;
    case K::EqEq:
    case K::NotEq:
    case K::Less:
    case K::Greater:
    case K::LessEq:
    case K::GreaterEq: out = {7, false}; return true;
    case K::ColonColon: out = {8, true}; return true;
    case K::At:
    case K::Caret: out = {9, true}; return true;
    case K::Plus:
    case K::Minus: out = {10, false}; return true;
    case K::Star:
    case K::Slash:
    case K::KwMod: out = {11, false}; return true;
    default: return false;
  }
}

BinaryOp binary_op(K kind) {
  switch (kind) {
    case K::EqEq: return BinaryOp::Eq;
    case K::NotEq: return BinaryOp::NotEq;
    case K::Less: return BinaryOp::Less;
    case K::Greater: return BinaryOp::Greater;
    case K::LessEq: return BinaryOp::LessEq;
    case K::GreaterEq: return BinaryOp::GreaterEq;
    case K::OrOr: return BinaryOp::Or;
    case K::AndAnd: return BinaryOp::And;
    case K::ColonColon: return BinaryOp::Cons;
    case K::At: return BinaryOp::Append;
    case K::Caret: return BinaryOp::Concat;
    case K::Plus: return BinaryOp::Add;
    case K::Minus: return BinaryOp::Sub;
    case K::Star: return BinaryOp::Mul;
    case K::Slash: return BinaryOp::Div;
    default: return BinaryOp::Mod;
  }
}

bool starts_atom(K k) {
  switch (k) {
    case K::Int:
    case K::Float:
    case K::String:
    case K::InterpStart:
    case K::Ident:
    case K::Constructor:
    case K::KwTrue:
    case K::KwFalse:
    case K::LParen:
    case K::LBracket:
    case K::LBrace:
    case K::Bang: return true;
    default: return false;
  }
}

bool starts_simple_pattern(K k) {
  switch (k) {
    case K::Underscore:
    case K::Ident:
    case K::Int:
    case K::Float:
    case K::String:
    case K::KwTrue:
    case K::KwFalse:
    case K::LParen:
    case K::LBracket:
    case K::LBrace:
    case K::Constructor: return true;
    default: return false;
  }
}

class Parser {
 public:
  explicit Parser(const std::vector<Token>& tokens) : tokens_(tokens) {}

  Program parse_program() {
    Program program;
    while (!check(K::Eof)) {
      if (accept(K::SemiSemi)) continue;  // an extra ';;' does no harm
      size_t before = pos_;
      std::optional<Item> item = parse_item();
      if (item && item_height(*item) > kMaxHeight) {
        too_tall(item->span);  // nested chains can add up to a tall tree
        item.reset();
      }
      if (item) {
        program.items.push_back(std::move(*item));
        if (!accept(K::SemiSemi) && !check(K::Eof)) {
          error_expected("';;' at the end of the item");
          synchronize();
        }
      } else {
        synchronize();
      }
      if (pos_ == before) advance();  // always make progress
    }
    return program;
  }

  ExprPtr parse_whole_expression() {
    ExprPtr e = parse_seq();
    if (e && !check(K::Eof)) {
      error_expected("the end of the expression");
      return nullptr;
    }
    if (e && e->height > kMaxHeight) return too_tall(e->span);
    return e;
  }

  TypePtr parse_whole_type() {
    TypePtr t = parse_type();
    if (t && !check(K::Eof)) {
      error_expected("the end of the type");
      return nullptr;
    }
    if (t && t->height > kMaxHeight) return too_tall(t->span);
    return t;
  }

  std::vector<Diagnostic> take_diagnostics() { return std::move(diags_); }

 private:
  const std::vector<Token>& tokens_;
  size_t pos_ = 0;
  uint32_t prev_end_ = 0;
  int depth_ = 0;
  std::vector<Diagnostic> diags_;

  // ---------- Token access ----------

  const Token& cur() const { return tokens_[pos_]; }
  const Token& peek(size_t n) const { return tokens_[std::min(pos_ + n, tokens_.size() - 1)]; }
  bool check(K kind) const { return cur().kind == kind; }

  const Token& advance() {
    const Token& t = tokens_[pos_];
    if (t.kind != K::Eof) ++pos_;
    prev_end_ = t.span.offset + t.span.length;
    return t;
  }
  bool accept(K kind) {
    if (!check(kind)) return false;
    advance();
    return true;
  }
  Span finish(const Span& start) const {
    return {start.offset, prev_end_ - start.offset, start.line, start.col};
  }

  // ---------- Errors ----------

  void error(Span span, std::string message) {
    diags_.push_back({Severity::Error, span, std::move(message)});
  }

  static std::string describe(const Token& t) {
    switch (t.kind) {
      case K::Eof: return "end of input";
      case K::Ident:
      case K::Constructor: return "'" + std::string(t.lexeme) + "'";
      case K::Int:
      case K::Float: return "number " + std::string(t.lexeme);
      case K::String:
      case K::InterpStart:
      case K::InterpMid:
      case K::InterpEnd: return "a string";
      default: return std::string(to_string(t.kind));
    }
  }

  // Reports "expected X, but found Y" at the current token. Always returns false/nullptr-like.
  // The lexer has already reported an Error token, so the parser stays silent there.
  bool error_expected(const std::string& what) {
    if (check(K::Error)) return false;
    std::string message = "expected " + what + ", but found " + describe(cur());
    if (check(K::Equal)) message += " (to compare values, use '==')";
    error(cur().span, std::move(message));
    return false;
  }

  bool expect(K kind, const std::string& what) {
    if (accept(kind)) return true;
    return error_expected(what);
  }

  // Like expect, for a closing bracket. The message names the line of the opening bracket.
  bool expect_close(K kind, const Span& open, const std::string& symbol) {
    if (accept(kind)) return true;
    if (check(K::Error)) return false;
    std::string message = "expected '" + symbol + "' to close the bracket on line " +
                          std::to_string(open.line) + ", but found " + describe(cur());
    error(cur().span, std::move(message));
    return false;
  }

  // Skips to the end of the current item.
  void synchronize() {
    while (!check(K::Eof) && !check(K::SemiSemi)) advance();
    accept(K::SemiSemi);
  }

  struct DepthGuard {
    Parser& p;
    bool too_deep;
    explicit DepthGuard(Parser& parser) : p(parser), too_deep(++parser.depth_ > kMaxDepth) {
      if (too_deep) p.error(p.cur().span, "this is nested too deeply to parse");
    }
    ~DepthGuard() { --p.depth_; }
  };

  // Reports a tree that is too tall. The caller returns the null pointer that this gives.
  std::nullptr_t too_tall(const Span& span) {
    error(span, "this has too many levels to parse (the limit is " + std::to_string(kMaxHeight) +
                    "); split it into smaller parts");
    return nullptr;
  }

  // ---------- Items ----------

  std::optional<Item> parse_item() {
    Span start = cur().span;
    if (check(K::KwImport)) {
      advance();
      if (!check(K::Constructor)) {
        error_expected("a module name (module names start with a capital letter)");
        return std::nullopt;
      }
      IImport imp{std::string(advance().lexeme)};
      return Item{finish(start), std::move(imp)};
    }
    if (check(K::KwType)) return parse_type_decl();
    if (check(K::KwLet)) {
      advance();
      Binding b;
      if (!parse_binding(b, start)) return std::nullopt;
      if (!accept(K::KwIn)) return Item{finish(start), ILet{std::move(b)}};
      // `let x = 1 in x + 1` at the top level is an expression.
      ExprPtr body = parse_seq();
      if (!body) return std::nullopt;
      ExprPtr e = mk(finish(start), ELet{std::move(b), std::move(body)});
      return Item{finish(start), IExpr{std::move(e)}};
    }
    ExprPtr e = parse_seq();
    if (!e) return std::nullopt;
    return Item{finish(start), IExpr{std::move(e)}};
  }

  std::optional<Item> parse_type_decl() {
    Span start = cur().span;
    advance();  // 'type'
    IType t;
    if (check(K::TyVar)) {
      t.params.push_back(advance().as_string());
    } else if (check(K::LParen)) {
      Span open = advance().span;
      do {
        if (!check(K::TyVar)) {
          error_expected("a type variable, for example 'a");
          return std::nullopt;
        }
        t.params.push_back(advance().as_string());
      } while (accept(K::Comma));
      if (!expect_close(K::RParen, open, ")")) return std::nullopt;
    }
    if (!check(K::Ident)) {
      error_expected("a type name (type names start with a lowercase letter)");
      return std::nullopt;
    }
    t.name = std::string(advance().lexeme);
    if (!expect(K::Equal, "'='")) return std::nullopt;

    if (check(K::LBrace)) {
      Span open = advance().span;
      t.is_record = true;
      do {
        if (check(K::RBrace)) break;  // trailing comma
        if (!check(K::Ident)) {
          error_expected("a field name");
          return std::nullopt;
        }
        RecordField f;
        f.name = std::string(advance().lexeme);
        if (!expect(K::Colon, "':' and a type")) return std::nullopt;
        f.type = parse_type();
        if (!f.type) return std::nullopt;
        t.fields.push_back(std::move(f));
      } while (accept(K::Comma));
      if (!expect_close(K::RBrace, open, "}")) return std::nullopt;
    } else {
      accept(K::Bar);  // the first '|' is optional
      do {
        if (!check(K::Constructor)) {
          error_expected("a constructor name (constructor names start with a capital letter)");
          return std::nullopt;
        }
        Variant v;
        v.span = cur().span;
        v.name = std::string(advance().lexeme);
        if (accept(K::KwOf)) {
          v.arg = parse_type();
          if (!v.arg) return std::nullopt;
        }
        v.span = finish(v.span);
        t.variants.push_back(std::move(v));
      } while (accept(K::Bar));
    }
    return Item{finish(start), std::move(t)};
  }

  // Parses `[mut] name params [: type] = expr`. The `let` is already consumed.
  bool parse_binding(Binding& b, const Span& start) {
    if (accept(K::KwMut)) b.is_mut = true;
    if (check(K::Ident)) {
      b.name = std::string(advance().lexeme);
    } else if (check(K::Underscore)) {
      advance();
      b.name = "_";
    } else {
      return error_expected("a name after 'let'");
    }
    while (!check(K::Equal) && !check(K::Colon)) {
      Param p;
      if (!parse_param(p)) return false;
      b.params.push_back(std::move(p));
    }
    if (accept(K::Colon)) {
      b.return_type = parse_type();
      if (!b.return_type) return false;
    }
    if (!expect(K::Equal, "'='")) return false;
    b.body = parse_seq();
    if (!b.body) return false;
    if (b.is_mut && !b.params.empty()) {
      error(b.body->span, "a function cannot be 'mut'; use 'let' for functions");
      return false;
    }
    b.recursive = !b.params.empty() || std::holds_alternative<ELambda>(b.body->node);
    b.span = finish(start);
    return true;
  }

  // A parameter is `x`, `_`, `()` or `(x : type)`.
  bool parse_param(Param& p) {
    p.span = cur().span;
    if (check(K::Ident)) {
      p.name = std::string(advance().lexeme);
    } else if (check(K::Underscore)) {
      advance();
      p.name = "_";
    } else if (check(K::LParen)) {
      Span open = advance().span;
      if (accept(K::RParen)) {
        p.name = "_";
        p.type = mkt(finish(open), TypeCon{"unit", {}});
      } else {
        if (check(K::Ident) || check(K::Underscore)) {
          p.name = check(K::Ident) ? std::string(cur().lexeme) : "_";
          advance();
        } else {
          return error_expected("a parameter name");
        }
        if (!expect(K::Colon, "':' (a parameter in parentheses needs a type, like (x : int))"))
          return false;
        p.type = parse_type();
        if (!p.type) return false;
        if (!expect_close(K::RParen, open, ")")) return false;
      }
    } else {
      return error_expected("a parameter, '=' or ':'");
    }
    p.span = finish(p.span);
    return true;
  }

  // ---------- Types ----------

  TypePtr parse_type() {
    DepthGuard guard(*this);
    if (guard.too_deep) return nullptr;
    Span start = cur().span;
    ORCHID_TRY(from, parse_tuple_type());
    if (!accept(K::Arrow)) return from;
    ORCHID_TRY(to, parse_type());
    return mkt(finish(start), TypeFun{std::move(from), std::move(to)});
  }

  TypePtr parse_tuple_type() {
    Span start = cur().span;
    ORCHID_TRY(first, parse_app_type());
    if (!check(K::Star)) return first;
    TypeTuple tuple;
    tuple.elems.push_back(std::move(first));
    while (accept(K::Star)) {
      ORCHID_TRY(next, parse_app_type());
      tuple.elems.push_back(std::move(next));
    }
    return mkt(finish(start), std::move(tuple));
  }

  // `int list`, `'a option list`, `int?`
  TypePtr parse_app_type() {
    Span start = cur().span;
    ORCHID_TRY(type, parse_atom_type());
    for (;;) {
      if (type->height > kMaxHeight) return too_tall(type->span);
      TypeCon con;
      if (check(K::Ident)) {
        con.name = std::string(advance().lexeme);
      } else if (accept(K::Question)) {
        con.name = "option";
      } else {
        return type;
      }
      con.args.push_back(std::move(type));
      type = mkt(finish(start), std::move(con));
    }
  }

  TypePtr parse_atom_type() {
    Span start = cur().span;
    if (check(K::Ident)) return mkt(start, TypeCon{std::string(advance().lexeme), {}});
    if (check(K::TyVar)) return mkt(start, TypeVar{advance().as_string()});
    if (check(K::LParen)) {
      advance();
      ORCHID_TRY(first, parse_type());
      if (check(K::Comma)) {  // (int, string) result
        TypeCon con;
        con.args.push_back(std::move(first));
        while (accept(K::Comma)) {
          ORCHID_TRY(next, parse_type());
          con.args.push_back(std::move(next));
        }
        if (!expect_close(K::RParen, start, ")")) return nullptr;
        if (!check(K::Ident)) {
          error_expected("a type name after the list of types");
          return nullptr;
        }
        con.name = std::string(advance().lexeme);
        return mkt(finish(start), std::move(con));
      }
      if (!expect_close(K::RParen, start, ")")) return nullptr;
      return first;
    }
    error_expected("a type");
    return nullptr;
  }

  // ---------- Patterns ----------

  PatternPtr parse_pattern() {
    DepthGuard guard(*this);
    if (guard.too_deep) return nullptr;
    Span start = cur().span;
    ORCHID_TRY(head, parse_app_pattern());
    if (!accept(K::ColonColon)) return head;
    ORCHID_TRY(tail, parse_pattern());
    return mkp(finish(start), PCons{std::move(head), std::move(tail)});
  }

  PatternPtr parse_app_pattern() {
    if (!check(K::Constructor)) return parse_simple_pattern();
    Span start = cur().span;
    PCon con;
    con.name = std::string(advance().lexeme);
    if (starts_simple_pattern(cur().kind)) {
      con.arg = parse_simple_pattern();
      if (!con.arg) return nullptr;
    }
    return mkp(finish(start), std::move(con));
  }

  PatternPtr parse_simple_pattern() {
    DepthGuard guard(*this);
    if (guard.too_deep) return nullptr;
    const Token& t = cur();
    Span start = t.span;
    switch (t.kind) {
      case K::Underscore: advance(); return mkp(start, PWild{});
      case K::Ident: return mkp(start, PVar{std::string(advance().lexeme)});
      case K::Int: return mkp(start, PInt{advance().as_int()});
      case K::Float: return mkp(start, PFloat{advance().as_float()});
      case K::String: return mkp(start, PString{advance().as_string()});
      case K::KwTrue: advance(); return mkp(start, PBool{true});
      case K::KwFalse: advance(); return mkp(start, PBool{false});
      case K::Constructor: return mkp(start, PCon{std::string(advance().lexeme), nullptr});
      case K::Minus: {
        advance();
        if (check(K::Int)) return mkp(finish(start), PInt{-advance().as_int()});
        if (check(K::Float)) return mkp(finish(start), PFloat{-advance().as_float()});
        error_expected("a number after '-' in a pattern");
        return nullptr;
      }
      case K::LParen: return parse_paren_pattern();
      case K::LBracket: {
        advance();
        PList list;
        if (!check(K::RBracket)) {
          do {
            ORCHID_TRY(p, parse_pattern());
            list.elems.push_back(std::move(p));
          } while (accept(K::Comma));
        }
        if (!expect_close(K::RBracket, start, "]")) return nullptr;
        return mkp(finish(start), std::move(list));
      }
      case K::LBrace: {
        advance();
        PRecord rec;
        do {
          if (check(K::RBrace)) break;
          if (!check(K::Ident)) {
            error_expected("a field name");
            return nullptr;
          }
          PRecord::Field f;
          f.name = std::string(advance().lexeme);
          if (accept(K::Equal)) {
            f.pattern = parse_pattern();
            if (!f.pattern) return nullptr;
          }
          rec.fields.push_back(std::move(f));
        } while (accept(K::Comma));
        if (!expect_close(K::RBrace, start, "}")) return nullptr;
        return mkp(finish(start), std::move(rec));
      }
      default: error_expected("a pattern"); return nullptr;
    }
  }

  PatternPtr parse_paren_pattern() {
    Span start = advance().span;  // '('
    if (accept(K::RParen)) return mkp(finish(start), PUnit{});
    ORCHID_TRY(first, parse_pattern());
    if (check(K::Comma)) {
      PTuple tuple;
      tuple.elems.push_back(std::move(first));
      while (accept(K::Comma)) {
        ORCHID_TRY(next, parse_pattern());
        tuple.elems.push_back(std::move(next));
      }
      if (!expect_close(K::RParen, start, ")")) return nullptr;
      return mkp(finish(start), std::move(tuple));
    }
    if (accept(K::Colon)) {
      ORCHID_TRY(type, parse_type());
      if (!expect_close(K::RParen, start, ")")) return nullptr;
      return mkp(finish(start), PAnnot{std::move(first), std::move(type)});
    }
    if (!expect_close(K::RParen, start, ")")) return nullptr;
    return first;
  }

  // ---------- Expressions ----------

  // seq_expr: `a; b; c`. The ';' operator has the lowest precedence.
  ExprPtr parse_seq() {
    std::vector<ExprPtr> parts;
    for (;;) {
      ORCHID_TRY(e, parse_binary(2));
      parts.push_back(std::move(e));
      if (!accept(K::Semi)) break;
      if (check(K::RParen) || check(K::SemiSemi) || check(K::Eof)) break;  // trailing ';'
    }
    return make_seq(std::move(parts));
  }

  ExprPtr parse_assign_level() { return parse_binary(2); }

  ExprPtr parse_binary(int min_prec) {
    DepthGuard guard(*this);
    if (guard.too_deep) return nullptr;
    ORCHID_TRY(lhs, parse_prefix());
    for (;;) {
      OpInfo info;
      if (!binary_op_info(cur().kind, info) || info.prec < min_prec) break;
      if (lhs->height > kMaxHeight) return too_tall(lhs->span);
      K op = advance().kind;
      ORCHID_TRY(rhs, parse_binary(info.right ? info.prec : info.prec + 1));
      lhs = combine(op, std::move(lhs), std::move(rhs));
    }
    return lhs;
  }

  ExprPtr combine(K op, ExprPtr lhs, ExprPtr rhs) {
    Span span = cover(lhs->span, rhs->span);
    switch (op) {
      case K::ColonEq: return mk(span, EAssign{std::move(lhs), std::move(rhs)});
      case K::PipeRight: return make_apply(std::move(rhs), std::move(lhs));  // x |> f = f x
      case K::Compose: {  // f >> g = fn $x -> g (f $x)
        Param p;
        p.span = span;
        p.name = "$x";
        ExprPtr x = mk(span, EVar{{}, "$x"});
        ExprPtr inner = make_apply(std::move(lhs), std::move(x));
        ExprPtr body = make_apply(std::move(rhs), std::move(inner));
        ELambda lambda;
        lambda.params.push_back(std::move(p));
        lambda.body = std::move(body);
        return mk(span, std::move(lambda));
      }
      default: return mk(span, EBinary{binary_op(op), std::move(lhs), std::move(rhs)});
    }
  }

  ExprPtr parse_prefix() {
    DepthGuard guard(*this);
    if (guard.too_deep) return nullptr;
    Span start = cur().span;
    switch (cur().kind) {
      case K::KwLet: return parse_let();
      case K::KwFn: return parse_lambda();
      case K::KwIf: return parse_if();
      case K::KwMatch: return parse_match();
      case K::Minus:
      case K::KwNot: {
        UnaryOp op = advance().kind == K::Minus ? UnaryOp::Neg : UnaryOp::Not;
        ORCHID_TRY(operand,
                   (check(K::Minus) || check(K::KwNot)) ? parse_prefix() : parse_application());
        return mk(finish(start), EUnary{op, std::move(operand)});
      }
      case K::KwLazy: {
        advance();
        ORCHID_TRY(operand, parse_application());
        return mk(finish(start), ELazy{std::move(operand)});
      }
      default: return parse_application();
    }
  }

  ExprPtr parse_application() {
    Span start = cur().span;
    ORCHID_TRY(head, parse_deref());
    if (!starts_atom(cur().kind)) return head;
    EApply app;
    app.fn = std::move(head);
    while (starts_atom(cur().kind)) {
      ORCHID_TRY(arg, parse_deref());
      app.args.push_back(std::move(arg));
    }
    return mk(finish(start), std::move(app));
  }

  ExprPtr parse_deref() {
    if (!check(K::Bang)) return parse_postfix();
    DepthGuard guard(*this);
    if (guard.too_deep) return nullptr;
    Span start = advance().span;
    ORCHID_TRY(operand, parse_deref());
    return mk(finish(start), EUnary{UnaryOp::Deref, std::move(operand)});
  }

  ExprPtr parse_postfix() {
    Span start = cur().span;
    ORCHID_TRY(e, parse_atom());
    while (check(K::Dot)) {
      if (e->height > kMaxHeight) return too_tall(e->span);
      advance();
      if (!check(K::Ident)) {
        error_expected("a field name (field names start with a lowercase letter)");
        return nullptr;
      }
      e = mk(finish(start), EField{std::move(e), std::string(advance().lexeme)});
    }
    return e;
  }

  ExprPtr parse_atom() {
    const Token& t = cur();
    Span start = t.span;
    switch (t.kind) {
      case K::Int: return mk(start, EInt{advance().as_int()});
      case K::Float: return mk(start, EFloat{advance().as_float()});
      case K::String: return mk(start, EString{advance().as_string()});
      case K::KwTrue: advance(); return mk(start, EBool{true});
      case K::KwFalse: advance(); return mk(start, EBool{false});
      case K::InterpStart: return parse_interpolation();
      case K::Ident: return mk(start, EVar{{}, std::string(advance().lexeme)});
      case K::Constructor: return parse_constructor_or_module_path();
      case K::LParen: return parse_paren();
      case K::LBracket: return parse_list();
      case K::LBrace: return parse_record();
      default: error_expected("an expression"); return nullptr;
    }
  }

  // `Some`, `Math.square`, `Math.Geo.area`, `Math.Some`
  ExprPtr parse_constructor_or_module_path() {
    Span start = cur().span;
    std::vector<std::string> names{std::string(advance().lexeme)};
    while (check(K::Dot) && (peek(1).kind == K::Constructor || peek(1).kind == K::Ident)) {
      advance();
      bool is_var = check(K::Ident);
      names.push_back(std::string(advance().lexeme));
      if (is_var) {
        std::string name = std::move(names.back());
        names.pop_back();
        return mk(finish(start), EVar{std::move(names), std::move(name)});
      }
    }
    std::string name = std::move(names.back());
    names.pop_back();
    return mk(finish(start), ECon{std::move(names), std::move(name)});
  }

  ExprPtr parse_interpolation() {
    Span start = cur().span;
    EInterp interp;
    interp.strings.push_back(advance().as_string());
    for (;;) {
      ORCHID_TRY(e, parse_seq());
      interp.exprs.push_back(std::move(e));
      if (check(K::InterpMid)) {
        interp.strings.push_back(advance().as_string());
      } else if (check(K::InterpEnd)) {
        interp.strings.push_back(advance().as_string());
        break;
      } else {
        error_expected("'}' to end the '${' in the string");
        return nullptr;
      }
    }
    return mk(finish(start), std::move(interp));
  }

  ExprPtr parse_paren() {
    Span start = advance().span;  // '('
    if (accept(K::RParen)) return mk(finish(start), EUnit{});
    ORCHID_TRY(first, parse_assign_level());
    if (check(K::Comma)) {
      ETuple tuple;
      tuple.elems.push_back(std::move(first));
      while (accept(K::Comma)) {
        ORCHID_TRY(next, parse_assign_level());
        tuple.elems.push_back(std::move(next));
      }
      if (!expect_close(K::RParen, start, ")")) return nullptr;
      return mk(finish(start), std::move(tuple));
    }
    if (accept(K::Colon)) {
      ORCHID_TRY(type, parse_type());
      if (!expect_close(K::RParen, start, ")")) return nullptr;
      return mk(finish(start), EAnnot{std::move(first), std::move(type)});
    }
    // A sequence inside parentheses: (a; b)
    std::vector<ExprPtr> parts;
    parts.push_back(std::move(first));
    while (accept(K::Semi)) {
      if (check(K::RParen)) break;  // trailing ';'
      ORCHID_TRY(next, parse_assign_level());
      parts.push_back(std::move(next));
    }
    if (!expect_close(K::RParen, start, ")")) return nullptr;
    return make_seq(std::move(parts));
  }

  ExprPtr parse_list() {
    Span start = advance().span;  // '['
    EList list;
    if (!check(K::RBracket)) {
      do {
        ORCHID_TRY(e, parse_assign_level());
        list.elems.push_back(std::move(e));
      } while (accept(K::Comma));
    }
    if (!expect_close(K::RBracket, start, "]")) return nullptr;
    return mk(finish(start), std::move(list));
  }

  ExprPtr parse_record() {
    Span start = advance().span;  // '{'
    ERecord rec;
    if (check(K::RBrace)) {
      error_expected("a field, like { name = value }");
      return nullptr;
    }
    if (!(check(K::Ident) && peek(1).kind == K::Equal)) {
      ORCHID_TRY(base, parse_postfix());
      rec.base = std::move(base);
      if (!expect(K::KwWith, "'with' (a record update looks like { r with field = value })"))
        return nullptr;
    }
    do {
      if (check(K::RBrace)) break;  // trailing comma
      if (!check(K::Ident)) {
        error_expected("a field name");
        return nullptr;
      }
      ERecord::Field f;
      f.name = std::string(advance().lexeme);
      if (!expect(K::Equal, "'=' after the field name")) return nullptr;
      f.value = parse_assign_level();
      if (!f.value) return nullptr;
      rec.fields.push_back(std::move(f));
    } while (accept(K::Comma));
    if (!expect_close(K::RBrace, start, "}")) return nullptr;
    return mk(finish(start), std::move(rec));
  }

  ExprPtr parse_lambda() {
    Span start = advance().span;  // 'fn'
    ELambda lambda;
    if (check(K::Arrow)) {
      error_expected("a parameter after 'fn'");
      return nullptr;
    }
    while (!check(K::Arrow)) {
      Param p;
      if (!parse_param(p)) return nullptr;
      lambda.params.push_back(std::move(p));
    }
    advance();  // '->'
    lambda.body = parse_seq();
    if (!lambda.body) return nullptr;
    return mk(finish(start), std::move(lambda));
  }

  ExprPtr parse_if() {
    Span start = advance().span;  // 'if'
    ORCHID_TRY(cond, parse_seq());
    if (!expect(K::KwThen, "'then'")) return nullptr;
    ORCHID_TRY(then_branch, parse_assign_level());
    ExprPtr else_branch;
    if (accept(K::KwElse)) {
      else_branch = parse_assign_level();
      if (!else_branch) return nullptr;
    }
    return mk(finish(start), EIf{std::move(cond), std::move(then_branch), std::move(else_branch)});
  }

  ExprPtr parse_match() {
    Span start = advance().span;  // 'match'
    ORCHID_TRY(scrutinee, parse_seq());
    if (!expect(K::KwWith, "'with'")) return nullptr;
    EMatch match;
    match.scrutinee = std::move(scrutinee);
    accept(K::Bar);  // the first '|' is optional
    do {
      MatchCase c;
      c.pattern = parse_pattern();
      if (!c.pattern) return nullptr;
      if (accept(K::KwWhen)) {
        c.guard = parse_assign_level();
        if (!c.guard) return nullptr;
      }
      if (!expect(K::Arrow, "'->'")) return nullptr;
      c.body = parse_seq();
      if (!c.body) return nullptr;
      match.cases.push_back(std::move(c));
    } while (accept(K::Bar));
    return mk(finish(start), std::move(match));
  }

  ExprPtr parse_let() {
    Span start = advance().span;  // 'let'
    Binding b;
    if (!parse_binding(b, start)) return nullptr;
    if (!expect(K::KwIn, "'in' (a local 'let' needs 'let ... in ...')")) return nullptr;
    ORCHID_TRY(body, parse_seq());
    return mk(finish(start), ELet{std::move(b), std::move(body)});
  }
};

}  // namespace

namespace {

// Joins the lexer and parser diagnostics and sorts them by position.
std::vector<Diagnostic> merge(std::vector<Diagnostic> a, std::vector<Diagnostic> b) {
  a.insert(a.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end()));
  std::stable_sort(a.begin(), a.end(), [](const Diagnostic& x, const Diagnostic& y) {
    return x.span.offset < y.span.offset;
  });
  return a;
}

}  // namespace

ParseResult parse(std::string_view source) {
  LexResult lexed = lex(source);
  Parser parser(lexed.tokens);
  ParseResult result;
  result.program = parser.parse_program();
  result.diagnostics = merge(std::move(lexed.diagnostics), parser.take_diagnostics());
  return result;
}

ParseExprResult parse_expression(std::string_view source) {
  LexResult lexed = lex(source);
  Parser parser(lexed.tokens);
  ParseExprResult result;
  result.expr = parser.parse_whole_expression();
  result.diagnostics = merge(std::move(lexed.diagnostics), parser.take_diagnostics());
  if (has_errors(result.diagnostics)) result.expr = nullptr;
  return result;
}

ParseTypeResult parse_type(std::string_view source) {
  LexResult lexed = lex(source);
  Parser parser(lexed.tokens);
  ParseTypeResult result;
  result.type = parser.parse_whole_type();
  result.diagnostics = merge(std::move(lexed.diagnostics), parser.take_diagnostics());
  if (has_errors(result.diagnostics)) result.type = nullptr;
  return result;
}

}  // namespace orchid
