#pragma once

#include <string_view>
#include <vector>

#include "orchid/ast.hpp"
#include "orchid/diagnostics.hpp"

namespace orchid {

// The largest tree height that the parser accepts for one item (see `height` in ast.hpp).
// Every tree that `parse` and `parse_expression` return is at most this tall.
inline constexpr unsigned kMaxTreeHeight = 250;
struct ParseResult {
  ast::Program program;
  std::vector<Diagnostic> diagnostics;  // lexer and parser diagnostics, in source order
};

// Parses a whole source file.
//
// - The parser does not use exceptions, so it works in programs built with -fno-exceptions
//   (the standard library can still throw std::bad_alloc).
// - After an error, the parser skips to the next ';;' and continues, so one run
//   can report many errors. Items with errors are not in the result.
// - Deeply nested input and very long operator chains give an error. They do not overflow
//   the stack. No returned tree is taller than kMaxTreeHeight.
ParseResult parse(std::string_view source);

struct ParseExprResult {
  ast::ExprPtr expr;  // null when there is an error
  std::vector<Diagnostic> diagnostics;
};

// Parses a source that is one expression, with no ';;'. Used by tests and tools.
ParseExprResult parse_expression(std::string_view source);

struct ParseTypeResult {
  ast::TypePtr type;  // null when there is an error
  std::vector<Diagnostic> diagnostics;
};

// Parses a source that is one type, for example "int -> string list". The parser does not
// throw, like `parse`. Used for signatures, and by tools and tests.
ParseTypeResult parse_type(std::string_view source);

}  // namespace orchid