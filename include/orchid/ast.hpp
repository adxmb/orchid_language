#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "orchid/token.hpp"

namespace orchid::ast {

struct Type;
struct Pattern;
struct Expr;
using TypePtr = std::unique_ptr<Type>;
using PatternPtr = std::unique_ptr<Pattern>;
using ExprPtr = std::unique_ptr<Expr>;

// ---------- Types ----------

// A named type with arguments: `int`, `int list`, `'a option`, `int?` (= `int option`).
struct TypeCon {
  std::string name;
  std::vector<TypePtr> args;
};
struct TypeVar {
  std::string name;  // without the quote: 'a gives "a"
};
struct TypeFun {
  TypePtr from, to;
};
struct TypeTuple {
  std::vector<TypePtr> elems;
};

struct Type {
  Span span;
  uint32_t height = 1;
  std::variant<TypeCon, TypeVar, TypeFun, TypeTuple> node;
};

// ---------- Patterns ----------

struct PWild {};
struct PVar {
  std::string name;
};
struct PUnit {};
struct PBool {
  bool value;
};
struct PInt {
  int64_t value;
};
struct PFloat {
  double value;
};
struct PString {
  std::string value;
};
struct PCon {  // Some x, None
  std::string name;
  PatternPtr arg;  // null when the constructor has no argument
};
struct PTuple {
  std::vector<PatternPtr> elems;
};
struct PList {  // [a, b, c]
  std::vector<PatternPtr> elems;
};
struct PCons {  // head :: tail
  PatternPtr head, tail;
};
struct PRecord {  // { name, age = a }
  struct Field {
    std::string name;
    PatternPtr pattern;  // null means the field binds a variable with the same name
  };
  std::vector<Field> fields;
};
struct PAnnot {  // (p : type)
  PatternPtr pattern;
  TypePtr type;
};

struct Pattern {
  Span span;
  uint32_t height = 1;
  std::variant<PWild, PVar, PUnit, PBool, PInt, PFloat, PString, PCon, PTuple, PList, PCons,
               PRecord, PAnnot>
      node;
};

// ---------- Expressions ----------

struct EUnit {};
struct EBool {
  bool value;
};
struct EInt {
  int64_t value;
};
struct EFloat {
  double value;
};
struct EString {
  std::string value;
};
struct EInterp {  // "a ${x} b": strings.size() == exprs.size() + 1
  std::vector<std::string> strings;
  std::vector<ExprPtr> exprs;
};
struct EVar {
  std::vector<std::string> module;  // Math.Geo.area gives {"Math", "Geo"}
  std::string name;
};
struct ECon {  // constructor: Some, None, Math.Some
  std::vector<std::string> module;
  std::string name;
};
struct EField {  // p.name
  ExprPtr object;
  std::string name;
};
struct Param {
  Span span;
  std::string name;  // "_" for the unit parameter ()
  TypePtr type;      // null means dyn
};
struct ELambda {
  std::vector<Param> params;
  ExprPtr body;
};
struct EApply {
  ExprPtr fn;
  std::vector<ExprPtr> args;
};
enum class UnaryOp : uint8_t { Neg, Not, Deref };
struct EUnary {
  UnaryOp op;
  ExprPtr operand;
};
enum class BinaryOp : uint8_t {
  Add,
  Sub,
  Mul,
  Div,
  Mod,
  Eq,
  NotEq,
  Less,
  Greater,
  LessEq,
  GreaterEq,
  And,
  Or,
  Cons,
  Append,
  Concat,
};
struct EBinary {
  BinaryOp op;
  ExprPtr lhs, rhs;
};
struct EAssign {  // target := value
  ExprPtr target, value;
};
struct ESeq {  // a; b; c  (always at least two expressions; the value is the last one)
  std::vector<ExprPtr> exprs;
};
struct EIf {
  ExprPtr cond, then_branch;
  ExprPtr else_branch;  // null when there is no else (the result is unit)
};
struct Binding {
  Span span;
  bool is_mut = false;
  bool recursive = false;  // true when the right side is a function
  std::string name;
  std::vector<Param> params;
  TypePtr return_type;  // null means dyn
  ExprPtr body;
};
struct ELet {
  Binding binding;
  ExprPtr body;
};
struct MatchCase {
  PatternPtr pattern;
  ExprPtr guard;  // null when there is no `when`
  ExprPtr body;
};
struct EMatch {
  ExprPtr scrutinee;
  std::vector<MatchCase> cases;
};
struct ETuple {
  std::vector<ExprPtr> elems;
};
struct EList {
  std::vector<ExprPtr> elems;
};
struct ERecord {
  struct Field {
    std::string name;
    ExprPtr value;
  };
  ExprPtr base;  // { base with ... }; null for a new record
  std::vector<Field> fields;
};
struct EAnnot {  // (e : type)
  ExprPtr expr;
  TypePtr type;
};
struct ELazy {
  ExprPtr expr;
};

struct Expr {
  Span span;
  uint32_t height = 1;
  std::variant<EUnit, EBool, EInt, EFloat, EString, EInterp, EVar, ECon, EField, ELambda, EApply,
               EUnary, EBinary, EAssign, ESeq, EIf, ELet, EMatch, ETuple, EList, ERecord, EAnnot,
               ELazy>
      node;
};

// ---------- Top-level items ----------

struct ILet {
  Binding binding;
};
struct Variant {
  Span span;
  std::string name;
  TypePtr arg;  // null when the constructor has no argument
};
struct RecordField {
  std::string name;
  TypePtr type;
};
struct IType {
  std::vector<std::string> params;  // type parameters, without the quote
  std::string name;
  std::vector<Variant> variants;    // for `type t = A | B of int`
  std::vector<RecordField> fields;  // for `type t = { a : int, b : string }`
  bool is_record = false;
};
struct IImport {
  std::string module;
};
struct IExpr {
  ExprPtr expr;
};

struct Item {
  Span span;
  std::variant<ILet, IType, IImport, IExpr> node;
};

struct Program {
  std::vector<Item> items;
};

// ---------- Helpers ----------

// The name of a binary operator, for example "+" or "::".
std::string_view to_string(BinaryOp op);

// Prints a node as an S-expression on one line. Used by tests and by parsedump.
std::string dump(const Expr& e);
std::string dump(const Pattern& p);
std::string dump(const Type& t);
std::string dump(const Item& item);
std::string dump(const Program& program);  // one item for each line

}  // namespace orchid::ast
