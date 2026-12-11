// orchidcheck: parses a source file, checks the names in it, and prints all errors.
// It prints nothing when the file is correct.
//
//   orchidcheck file.orch
//   echo 'let x = y;;' | orchidcheck

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "orchid/parser.hpp"
#include "orchid/resolver.hpp"

int main(int argc, char** argv) {
  std::string filename = "<stdin>";
  std::string source;
  if (argc > 1) {
    filename = argv[1];
    std::ifstream file(filename, std::ios::binary);
    if (!file) {
      std::cerr << "orchidcheck: cannot open " << filename << '\n';
      return 2;
    }
    source.assign(std::istreambuf_iterator<char>(file), {});
  } else {
    source.assign(std::istreambuf_iterator<char>(std::cin), {});
  }

  orchid::ParseResult parsed = orchid::parse(source);
  std::vector<orchid::Diagnostic> diags = std::move(parsed.diagnostics);
  // Names are checked only when the syntax is correct. After a syntax error, items are
  // missing from the tree, so the name check would report errors that are not real.
  if (!orchid::has_errors(diags)) {
    std::vector<orchid::Diagnostic> more = orchid::resolve(parsed.program);
    diags.insert(diags.end(), more.begin(), more.end());
  }

  for (const orchid::Diagnostic& d : diags)
    orchid::print_diagnostic(std::cerr, filename, source, d);
  if (orchid::has_errors(diags)) {
    std::cerr << diags.size() << " diagnostic(s)\n";
    return 1;
  }
  return 0;
}
