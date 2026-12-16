// orchid: runs an Orchid program.
//
//   orchid file.orch [arguments...]
//   orchid - [arguments...]          (the program comes from standard input)
//   echo 'print "hello";;' | orchid
//
// The arguments after the program are what `Env.args ()` returns.
//
// The exit code is 0 when the program ends normally, and the code that the program gives to
// `Process.exit` when it stops that way. It is 1 when the program has a syntax, name, or
// runtime error, and 2 when the command line is wrong or the file cannot be read.

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "orchid/interpreter.hpp"
#include "orchid/sys.hpp"

namespace {

void print_usage(std::ostream& out) {
  out << "usage: orchid [file.orch [arguments...]]\n"
      << "       orchid - [arguments...]     run the program from standard input\n"
      << "       orchid -h | --help\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::string filename = "<stdin>";
  std::string source;
  std::vector<std::string> script_args;
  const std::string first = argc > 1 ? argv[1] : "";

  if (first == "-h" || first == "--help") {
    print_usage(std::cout);
    return 0;
  }
  if (argc > 1 && first != "-") {
    if (first.size() > 1 && first[0] == '-') {  // an option that does not exist
      std::cerr << "orchid: unknown option " << first << '\n';
      print_usage(std::cerr);
      return 2;
    }
    filename = first;
    std::ifstream file(filename, std::ios::binary);
    if (!file) {
      std::cerr << "orchid: cannot open " << filename << '\n';
      return 2;
    }
    source.assign(std::istreambuf_iterator<char>(file), {});
  } else {
    source.assign(std::istreambuf_iterator<char>(std::cin), {});
  }
  for (int i = 2; i < argc; ++i) script_args.emplace_back(argv[i]);

  orchid::Interpreter interpreter;
  std::string setup_error;
  if (!orchid::add_env_module(interpreter, script_args, &setup_error) ||
      !orchid::add_process_module(interpreter, {}, &setup_error) ||
      !orchid::add_file_module(interpreter, &setup_error)) {
    std::cerr << "orchid: " << setup_error << '\n';
    return 2;
  }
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
  if (result.exit_code) return *result.exit_code;
  return result.ok() ? 0 : 1;
}