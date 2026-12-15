// Tests for the system library (orchid_sys): the modules that reach the operating system.
// These tests use the library as an embedding host would. The `orchid` program is tested
// separately (tests/cli_test.cmake).

#include <cstdlib>
#include <string>
#include <vector>

#include "orchid/interpreter.hpp"
#include "orchid/sys.hpp"
#include "test_harness.hpp"

using namespace orchid;
using harness::show;

namespace {

struct Outcome {
  std::string output;
  std::string value;  // the value of the last expression, as text
  std::string error;  // the first error or diagnostic, or ""
};

Outcome run(Interpreter& interp, const std::string& source) {
  Outcome o;
  interp.set_output([&](std::string_view text) { o.output += text; });
  RunResult r = interp.run(source);
  for (const Diagnostic& d : r.diagnostics)
    if (d.severity == Severity::Error && o.error.empty()) o.error = d.message;
  if (r.error) o.error = r.error->message;
  o.value = show_value(r.value);
  return o;
}

// Sets an environment variable, on every platform. Windows has no setenv.
void set_env(const std::string& name, const std::string& value) {
#ifdef _WIN32
  _putenv_s(name.c_str(), value.c_str());
#else
  setenv(name.c_str(), value.c_str(), 1);
#endif
}

void unset_env(const std::string& name) {
#ifdef _WIN32
  _putenv_s(name.c_str(), "");  // on Windows, an empty value removes the variable
#else
  unsetenv(name.c_str());
#endif
}

}  // namespace

// ---------- Env ----------

TEST(env_args_returns_the_arguments_of_the_host) {
  Interpreter interp;
  std::string error;
  CHECK(add_env_module(interp, {"one", "two words", ""}, &error));
  CHECK_EQ(error, "");
  CHECK_EQ(run(interp, "Env.args ();;").value, "[\"one\", \"two words\", \"\"]");
  CHECK_EQ(run(interp, "List.length (Env.args ());;").value, "3");
}

TEST(env_args_can_be_empty_and_can_be_called_again) {
  Interpreter interp;
  CHECK(add_env_module(interp, {}));
  CHECK_EQ(run(interp, "Env.args ();;").value, "[]");
  CHECK_EQ(run(interp, "Env.args ();;").value, "[]");
}

TEST(env_args_needs_a_unit_argument) {
  Interpreter interp;
  CHECK(add_env_module(interp, {"a"}));
  CHECK_EQ(run(interp, "Env.args 1;;").error, "Env.args: argument 1: expected unit, but got int 1");
}

TEST(env_get_reads_a_variable) {
  set_env("ORCHID_SYS_TEST_VAR", "hello world");
  Interpreter interp;
  CHECK(add_env_module(interp, {}));
  CHECK_EQ(run(interp, "Env.get \"ORCHID_SYS_TEST_VAR\";;").value, "Some \"hello world\"");
  unset_env("ORCHID_SYS_TEST_VAR");
}

TEST(env_get_gives_none_for_a_missing_variable_and_a_bad_name) {
  unset_env("ORCHID_SYS_TEST_MISSING");
  Interpreter interp;
  CHECK(add_env_module(interp, {}));
  CHECK_EQ(run(interp, "Env.get \"ORCHID_SYS_TEST_MISSING\";;").value, "None");
  CHECK_EQ(run(interp, "Env.get \"\";;").value, "None");
  CHECK_EQ(run(interp, "Env.get \"A=B\";;").value, "None");
}

TEST(env_get_checks_its_argument) {
  Interpreter interp;
  CHECK(add_env_module(interp, {}));
  CHECK_EQ(run(interp, "Env.get 1;;").error, "Env.get: argument 1: expected string, but got int 1");
}

TEST(env_get_can_be_used_in_a_match) {
  set_env("ORCHID_SYS_TEST_MODE", "fast");
  Interpreter interp;
  CHECK(add_env_module(interp, {}));
  Outcome o = run(interp,
                  "match Env.get \"ORCHID_SYS_TEST_MODE\" with\n"
                  "| Some m -> print \"mode: ${m}\"\n"
                  "| None -> print \"no mode\";;");
  CHECK_EQ(o.error, "");
  CHECK_EQ(o.output, "mode: fast\n");
  unset_env("ORCHID_SYS_TEST_MODE");
}

// ---------- Registration ----------

TEST(a_script_cannot_use_env_until_the_host_adds_it) {
  Interpreter interp;
  // The name checker refuses the program, so nothing runs.
  CHECK(run(interp, "Env.args ();;").error.find("Env") != std::string::npos);
  CHECK(add_env_module(interp, {"x"}));
  CHECK_EQ(run(interp, "Env.args ();;").value, "[\"x\"]");
}

TEST(env_is_added_to_one_interpreter_only) {
  Interpreter a;
  Interpreter b;
  CHECK(add_env_module(a, {"for a"}));
  CHECK(add_env_module(b, {"for b"}));  // the same name, in another interpreter: fine
  CHECK_EQ(run(a, "Env.args ();;").value, "[\"for a\"]");
  CHECK_EQ(run(b, "Env.args ();;").value, "[\"for b\"]");
  Interpreter c;
  CHECK(run(c, "Env.args ();;").error.find("Env") != std::string::npos);
}

TEST(adding_env_twice_is_an_error_and_changes_nothing) {
  Interpreter interp;
  CHECK(add_env_module(interp, {"first"}));
  std::string error;
  CHECK(!add_env_module(interp, {"second"}, &error));
  CHECK_EQ(error, "Env.args is already defined");
  CHECK_EQ(run(interp, "Env.args ();;").value, "[\"first\"]");
}

TEST(a_taken_name_in_env_stops_the_whole_module) {
  Interpreter interp;
  interp.define_module_function(
      "Env", "get", 1, [](Interpreter&, std::vector<Value>&) { return Value::integer(1); });
  std::string error;
  CHECK(!add_env_module(interp, {"x"}, &error));
  CHECK_EQ(error, "Env.get is already defined");
  // `Env.args` was not added, because the module is added all together or not at all.
  CHECK(run(interp, "Env.args ();;").error.find("args") != std::string::npos);
}

int main() { return harness::run_all(); }