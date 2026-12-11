#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

namespace orchid {

// clang-format off
enum class TokenKind : uint8_t {
  // Literals
  Int,          // 42, 1_000, 0xFF, 0b101          value: int64_t
  Float,        // 3.14, 1e10, 2.5e-3               value: double
  String,       // "text" with no interpolation     value: std::string (escapes decoded)

  // Interpolated strings. "a ${x} b ${y} c" becomes:
  //   InterpStart("a ")  <tokens of x>  InterpMid(" b ")  <tokens of y>  InterpEnd(" c")
  InterpStart,
  InterpMid,
  InterpEnd,

  // Names
  Ident,        // map, x, _tmp, x'
  Constructor,  // Some, None, List (starts with a capital letter)
  TyVar,        // 'a                               value: std::string ("a")
  Underscore,   // _

  // Keywords
  KwLet, KwMut, KwIn, KwFn, KwIf, KwThen, KwElse, KwMatch, KwWith, KwWhen,
  KwType, KwOf, KwImport, KwLazy, KwTrue, KwFalse, KwNot, KwMod,

  // Brackets and punctuation
  LParen, RParen,      // ( )
  LBracket, RBracket,  // [ ]
  LBrace, RBrace,      // { }
  Comma,               // ,
  Dot,                 // .
  Colon,               // :
  Semi,                // ;   (sequencing)
  SemiSemi,            // ;;  (end of a top-level item)
  Question,            // ?   (int? = int option)
  Bar,                 // |
  Arrow,               // ->

  // Operators
  Equal,       // =   (binding)
  EqEq,        // ==
  NotEq,       // <>
  Less,        // <
  Greater,     // >
  LessEq,      // <=
  GreaterEq,   // >=
  ColonEq,     // :=
  ColonColon,  // ::
  PipeRight,   // |>
  Compose,     // >>
  OrOr,        // ||
  AndAnd,      // &&
  At,          // @
  Caret,       // ^
  Plus,        // +
  Minus,       // -
  Star,        // *
  Slash,       // /
  Bang,        // !   (read a ref cell)

  // Special
  Error,  // Text that could not be lexed. A Diagnostic explains why.
  Eof,
};
// clang-format on

// A readable name for a token kind, for example "IDENT" or "'let'".
std::string_view to_string(TokenKind kind);

// A range of source text. Line and column start at 1.
// Columns count Unicode code points, not bytes.
struct Span {
  uint32_t offset = 0;  // byte offset of the first character
  uint32_t length = 0;  // length in bytes
  uint32_t line = 1;
  uint32_t col = 1;
};

using TokenValue = std::variant<std::monostate, int64_t, double, std::string>;

struct Token {
  TokenKind kind = TokenKind::Eof;
  Span span;
  std::string_view lexeme;  // the raw source text of the token
  TokenValue value;         // decoded value for literals and type variables

  int64_t as_int() const { return std::get<int64_t>(value); }
  double as_float() const { return std::get<double>(value); }
  const std::string& as_string() const { return std::get<std::string>(value); }
};

}  // namespace orchid
