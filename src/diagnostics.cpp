#include "orchid/diagnostics.hpp"

#include <algorithm>

namespace orchid {

namespace {
bool is_continuation_byte(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
}  // namespace

std::string_view to_string(Severity severity) {
  switch (severity) {
    case Severity::Error: return "error";
    case Severity::Warning: return "warning";
    case Severity::Note: return "note";
  }
  return "error";
}

bool has_errors(const std::vector<Diagnostic>& diagnostics) {
  return std::any_of(diagnostics.begin(), diagnostics.end(),
                     [](const Diagnostic& d) { return d.severity == Severity::Error; });
}

void print_diagnostic(std::ostream& out, std::string_view filename, std::string_view source,
                      const Diagnostic& diag) {
  const Span& s = diag.span;
  out << filename << ':' << s.line << ':' << s.col << ": " << to_string(diag.severity) << ": "
      << diag.message << '\n';

  // Find the source line that contains the start of the span.
  size_t offset = std::min<size_t>(s.offset, source.size());
  size_t line_start = offset;
  while (line_start > 0 && source[line_start - 1] != '\n') --line_start;
  size_t line_end = source.find('\n', line_start);
  if (line_end == std::string_view::npos) line_end = source.size();
  std::string_view text = source.substr(line_start, line_end - line_start);
  if (!text.empty() && text.back() == '\r') text.remove_suffix(1);

  std::string line_number = std::to_string(s.line);
  std::string gutter(line_number.size(), ' ');
  out << "  " << line_number << " | " << text << '\n';

  // Pointer line. Keep tabs so the pointer lines up with the source text.
  out << "  " << gutter << " | ";
  for (size_t i = line_start; i < offset; ++i) {
    if (is_continuation_byte(source[i])) continue;
    out << (source[i] == '\t' ? '\t' : ' ');
  }
  // Underline to the end of the span, but not past the end of this line.
  size_t span_end = std::min<size_t>(offset + s.length, line_end);
  size_t width = 0;
  for (size_t i = offset; i < span_end; ++i)
    if (!is_continuation_byte(source[i])) ++width;
  out << '^' << std::string(width > 1 ? width - 1 : 0, '~') << '\n';
}

}  // namespace orchid
