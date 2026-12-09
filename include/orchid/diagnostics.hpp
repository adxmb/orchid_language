#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <string_view>

#include "orchid/token.hpp"

namespace orchid {

enum class Severity : uint8_t { Error, Warning, Note };

std::string_view to_string(Severity severity);

struct Diagnostic {
  Severity severity = Severity::Error;
  Span span;
  std::string message;
};

// Prints a diagnostic with the source line and a pointer to the error:
//
//   main.orch:3:9: error: unknown escape sequence '\q'
//     3 | print "a\qb";;
//       |         ^~
void print_diagnostic(std::ostream& out, std::string_view filename, std::string_view source,
                      const Diagnostic& diag);

}  // namespace orchid