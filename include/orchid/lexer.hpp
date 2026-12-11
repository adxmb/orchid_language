#pragma once

#include <string_view>
#include <vector>

#include "orchid/diagnostics.hpp"
#include "orchid/token.hpp"

namespace orchid {

struct LexResult {
  std::vector<Token> tokens;  // the last token is always Eof
  std::vector<Diagnostic> diagnostics;
};

// Splits source text into tokens.
//
// - Tokens hold string_views into `source`. Keep `source` alive while you use the tokens.
// - The lexer does not stop at an error. It records a Diagnostic, emits an Error
//   token, and continues, so one run can report many errors.
LexResult lex(std::string_view source);

}  // namespace orchid
