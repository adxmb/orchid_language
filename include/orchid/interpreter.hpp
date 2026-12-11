#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "orchid/diagnostics.hpp"
#include "orchid/resolver.hpp"
#include "orchid/value.hpp"

namespace orchid {

// One entry of the stack trace of a runtime error.
struct StackFrame {
  std::string function;  // the function that was running: "fact", or "<fn>" for `fn x -> ...`
  Span call_site;        // where the script called it
};

// An error while the script runs, for example a division by zero.
struct RuntimeError {
  std::string message;
  Span span;                      // the code that caused the error
  std::vector<StackFrame> trace;  // the running functions, from the innermost one outward
};

// Prints the error with the source line, then the stack trace:
//
//   main.orch:2:9: error: division by zero
//     2 | let x = 1 / 0;;
//       |         ^~~~~
//     in 'f' (called at main.orch:5:1)
void print_runtime_error(std::ostream& out, std::string_view filename, std::string_view source,
                         const RuntimeError& error);

struct Limits {
  // The most C++ stack that a run can use, in bytes. The interpreter measures the stack
  // from the place where the host called it, and stops the script with an error when
  // the script goes deeper (for example with a recursive function that is not a tail
  // call). The default is safe for a stack of 1 MB, like the main thread on Windows. A host
  // that runs scripts on a larger stack can raise it. Keep it clearly below the size of
  // your stack, because the host and the C++ functions it registers use the stack too.
  // A tail call does not use stack.
  size_t max_stack_bytes = 512 * 1024;
};

struct RunResult {
  // Syntax errors and name errors. When there is an error here, nothing ran.
  std::vector<Diagnostic> diagnostics;
  // A runtime error that stopped the program.
  std::optional<RuntimeError> error;
  // The value of the last expression item (`f 1;;`). Unit when there is none.
  Value value;

  bool ok() const { return !has_errors(diagnostics) && !error.has_value(); }
};

// Runs Orchid programs. One Interpreter keeps its global names between calls to `run`,
// so a host can run a script in parts, or keep a session open.
//
// Rules of the language, as the interpreter runs them:
// - Evaluation is strict. `lazy e` delays `e` until `force`.
// - Integers have 64 bits. An overflow is a runtime error.
// - A function call in tail position does not use stack, so a loop can be written as a
//   recursive function.
// - Top-level functions are created before the first item runs (see resolver.hpp).
// - Type annotations are not checked yet.
class Interpreter {
 public:
  Interpreter();
  ~Interpreter();
  Interpreter(const Interpreter&) = delete;
  Interpreter& operator=(const Interpreter&) = delete;

  // Parses, checks the names of, and runs a program.
  RunResult run(std::string_view source);

  // Where `print` writes. The default is standard output.
  void set_output(std::function<void(std::string_view)> sink);
  Limits& limits();

  // ---- For the host and for built-in functions ----

  // The names that a script can use, for the name checker. It has the built-in names and
  // the global names that earlier runs defined.
  ResolveOptions resolve_options() const;

  void define_global(const std::string& name, Value value);
  // A function with `arity` parameters (at least 1). Scripts can call it with fewer
  // arguments (partial application).
  void define_function(const std::string& name, size_t arity, BuiltinFn fn);
  void define_module_function(const std::string& module, const std::string& name, size_t arity,
                              BuiltinFn fn);
  std::optional<Value> global(const std::string& name) const;

  // Calls a function value. When there is an error, the result is unit and `failed()` is
  // true. Read the error with `take_error()`. Each call from the host starts clean: an
  // error from an earlier call does not affect it. (A built-in function that calls `call`
  // while a script runs does not clear anything. The first error stays.)
  Value call(const Value& fn, std::vector<Value> args);
  // Forces a lazy value. A value that is not lazy is returned as it is. Errors work as in `call`.
  Value force(const Value& value);
  // Reports a runtime error at the place of the current call. Only the first error counts.
  void fail(std::string message);
  bool failed() const;
  // Returns the error of the last `call` or `force` (with its message, position, and stack
  // trace) and clears it. Returns nothing when there was no error.
  std::optional<RuntimeError> take_error();
  // Writes text to the output of `print`.
  void write(std::string_view text);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace orchid
