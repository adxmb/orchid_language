// lexdump: prints the tokens of a source file, then any errors.
//
//   lexdump file.orch
//   echo 'let x = 1;;' | lexdump

#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

#include "orchid/lexer.hpp"

namespace {

std::string quote(std::string_view s) {
  std::string out = "\"";
  for (char c : s) {
    switch (c) {
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      case '\r': out += "\\r"; break;
      case '\0': out += "\\0"; break;
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      default: out += c;
    }
  }
  return out + "\"";
}

std::string show_value(const orchid::Token& t) {
  if (auto* i = std::get_if<int64_t>(&t.value)) return std::to_string(*i);
  if (auto* d = std::get_if<double>(&t.value)) {
    std::ostringstream os;
    os << std::setprecision(17) << *d;
    return os.str();
  }
  if (auto* s = std::get_if<std::string>(&t.value)) return quote(*s);
  return "";
}

}  // namespace

int main(int argc, char** argv) {
  std::string filename = "<stdin>";
  std::string source;
  if (argc > 1) {
    filename = argv[1];
    std::ifstream file(filename, std::ios::binary);
    if (!file) {
      std::cerr << "lexdump: cannot open " << filename << '\n';
      return 2;
    }
    source.assign(std::istreambuf_iterator<char>(file), {});
  } else {
    source.assign(std::istreambuf_iterator<char>(std::cin), {});
  }

  orchid::LexResult result = orchid::lex(source);

  for (const orchid::Token& t : result.tokens) {
    std::string pos = std::to_string(t.span.line) + ":" + std::to_string(t.span.col);
    std::cout << std::left << std::setw(8) << pos << std::setw(15) << orchid::to_string(t.kind);
    std::string value = show_value(t);
    if (!value.empty())
      std::cout << value;
    else if (t.kind != orchid::TokenKind::Eof)
      std::cout << t.lexeme;
    std::cout << '\n';
  }

  for (const orchid::Diagnostic& d : result.diagnostics)
    orchid::print_diagnostic(std::cerr, filename, source, d);

  if (!result.diagnostics.empty()) {
    std::cerr << result.diagnostics.size() << " error(s)\n";
    return 1;
  }
  return 0;
}
