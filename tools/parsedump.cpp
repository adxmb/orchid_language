// parsedump: parses a source file and prints one S-expression for each item, then any errors.
//
//   parsedump file.orch
//   echo 'let x = 1 + 2 * 3;;' | parsedump

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "orchid/parser.hpp"

int main(int argc, char** argv) {
  std::string filename = "<stdin>";
  std::string source;
  if (argc > 1) {
    filename = argv[1];
    std::ifstream file(filename, std::ios::binary);
    if (!file) {
      std::cerr << "parsedump: cannot open " << filename << '\n';
      return 2;
    }
    source.assign(std::istreambuf_iterator<char>(file), {});
  } else {
    source.assign(std::istreambuf_iterator<char>(std::cin), {});
  }

  orchid::ParseResult result = orchid::parse(source);
  std::cout << orchid::ast::dump(result.program);

  for (const orchid::Diagnostic& d : result.diagnostics)
    orchid::print_diagnostic(std::cerr, filename, source, d);

  if (orchid::has_errors(result.diagnostics)) {
    std::cerr << result.diagnostics.size() << " diagnostic(s)\n";
    return 1;
  }
  return 0;
}
