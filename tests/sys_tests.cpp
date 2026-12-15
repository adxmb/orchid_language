// Tests for the system library (orchid_sys): the modules that reach the operating system.
// These tests use the library as an embedding host would. The `orchid` program is tested
// separately (tests/cli_test.cmake).

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "orchid/host.hpp"
#include "orchid/interpreter.hpp"
#include "orchid/sys.hpp"
#include "test_harness.hpp"

using namespace orchid;
using harness::show;

namespace {

struct Outcome {
  std::string output;
  std::string value;             // the value of the last expression, as text
  std::string error;             // the first error or diagnostic, or ""
  std::optional<int> exit_code;  // set when the script asked to exit
};

Outcome run(Interpreter& interp, const std::string& source) {
  Outcome o;
  interp.set_output([&](std::string_view text) { o.output += text; });
  RunResult r = interp.run(source);
  for (const Diagnostic& d : r.diagnostics)
    if (d.severity == Severity::Error && o.error.empty()) o.error = d.message;
  if (r.error) o.error = r.error->message;
  o.exit_code = r.exit_code;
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

// A folder for the files of one test. It is removed when the test ends.
class TempFolder {
 public:
  TempFolder() {
    static int counter = 0;
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path_ = std::filesystem::temp_directory_path() /
            ("orchid_sys_test_" + std::to_string(stamp) + "_" + std::to_string(++counter));
    std::filesystem::create_directories(path_);
  }
  ~TempFolder() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  TempFolder(const TempFolder&) = delete;
  TempFolder& operator=(const TempFolder&) = delete;

  // The path of a file in the folder, as text for a script. It has forward slashes, which
  // Windows accepts too, so that no backslash needs escaping.
  std::string file(const std::string& name) const { return (path_ / name).generic_string(); }
  std::string folder() const { return path_.generic_string(); }

 private:
  std::filesystem::path path_;
};

std::string read_bytes(const std::string& path) {
  std::ifstream f(std::filesystem::path(path), std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void write_bytes(const std::string& path, const std::string& bytes) {
  std::ofstream f(std::filesystem::path(path), std::ios::binary);
  f << bytes;
}

// The text of an Orchid string literal for a path.
std::string lit(const std::string& s) { return "\"" + s + "\""; }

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

// ---------- Process.exit ----------

TEST(process_exit_stops_the_script_with_a_code) {
  Interpreter interp;
  std::string error;
  CHECK(add_process_module(interp, {}, &error));
  CHECK_EQ(error, "");
  Outcome o = run(interp, "print \"a\";; Process.exit 3;; print \"b\";;");
  CHECK_EQ(o.output, "a\n");
  CHECK_EQ(o.error, "");  // an exit is not an error
  CHECK(o.exit_code.has_value());
  CHECK_EQ(o.exit_code.value_or(-1), 3);
}

TEST(process_exit_0_is_a_requested_exit_and_a_normal_end_is_not) {
  Interpreter interp;
  CHECK(add_process_module(interp));
  Outcome stop = run(interp, "Process.exit 0;; print \"never\";;");
  CHECK(stop.exit_code.has_value());
  CHECK_EQ(stop.exit_code.value_or(-1), 0);
  CHECK_EQ(stop.output, "");
  Outcome normal = run(interp, "print \"done\";;");
  CHECK(!normal.exit_code.has_value());
  CHECK_EQ(normal.output, "done\n");
  Outcome error = run(interp, "1 / 0;;");
  CHECK(!error.exit_code.has_value());
  CHECK(!error.error.empty());
}

TEST(process_exit_does_not_end_the_host_program) {
  // If Process.exit called std::exit, this test program would end here and report nothing.
  Interpreter interp;
  CHECK(add_process_module(interp));
  Outcome o = run(interp, "Process.exit 7;;");
  CHECK_EQ(o.exit_code.value_or(-1), 7);
  // The host is still running, and the interpreter works again.
  Outcome again = run(interp, "1 + 2;;");
  CHECK(!again.exit_code.has_value());
  CHECK_EQ(again.value, "3");
  Interpreter other;
  CHECK(add_process_module(other));
  CHECK_EQ(run(other, "Process.exit 1;;").exit_code.value_or(-1), 1);
  CHECK_EQ(run(interp, "Process.exit 2;;").exit_code.value_or(-1), 2);
}

TEST(process_exit_works_inside_functions_and_callbacks) {
  Interpreter interp;
  CHECK(add_process_module(interp));
  Outcome a = run(interp,
                  "let check x = if x > 2 then Process.exit 4 else x;;\n"
                  "print (check 1);; print (check 2);; print (check 3);; print \"never\";;");
  CHECK_EQ(a.output, "1\n2\n");
  CHECK_EQ(a.exit_code.value_or(-1), 4);
  Outcome b = run(
      interp, "List.iter (fn x -> (print x; if x == 2 then Process.exit 5 else ())) [1, 2, 3];;");
  CHECK_EQ(b.output, "1\n2\n");
  CHECK_EQ(b.exit_code.value_or(-1), 5);
  Outcome c = run(interp, "1 + Process.exit 6;;");
  CHECK_EQ(c.exit_code.value_or(-1), 6);
}

TEST(process_exit_accepts_only_codes_from_0_to_255) {
  Interpreter interp;
  CHECK(add_process_module(interp));
  CHECK_EQ(run(interp, "Process.exit 255;;").exit_code.value_or(-1), 255);
  Outcome low = run(interp, "Process.exit (0 - 1);;");
  CHECK(!low.exit_code.has_value());
  CHECK_EQ(low.error, "Process.exit: the exit code must be from 0 to 255, but got -1");
  Outcome high = run(interp, "Process.exit 256;;");
  CHECK(!high.exit_code.has_value());
  CHECK_EQ(high.error, "Process.exit: the exit code must be from 0 to 255, but got 256");
}

TEST(process_exit_checks_its_argument) {
  Interpreter interp;
  CHECK(add_process_module(interp));
  Outcome o = run(interp, "Process.exit \"x\";;");
  CHECK(!o.exit_code.has_value());
  CHECK_EQ(o.error, "Process.exit: argument 1: expected int, but got string \"x\"");
}

TEST(cleanup_runs_when_process_exit_stops_the_script) {
  struct Guard {
    int& count;
    explicit Guard(int& c) : count(c) {}
    ~Guard() { ++count; }
  };
  Interpreter interp;
  CHECK(add_process_module(interp));
  int destroyed = 0;
  // A host function that keeps an object with a destructor and calls back into the script.
  CHECK(define(interp, "guarded", "dyn -> dyn", [&destroyed](Interpreter& in, Value f) {
    Guard guard(destroyed);
    return in.call(f, {Value()});
  }));
  Outcome o = run(interp,
                  "guarded (fn _ -> guarded (fn _ -> (print \"inside\"; Process.exit 9)));;\n"
                  "print \"never\";;");
  CHECK_EQ(o.output, "inside\n");
  CHECK_EQ(o.exit_code.value_or(-1), 9);
  CHECK_EQ(o.error, "");
  CHECK_EQ(destroyed, 2);  // both guards ran their destructors
}

// ---------- Process input and error output ----------

TEST(process_read_line_reads_lines_until_the_end) {
  std::istringstream in("alpha\nbeta\r\n\ngamma");  // CRLF, an empty line, and no final newline
  Interpreter interp;
  CHECK(add_process_module(interp, ProcessStreams{&in, nullptr}));
  CHECK_EQ(run(interp, "Process.read_line ();;").value, "Some \"alpha\"");
  CHECK_EQ(run(interp, "Process.read_line ();;").value, "Some \"beta\"");
  CHECK_EQ(run(interp, "Process.read_line ();;").value, "Some \"\"");
  CHECK_EQ(run(interp, "Process.read_line ();;").value, "Some \"gamma\"");
  CHECK_EQ(run(interp, "Process.read_line ();;").value, "None");
  CHECK_EQ(run(interp, "Process.read_line ();;").value, "None");  // and it stays at the end
}

TEST(process_read_line_in_a_loop) {
  std::istringstream in("a\nb\nc\n");
  Interpreter interp;
  CHECK(add_process_module(interp, ProcessStreams{&in, nullptr}));
  Outcome o = run(interp,
                  "let loop n = match Process.read_line () with\n"
                  "  | Some line -> (print \"got ${line}\"; loop (n + 1))\n"
                  "  | None -> n;;\n"
                  "loop 0;;");
  CHECK_EQ(o.error, "");
  CHECK_EQ(o.output, "got a\ngot b\ngot c\n");
  CHECK_EQ(o.value, "3");
}

TEST(process_read_all_reads_the_rest_as_it_is) {
  std::istringstream in("first\nsecond\r\nthird\n");
  Interpreter interp;
  CHECK(add_process_module(interp, ProcessStreams{&in, nullptr}));
  CHECK_EQ(run(interp, "Process.read_line ();;").value, "Some \"first\"");
  CHECK_EQ(run(interp, "Process.read_all ();;").value, "\"second\\r\\nthird\\n\"");
  CHECK_EQ(run(interp, "Process.read_all ();;").value, "\"\"");  // nothing is left
  CHECK_EQ(run(interp, "Process.read_line ();;").value, "None");
}

TEST(process_input_functions_need_a_unit_argument) {
  std::istringstream in("x\n");
  Interpreter interp;
  CHECK(add_process_module(interp, ProcessStreams{&in, nullptr}));
  CHECK_EQ(run(interp, "Process.read_line 1;;").error,
           "Process.read_line: argument 1: expected unit, but got int 1");
  CHECK_EQ(run(interp, "Process.read_all \"a\";;").error,
           "Process.read_all: argument 1: expected unit, but got string \"a\"");
}

TEST(process_eprint_writes_a_line_to_the_error_stream_only) {
  std::ostringstream err;
  Interpreter interp;
  CHECK(add_process_module(interp, ProcessStreams{nullptr, &err}));
  Outcome o =
      run(interp, "Process.eprint \"warning\";; print \"normal\";; Process.eprint \"two\";;");
  CHECK_EQ(o.error, "");
  CHECK_EQ(o.output, "normal\n");  // `print` and `eprint` use different streams
  CHECK_EQ(err.str(), "warning\ntwo\n");
  CHECK_EQ(run(interp, "Process.eprint 1;;").error,
           "Process.eprint: argument 1: expected string, but got int 1");
}

TEST(two_interpreters_use_their_own_streams) {
  std::istringstream in_a("from a\n");
  std::istringstream in_b("from b\n");
  std::ostringstream err_a;
  std::ostringstream err_b;
  Interpreter a;
  Interpreter b;
  CHECK(add_process_module(a, ProcessStreams{&in_a, &err_a}));
  CHECK(add_process_module(b, ProcessStreams{&in_b, &err_b}));
  CHECK_EQ(run(a, "Process.read_line ();;").value, "Some \"from a\"");
  CHECK_EQ(run(b, "Process.read_line ();;").value, "Some \"from b\"");
  run(a, "Process.eprint \"to a\";;");
  run(b, "Process.eprint \"to b\";;");
  CHECK_EQ(err_a.str(), "to a\n");
  CHECK_EQ(err_b.str(), "to b\n");
}

// ---------- Registration of Process ----------

TEST(process_and_env_are_added_separately) {
  Interpreter only_env;
  CHECK(add_env_module(only_env, {"x"}));
  CHECK(run(only_env, "Process.exit 1;;").error.find("Process") != std::string::npos);
  CHECK_EQ(run(only_env, "Env.args ();;").value, "[\"x\"]");

  Interpreter only_process;
  CHECK(add_process_module(only_process));
  CHECK(run(only_process, "Env.args ();;").error.find("Env") != std::string::npos);
  CHECK_EQ(run(only_process, "Process.exit 2;;").exit_code.value_or(-1), 2);

  Interpreter both;
  CHECK(add_env_module(both, {}));
  CHECK(add_process_module(both));
  CHECK_EQ(run(both, "Env.args ();;").value, "[]");
}

TEST(a_script_cannot_exit_until_the_host_adds_process) {
  Interpreter interp;
  Outcome o = run(interp, "Process.exit 1;;");
  CHECK(!o.exit_code.has_value());
  CHECK(!o.error.empty());
}

TEST(adding_process_twice_is_an_error_and_a_taken_name_stops_the_module) {
  Interpreter interp;
  CHECK(add_process_module(interp));
  std::string error;
  CHECK(!add_process_module(interp, {}, &error));
  CHECK_EQ(error, "Process.exit is already defined");

  Interpreter other;
  other.define_module_function("Process", "eprint", 1,
                               [](Interpreter&, std::vector<Value>&) { return Value(); });
  CHECK(!add_process_module(other, {}, &error));
  CHECK_EQ(error, "Process.eprint is already defined");
  // Nothing was added: `Process.exit` is still unknown.
  CHECK(run(other, "Process.exit 1;;").error.find("exit") != std::string::npos);
}

// ---------- File ----------

TEST(file_write_then_read_gives_the_same_text) {
  TempFolder dir;
  Interpreter interp;
  std::string error;
  CHECK(add_file_module(interp, &error));
  CHECK_EQ(error, "");
  const std::string path = lit(dir.file("a.txt"));
  CHECK_EQ(run(interp, "File.write " + path + " \"one\\ntwo\\n\";;").value, "Ok ()");
  CHECK_EQ(run(interp, "File.read " + path + ";;").value, "Ok \"one\\ntwo\\n\"");
  CHECK_EQ(read_bytes(dir.file("a.txt")), "one\ntwo\n");  // the file on the disk
}

TEST(file_functions_do_not_change_line_endings_or_bytes) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  const std::string path = lit(dir.file("bytes.bin"));
  CHECK_EQ(run(interp, "File.write " + path + " \"a\\r\\nb\";;").value, "Ok ()");
  CHECK_EQ(read_bytes(dir.file("bytes.bin")), std::string("a\r\nb"));  // 4 bytes, no change
  CHECK_EQ(run(interp, "File.read " + path + ";;").value, "Ok \"a\\r\\nb\"");
  write_bytes(dir.file("raw.bin"), std::string("x\0y", 3));  // a null byte in the middle
  Outcome o = run(interp, "match File.read " + lit(dir.file("raw.bin")) +
                              " with | Ok t -> String.length t | Error _ -> 0 - 1;;");
  CHECK_EQ(o.value, "3");
}

TEST(file_write_replaces_and_file_append_adds) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  const std::string path = lit(dir.file("log.txt"));
  CHECK_EQ(run(interp, "File.append " + path + " \"first\\n\";;").value, "Ok ()");  // makes it
  CHECK_EQ(run(interp, "File.append " + path + " \"second\\n\";;").value, "Ok ()");
  CHECK_EQ(read_bytes(dir.file("log.txt")), "first\nsecond\n");
  CHECK_EQ(run(interp, "File.write " + path + " \"new\";;").value, "Ok ()");  // replaces
  CHECK_EQ(read_bytes(dir.file("log.txt")), "new");
  CHECK_EQ(run(interp, "File.write " + path + " \"\";;").value, "Ok ()");  // empties
  CHECK_EQ(run(interp, "File.read " + path + ";;").value, "Ok \"\"");
}

TEST(file_exists_and_file_remove) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  const std::string path = lit(dir.file("t.txt"));
  CHECK_EQ(run(interp, "File.exists " + path + ";;").value, "false");
  CHECK_EQ(run(interp, "File.write " + path + " \"x\";;").value, "Ok ()");
  CHECK_EQ(run(interp, "File.exists " + path + ";;").value, "true");
  CHECK_EQ(run(interp, "File.exists " + lit(dir.folder()) + ";;").value, "true");  // a folder
  CHECK_EQ(run(interp, "File.remove " + path + ";;").value, "Ok ()");
  CHECK_EQ(run(interp, "File.exists " + path + ";;").value, "false");
  CHECK(!std::filesystem::exists(std::filesystem::path(dir.file("t.txt"))));
  CHECK_EQ(run(interp, "File.exists \"\";;").value, "false");
}

TEST(a_missing_file_is_an_error_value_and_not_a_script_error) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  const std::string name = dir.file("missing.txt");
  Outcome o = run(interp, "File.read " + lit(name) + ";;");
  CHECK_EQ(o.error, "");  // the script did not fail
  CHECK_EQ(o.value, "Error \"cannot read '" + name + "': no such file\"");
  Outcome r = run(interp, "File.remove " + lit(name) + ";;");
  CHECK_EQ(r.error, "");
  CHECK_EQ(r.value, "Error \"cannot remove '" + name + "': no such file\"");
}

TEST(file_errors_can_be_handled_with_match) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  Outcome o = run(interp, "match File.read " + lit(dir.file("nothing.txt")) +
                              " with\n"
                              "| Ok text -> print text\n"
                              "| Error why -> print \"problem: ${String.length why > 0}\";;");
  CHECK_EQ(o.error, "");
  CHECK_EQ(o.output, "problem: true\n");
}

TEST(file_functions_report_folders_and_bad_paths) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  const std::string folder = dir.folder();
  CHECK_EQ(run(interp, "File.read " + lit(folder) + ";;").value,
           "Error \"cannot read '" + folder + "': it is a folder\"");
  CHECK_EQ(run(interp, "File.write " + lit(folder) + " \"x\";;").value.find("it is a folder") !=
                   std::string::npos
               ? "yes"
               : "no",
           "yes");
  CHECK_EQ(run(interp, "File.remove " + lit(folder) + ";;").value,
           "Error \"cannot remove '" + folder + "': it is a folder\"");
  CHECK(std::filesystem::exists(std::filesystem::path(folder)));  // it was not removed

  const std::string deep = dir.file("no_such_folder/file.txt");
  CHECK_EQ(run(interp, "File.write " + lit(deep) + " \"x\";;").value,
           "Error \"cannot write '" + deep + "': the folder does not exist\"");
  CHECK_EQ(run(interp, "File.append " + lit(deep) + " \"x\";;").value,
           "Error \"cannot append to '" + deep + "': the folder does not exist\"");

  CHECK_EQ(run(interp, "File.read \"\";;").value, "Error \"cannot read '': the path is empty\"");
  CHECK_EQ(run(interp, "File.write \"\" \"x\";;").value,
           "Error \"cannot write '': the path is empty\"");
  CHECK_EQ(run(interp, "File.remove \"\";;").value,
           "Error \"cannot remove '': the path is empty\"");
  CHECK(run(interp, "File.read \"a\\0b\";;").value.find("null character") != std::string::npos);
}

TEST(file_functions_check_their_arguments_as_script_errors) {
  Interpreter interp;
  CHECK(add_file_module(interp));
  CHECK_EQ(run(interp, "File.read 1;;").error,
           "File.read: argument 1: expected string, but got int 1");
  CHECK_EQ(run(interp, "File.write \"a\" 2;;").error,
           "File.write: argument 2: expected string, but got int 2");
  CHECK_EQ(run(interp, "File.append 1 \"x\";;").error,
           "File.append: argument 1: expected string, but got int 1");
  CHECK_EQ(run(interp, "File.exists true;;").error,
           "File.exists: argument 1: expected string, but got bool true");
  CHECK_EQ(run(interp, "File.remove ();;").error,
           "File.remove: argument 1: expected string, but got unit ()");
}

TEST(file_functions_allow_partial_application) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  Outcome o = run(interp, "let save = File.write " + lit(dir.file("p.txt")) +
                              ";;\n"
                              "save \"kept\";;");
  CHECK_EQ(o.value, "Ok ()");
  CHECK_EQ(read_bytes(dir.file("p.txt")), "kept");
}

TEST(file_works_with_utf8_paths_and_text) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  const std::string name = dir.file("caf\xC3\xA9.txt");  // "café.txt" in UTF-8
  CHECK_EQ(run(interp, "File.write " + lit(name) +
                           " \"na\xC3\xAF"
                           "ve\";;")
               .value,
           "Ok ()");
  CHECK_EQ(run(interp, "File.exists " + lit(name) + ";;").value, "true");
  CHECK_EQ(run(interp, "File.read " + lit(name) + ";;").value,
           "Ok \"na\xC3\xAF"
           "ve\"");
}

// ---------- Registration of File ----------

TEST(file_is_added_separately_from_the_other_modules) {
  TempFolder dir;
  Interpreter no_file;
  CHECK(add_env_module(no_file, {}));
  CHECK(add_process_module(no_file));
  // A host that does not add File gives its scripts no way to read or write files.
  CHECK(run(no_file, "File.read \"x\";;").error.find("File") != std::string::npos);
  CHECK(run(no_file, "File.write \"x\" \"y\";;").error.find("File") != std::string::npos);

  Interpreter only_file;
  CHECK(add_file_module(only_file));
  CHECK(run(only_file, "Env.args ();;").error.find("Env") != std::string::npos);
  CHECK(run(only_file, "Process.exit 1;;").error.find("Process") != std::string::npos);
  CHECK_EQ(run(only_file, "File.exists " + lit(dir.folder()) + ";;").value, "true");

  Interpreter all;
  CHECK(add_env_module(all, {"x"}));
  CHECK(add_process_module(all));
  CHECK(add_file_module(all));
  CHECK_EQ(run(all, "File.exists " + lit(dir.folder()) + ";;").value, "true");
}

TEST(adding_file_twice_is_an_error_and_a_taken_name_stops_the_module) {
  Interpreter interp;
  CHECK(add_file_module(interp));
  std::string error;
  CHECK(!add_file_module(interp, &error));
  CHECK_EQ(error, "File.read is already defined");

  Interpreter other;
  other.define_module_function("File", "remove", 1,
                               [](Interpreter&, std::vector<Value>&) { return Value(); });
  CHECK(!add_file_module(other, &error));
  CHECK_EQ(error, "File.remove is already defined");
  CHECK(run(other, "File.read \"x\";;").error.find("read") != std::string::npos);  // not added
}

TEST(a_result_from_file_can_be_used_by_other_host_functions) {
  TempFolder dir;
  Interpreter interp;
  CHECK(add_file_module(interp));
  CHECK(add_process_module(interp));
  Outcome o = run(interp, "let path = " + lit(dir.file("c.txt")) +
                              ";;\n"
                              "let _ = File.write path \"3\";;\n"
                              "match File.read path with\n"
                              "| Ok text -> print \"read ${text}\"\n"
                              "| Error why -> Process.exit 4;;");
  CHECK_EQ(o.error, "");
  CHECK_EQ(o.output, "read 3\n");
  CHECK(!o.exit_code.has_value());
  Outcome bad = run(interp, "match File.read " + lit(dir.file("nope")) +
                                " with\n"
                                "| Ok text -> print text\n"
                                "| Error why -> Process.exit 4;;");
  CHECK_EQ(bad.exit_code.value_or(-1), 4);
}

int main() { return harness::run_all(); }