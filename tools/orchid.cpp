// orchid: runs an Orchid program.
//
//   orchid file.orch
//   echo 'print "hello";;' | orchid

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "orchid/interpreter.hpp"

int main(int argc, char** argv) {
  std::string filename = "<stdin>";
  std::string source;
  if (argc > 1) {
    filename = argv[1];
    std::ifstream file(filename, std::ios::binary);
    if (!file) {
      std::cerr << "orchid: cannot open " << filename << '\n';
      return 2;
    }
    source.assign(std::istreambuf_iterator<char>(file), {});
  } else {
    source.assign(std::istreambuf_iterator<char>(std::cin), {});
  }

  orchid::Interpreter interpreter;
  // The main thread has 8 MB of stack on Linux and macOS, and (with the linker option in
  // CMakeLists.txt) 64 MB on Windows. Use most of it, so that deep recursion works.
#ifdef _WIN32
  interpreter.limits().max_stack_bytes = 48u * 1024 * 1024;
#else
  interpreter.limits().max_stack_bytes = 6u * 1024 * 1024;
#endif
  orchid::RunResult result = interpreter.run(source);

  std::cout.flush();
  for (const orchid::Diagnostic& d : result.diagnostics)
    orchid::print_diagnostic(std::cerr, filename, source, d);
  if (result.error) orchid::print_runtime_error(std::cerr, filename, source, *result.error);
  return result.ok() ? 0 : 1;
}
