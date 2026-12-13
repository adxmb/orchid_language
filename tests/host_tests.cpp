// Tests for the conversion between Orchid values and C++ values (host.hpp).

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "orchid/host.hpp"
#include "orchid/interpreter.hpp"
#include "test_harness.hpp"

using namespace orchid;
using harness::show;

namespace {

// Converts `v` to T. Returns "" when it works, and the error message when it does not.
template <class T>
std::string read(const Value& v, T& out) {
  Mismatch m;
  if (Convert<T>::from_value(v, out, m)) return "";
  return argument_error("f", 1, to_string(*Convert<T>::type()), m);
}

// The same for a result.
template <class T>
std::string write(T x, Value& out) {
  Mismatch m;
  if (Convert<T>::to_value(std::move(x), out, m)) return "";
  return result_error("f", to_string(*Convert<T>::type()), m);
}

Value ints(std::vector<int64_t> xs) {
  std::vector<Value> items;
  for (int64_t x : xs) items.push_back(Value::integer(x));
  return Value::list(std::move(items));
}

}  // namespace

// ---------- Types ----------

TEST(the_orchid_types_of_the_cpp_types) {
  CHECK_EQ(to_string(*Convert<bool>::type()), "bool");
  CHECK_EQ(to_string(*Convert<int>::type()), "int");
  CHECK_EQ(to_string(*Convert<uint8_t>::type()), "int");
  CHECK_EQ(to_string(*Convert<int64_t>::type()), "int");
  CHECK_EQ(to_string(*Convert<double>::type()), "float");
  CHECK_EQ(to_string(*Convert<float>::type()), "float");
  CHECK_EQ(to_string(*Convert<std::string>::type()), "string");
  CHECK_EQ(to_string(*Convert<Value>::type()), "dyn");
  CHECK_EQ(to_string(*Convert<std::vector<int>>::type()), "int list");
  CHECK_EQ(to_string(*Convert<std::optional<std::string>>::type()), "string option");
  CHECK_EQ((to_string(*Convert<std::pair<int, std::string>>::type())), "int * string");
  CHECK_EQ((to_string(*Convert<std::tuple<int, bool, double>>::type())), "int * bool * float");
  CHECK_EQ(to_string(*Convert<std::vector<std::optional<double>>>::type()), "float option list");
}

// ---------- Simple values ----------

TEST(bool_and_string) {
  bool b = false;
  CHECK_EQ(read(Value::boolean(true), b), "");
  CHECK(b);
  CHECK_EQ(read(Value::integer(1), b), "f: argument 1: expected bool, but got int 1");

  std::string s;
  CHECK_EQ(read(Value::string("hi"), s), "");
  CHECK_EQ(s, std::string("hi"));
  CHECK_EQ(read(Value::boolean(true), s), "f: argument 1: expected string, but got bool true");
}

TEST(any_value_passes_through) {
  Value v;
  CHECK_EQ(read(Value::string("x"), v), "");
  CHECK(v.is_string());
  Value out;
  CHECK_EQ(write(Value::integer(3), out), "");
  CHECK(out.is_int());
}

TEST(int_and_float_rules) {
  int64_t i = 0;
  CHECK_EQ(read(Value::integer(-7), i), "");
  CHECK_EQ(i, int64_t{-7});
  // A float is never turned into an int, even when it is a whole number.
  CHECK_EQ(read(Value::real(3.0), i), "f: argument 1: expected int, but got float 3.0");
  CHECK_EQ(read(Value::string("3"), i), "f: argument 1: expected int, but got string \"3\"");

  double d = 0;
  CHECK_EQ(read(Value::real(2.5), d), "");
  CHECK(d == 2.5);
  CHECK_EQ(read(Value::integer(4), d), "");  // an int is widened
  CHECK(d == 4.0);
  CHECK_EQ(read(Value::boolean(true), d), "f: argument 1: expected float, but got bool true");
}

TEST(a_float_result_may_be_nan_or_infinite) {
  Value out;
  CHECK_EQ(write(std::nan(""), out), "");
  CHECK(out.is_float() && std::isnan(out.as_float()));
  CHECK_EQ(write(std::numeric_limits<double>::infinity(), out), "");
  CHECK(out.is_float());
}

TEST(cpp_float_has_a_range) {
  float f = 0;
  CHECK_EQ(read(Value::real(1.5), f), "");
  CHECK(f == 1.5f);
  CHECK_EQ(
      read(Value::real(1e39), f),
      "f: argument 1: expected float, but got float 1e+39, which does not fit in a 32-bit float");
  CHECK_EQ(read(Value::real(std::numeric_limits<double>::infinity()), f), "");
}

// ---------- Integer ranges ----------

TEST(small_unsigned_ints_check_the_range) {
  uint8_t x = 0;
  CHECK_EQ(read(Value::integer(0), x), "");
  CHECK_EQ(read(Value::integer(255), x), "");
  CHECK_EQ(x, uint8_t{255});
  CHECK_EQ(read(Value::integer(256), x),
           "f: argument 1: expected int, but got int 256, which does not fit in uint8 (0 to 255)");
  CHECK_EQ(read(Value::integer(-1), x),
           "f: argument 1: expected int, but got int -1, which does not fit in uint8 (0 to 255)");
}

TEST(small_signed_ints_check_the_range) {
  int8_t x = 0;
  CHECK_EQ(read(Value::integer(-128), x), "");
  CHECK_EQ(x, int8_t{-128});
  CHECK_EQ(read(Value::integer(127), x), "");
  CHECK_EQ(
      read(Value::integer(128), x),
      "f: argument 1: expected int, but got int 128, which does not fit in int8 (-128 to 127)");

  int32_t y = 0;
  CHECK_EQ(read(Value::integer(2147483647), y), "");
  CHECK(!read(Value::integer(2147483648LL), y).empty());
  CHECK(!read(Value::integer(-2147483649LL), y).empty());
}

TEST(int64_and_uint64_ranges) {
  int64_t a = 0;
  CHECK_EQ(read(Value::integer(std::numeric_limits<int64_t>::min()), a), "");
  CHECK_EQ(read(Value::integer(std::numeric_limits<int64_t>::max()), a), "");

  uint64_t u = 0;
  CHECK_EQ(read(Value::integer(std::numeric_limits<int64_t>::max()), u), "");
  CHECK_EQ(u, uint64_t{9223372036854775807ULL});
  CHECK(!read(Value::integer(-1), u).empty());

  // A result above the largest int cannot be an Orchid int.
  Value out;
  CHECK_EQ(write(uint64_t{5}, out), "");
  CHECK_EQ(out.as_int(), int64_t{5});
  CHECK_EQ(write(uint64_t{9223372036854775807ULL}, out), "");
  CHECK_EQ(write(uint64_t{18446744073709551615ULL}, out),
           "f: the host function returned a bad result: expected int, but got uint64 "
           "18446744073709551615, which does not fit in int "
           "(-9223372036854775808 to 9223372036854775807)");
}

TEST(small_int_results_always_fit) {
  Value out;
  CHECK_EQ(write(uint8_t{200}, out), "");
  CHECK_EQ(out.as_int(), int64_t{200});
  CHECK_EQ(write(int32_t{-5}, out), "");
  CHECK_EQ(out.as_int(), int64_t{-5});
  CHECK_EQ(write(uint32_t{4000000000u}, out), "");
  CHECK_EQ(out.as_int(), int64_t{4000000000LL});
}

// ---------- Containers ----------

TEST(lists) {
  std::vector<int> xs;
  CHECK_EQ(read(ints({1, 2, 3}), xs), "");
  CHECK_EQ(xs.size(), size_t{3});
  CHECK_EQ(xs[2], 3);
  CHECK_EQ(read(Value::empty_list(), xs), "");
  CHECK(xs.empty());
  CHECK_EQ(read(Value::integer(1), xs), "f: argument 1: expected int list, but got int 1");

  Value out;
  CHECK_EQ(write(std::vector<std::string>{"a", "b"}, out), "");
  CHECK_EQ(show_value(out), "[\"a\", \"b\"]");
}

TEST(a_bad_list_item_is_named) {
  std::vector<double> xs;
  Value v = Value::list({Value::real(1.5), Value::integer(2), Value::string("a")});
  CHECK_EQ(read(v, xs), "f: argument 1: expected float list, but the item 3 is string \"a\"");

  std::vector<uint8_t> small;
  CHECK_EQ(read(ints({1, 2, 300}), small),
           "f: argument 1: expected int list, but the item 3 is int 300, which does not fit in "
           "uint8 (0 to 255)");
}

TEST(a_failed_read_leaves_the_output_alone) {
  std::vector<int> xs = {9, 9};
  CHECK(!read(Value::list({Value::integer(1), Value::boolean(true)}), xs).empty());
  CHECK_EQ(xs.size(), size_t{2});  // not half-filled
  CHECK_EQ(xs[0], 9);
}

TEST(options) {
  std::optional<int> o = 5;
  CHECK_EQ(read(Value::ctor("None"), o), "");
  CHECK(!o.has_value());
  CHECK_EQ(read(Value::ctor("Some", Value::integer(7)), o), "");
  CHECK(o.has_value() && *o == 7);
  CHECK_EQ(read(Value::integer(7), o), "f: argument 1: expected int option, but got int 7");
  CHECK_EQ(read(Value::ctor("Some", Value::string("x")), o),
           "f: argument 1: expected int option, but the value in Some is string \"x\"");
  CHECK_EQ(read(Value::ctor("Other"), o), "f: argument 1: expected int option, but got Other");

  Value out;
  CHECK_EQ(write(std::optional<int>(), out), "");
  CHECK_EQ(show_value(out), "None");
  CHECK_EQ(write(std::optional<std::string>("s"), out), "");
  CHECK_EQ(show_value(out), "Some \"s\"");
}

TEST(tuples_and_pairs) {
  std::pair<int, std::string> p;
  Value v = Value::tuple({Value::integer(1), Value::string("a")});
  CHECK_EQ(read(v, p), "");
  CHECK_EQ(p.first, 1);
  CHECK_EQ(p.second, std::string("a"));

  CHECK_EQ(read(Value::tuple({Value::integer(1), Value::integer(2)}), p),
           "f: argument 1: expected int * string, but the element 2 is int 2");
  CHECK_EQ(read(Value::tuple({Value::integer(1), Value::string("a"), Value::unit()}), p),
           "f: argument 1: expected int * string, but got tuple (1, \"a\", ())");
  CHECK_EQ(read(Value::integer(1), p), "f: argument 1: expected int * string, but got int 1");

  std::tuple<int, bool, double> t;
  CHECK_EQ(read(Value::tuple({Value::integer(1), Value::boolean(true), Value::integer(3)}), t), "");
  CHECK_EQ(std::get<0>(t), 1);
  CHECK(std::get<1>(t));
  CHECK(std::get<2>(t) == 3.0);

  Value out;
  CHECK_EQ(write(std::make_pair(2, std::string("b")), out), "");
  CHECK_EQ(show_value(out), "(2, \"b\")");
}

TEST(nested_containers_name_the_whole_path) {
  std::vector<std::pair<int, std::string>> xs;
  Value row1 = Value::tuple({Value::integer(1), Value::string("a")});
  Value row2 = Value::tuple({Value::integer(2), Value::real(0.5)});
  CHECK_EQ(read(Value::list({row1, row2}), xs),
           "f: argument 1: expected (int * string) list, but the item 2, element 2 is float 0.5");

  std::vector<std::optional<int>> opts;
  Value bad = Value::list({Value::ctor("None"), Value::ctor("Some", Value::string("z"))});
  CHECK_EQ(read(bad, opts),
           "f: argument 1: expected int option list, but the item 2, value in Some is "
           "string \"z\"");
}

TEST(a_bad_result_inside_a_list_is_named) {
  Value out;
  std::vector<uint64_t> xs = {1, 18446744073709551615ULL};
  std::string error = write(xs, out);
  CHECK(error.find("the item 2 is uint64 18446744073709551615") != std::string::npos);
}

// ---------- define ----------

namespace {

struct Outcome {
  std::string output;
  std::string value;  // the value of the last expression, as text
  std::string error;  // the first error, or ""
  uint32_t line = 0;
  uint32_t col = 0;
};

Outcome run(Interpreter& interp, const std::string& source) {
  Outcome o;
  interp.set_output([&](std::string_view text) { o.output += text; });
  RunResult r = interp.run(source);
  for (const Diagnostic& d : r.diagnostics)
    if (d.severity == Severity::Error && o.error.empty()) o.error = d.message;
  if (r.error) {
    o.error = r.error->message;
    o.line = r.error->span.line;
    o.col = r.error->span.col;
  }
  o.value = show_value(r.value);
  return o;
}

std::string define_error(const std::string& signature, int64_t (*fn)(int64_t, int64_t)) {
  Interpreter interp;
  std::string error;
  CHECK(!define(interp, "f", signature, fn, &error));
  return error;
}

int64_t add_ints(int64_t a, int64_t b) { return a + b; }

}  // namespace

TEST(define_adds_a_global_function) {
  Interpreter interp;
  std::string error;
  CHECK(define(
      interp, "area", "float -> float -> float", [](double w, double h) { return w * h; }, &error));
  CHECK_EQ(error, "");
  CHECK_EQ(run(interp, "area 2.0 3.5;;").value, "7.0");
  CHECK_EQ(run(interp, "area 2 3;;").value, "6.0");  // ints are widened
}

TEST(define_adds_a_module_function) {
  Interpreter interp;
  CHECK(define(interp, "Geo", "scale", "float -> float list -> float list",
               [](double k, const std::vector<double>& xs) {
                 std::vector<double> out;
                 for (double x : xs) out.push_back(k * x);
                 return out;
               }));
  CHECK_EQ(run(interp, "Geo.scale 2.0 [1.0, 2.5];;").value, "[2.0, 5.0]");
  CHECK_EQ(run(interp, "import Geo;; Geo.scale 1.0 [];;").error, "");
}

TEST(define_accepts_a_function_pointer_and_partial_application) {
  Interpreter interp;
  CHECK(define(interp, "add", "int -> int -> int", add_ints));
  CHECK_EQ(run(interp, "let inc = add 1;; inc 41;;").value, "42");
  CHECK_EQ(run(interp, "List.map (add 10) [1, 2, 3];;").value, "[11, 12, 13]");
}

TEST(define_gives_an_interpreter_parameter_to_the_function) {
  Interpreter interp;
  CHECK(define(interp, "shout", "string -> unit",
               [](Interpreter& in, const std::string& s) { in.write(s + "!\n"); }));
  Outcome o = run(interp, "shout \"hi\";;");
  CHECK_EQ(o.error, "");
  CHECK_EQ(o.output, "hi!\n");
  CHECK_EQ(o.value, "()");
}

TEST(define_supports_a_function_without_parameters) {
  Interpreter interp;
  CHECK(define(interp, "answer", "unit -> int", [] { return 42; }));
  CHECK_EQ(run(interp, "answer ();;").value, "42");
  Outcome bad = run(interp, "answer 1;;");
  CHECK_EQ(bad.error, "answer: argument 1: expected unit, but got int 1");
}

TEST(define_supports_options_tuples_and_results) {
  Interpreter interp;
  CHECK(define(interp, "find", "int list -> int -> int option",
               [](const std::vector<int>& xs, int x) -> std::optional<int> {
                 for (size_t i = 0; i < xs.size(); ++i)
                   if (xs[i] == x) return static_cast<int>(i);
                 return std::nullopt;
               }));
  CHECK_EQ(run(interp, "find [5, 6, 7] 7;;").value, "Some 2");
  CHECK_EQ(run(interp, "find [5, 6, 7] 9;;").value, "None");
  CHECK(define(interp, "divmod", "int -> int -> int * int",
               [](int a, int b) { return std::make_pair(a / b, a % b); }));
  CHECK_EQ(run(interp, "divmod 17 5;;").value, "(3, 2)");
}

// ---------- Blame ----------

TEST(a_wrong_argument_names_the_function_and_the_script_line) {
  Interpreter interp;
  CHECK(
      define(interp, "area", "float -> float -> float", [](double w, double h) { return w * h; }));
  Outcome o = run(interp, "let a = 1;;\nlet b = area 2.0 \"x\";;");
  CHECK_EQ(o.error, "area: argument 2: expected float, but got string \"x\"");
  CHECK_EQ(o.line, 2u);
}

TEST(a_float_is_not_turned_into_an_int) {
  Interpreter interp;
  CHECK(define(interp, "twice", "int -> int", [](int x) { return x * 2; }));
  CHECK_EQ(run(interp, "twice 4;;").value, "8");
  CHECK_EQ(run(interp, "twice 4.0;;").error, "twice: argument 1: expected int, but got float 4.0");
}

TEST(a_value_out_of_range_is_refused) {
  Interpreter interp;
  CHECK(define(interp, "byte", "int -> int", [](uint8_t x) { return int{x}; }));
  CHECK_EQ(run(interp, "byte 255;;").value, "255");
  CHECK_EQ(
      run(interp, "byte 256;;").error,
      "byte: argument 1: expected int, but got int 256, which does not fit in uint8 (0 to 255)");
}

TEST(a_bad_item_in_a_list_is_named_in_the_script_error) {
  Interpreter interp;
  CHECK(define(interp, "Stats", "total", "float list -> float", [](const std::vector<double>& xs) {
    double t = 0;
    for (double x : xs) t += x;
    return t;
  }));
  CHECK_EQ(run(interp, "Stats.total [1.0, 2.0];;").value, "3.0");
  CHECK_EQ(run(interp, "Stats.total [1.0, 2.0, \"x\"];;").error,
           "Stats.total: argument 1: expected float list, but the item 3 is string \"x\"");
}

TEST(a_bad_result_is_a_script_error) {
  Interpreter interp;
  CHECK(define(interp, "big", "unit -> int", [] { return uint64_t{18446744073709551615ULL}; }));
  Outcome o = run(interp, "big ();;");
  CHECK(o.error.find("big: the host function returned a bad result: expected int") == 0);
}

TEST(a_signature_that_is_looser_than_the_cpp_type_is_checked_at_run_time) {
  Interpreter interp;
  CHECK(define(interp, "half", "number -> float", [](double x) { return x / 2; }));
  CHECK_EQ(run(interp, "half 3;;").value, "1.5");
  CHECK_EQ(run(interp, "half 3.0;;").value, "1.5");
  CHECK_EQ(run(interp, "half \"x\";;").error,
           "half: argument 1: expected float, but got string \"x\"");
}

TEST(an_exception_becomes_a_script_error) {
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
  Interpreter interp;
  CHECK(define(interp, "boom", "int -> int", [](int x) -> int {
    if (x < 0) throw std::runtime_error("negative");
    return x;
  }));
  CHECK_EQ(run(interp, "boom 1;;").value, "1");
  CHECK_EQ(run(interp, "boom (-1);;").error,
           "boom: the host function threw an exception: negative");
  // The interpreter still works afterwards.
  CHECK_EQ(run(interp, "boom 2;;").value, "2");
#endif
}

TEST(host_errors_stop_the_script_with_a_stack_trace_from_a_script_function) {
  Interpreter interp;
  CHECK(define(interp, "twice", "int -> int", [](int x) { return x * 2; }));
  RunResult r = interp.run("let f x = twice x;;\nf \"a\";;");
  CHECK(r.error.has_value());
  CHECK(r.error->message.find("twice: argument 1") == 0);
  CHECK(!r.error->trace.empty());
  CHECK_EQ(r.error->trace[0].function, std::string("f"));
}

// ---------- Registration errors ----------

TEST(define_refuses_a_signature_that_is_not_a_type) {
  CHECK(define_error("int ->", add_ints).find("f: the signature 'int ->' is not a type") == 0);
  CHECK(define_error("flot -> int -> int", add_ints).find("unknown type 'flot'") !=
        std::string::npos);
}

TEST(define_refuses_the_wrong_number_of_parameters) {
  CHECK_EQ(
      define_error("int -> int", add_ints),
      "f: the signature 'int -> int' has 1 parameter, but the C++ function needs 2 parameters");
  CHECK_EQ(define_error("int", add_ints),
           "f: the signature 'int' has 0 parameters, but the C++ function needs 2 parameters");
}

TEST(define_refuses_types_that_do_not_match) {
  CHECK_EQ(define_error("int -> string -> int", add_ints),
           "f: parameter 2: the signature says string, but the C++ function takes int");
  CHECK_EQ(define_error("int -> int -> string", add_ints),
           "f: the result: the C++ function returns int, but the signature says string");
  // A float cannot be used where C++ wants an int.
  CHECK_EQ(define_error("int -> float -> int", add_ints),
           "f: parameter 2: the signature says float, but the C++ function takes int");
  // The result is a function type, which C++ cannot return yet.
  CHECK(!define_error("int -> int -> int -> int", add_ints).empty());
}

TEST(define_refuses_a_no_parameter_function_without_unit) {
  Interpreter interp;
  std::string error;
  CHECK(!define(interp, "f", "int -> int", [] { return 1; }, &error));
  CHECK_EQ(error,
           "f: a C++ function with no parameters needs the signature 'unit -> ...', but the "
           "signature starts with int");
}

TEST(define_refuses_names_that_are_taken_or_not_valid) {
  Interpreter interp;
  std::string error;
  CHECK(!define(interp, "print", "int -> int", [](int x) { return x; }, &error));
  CHECK_EQ(error, "print is already defined");
  CHECK(!define(interp, "List", "map", "int -> int", [](int x) { return x; }, &error));
  CHECK_EQ(error, "List.map is already defined");
  CHECK(!define(interp, "Big", "int -> int", [](int x) { return x; }, &error));
  CHECK(error.find("not a valid function name") != std::string::npos);
  CHECK(!define(interp, "geo", "f", "int -> int", [](int x) { return x; }, &error));
  CHECK(error.find("not a valid module name") != std::string::npos);

  CHECK(define(interp, "mine", "int -> int", [](int x) { return x; }));
  CHECK(!define(interp, "mine", "int -> int", [](int x) { return x; }, &error));
  CHECK_EQ(error, "mine is already defined");
  CHECK(define(interp, "other", "int -> int", [](int x) { return x; }, nullptr));
}

TEST(a_refused_define_registers_nothing) {
  Interpreter interp;
  CHECK(!define(interp, "g", "string -> int", [](int x) { return x; }));
  Outcome o = run(interp, "g 1;;");
  CHECK(o.error.find("unknown") != std::string::npos);  // the name does not exist
}

// ---------- Type variables in signatures ----------

TEST(a_type_variable_needs_a_value_parameter) {
  Interpreter interp;
  std::string error;
  // `'a list` can take any list, so C++ must take any value.
  CHECK(define(
      interp, "count", "'a list -> int",
      [](const std::vector<Value>& xs) { return static_cast<int>(xs.size()); }, &error));
  CHECK_EQ(error, "");
  CHECK_EQ(run(interp, "count [1, 2, 3];;").value, "3");
  CHECK_EQ(run(interp, "count [\"a\"];;").value, "1");

  CHECK(!define(
      interp, "bad", "'a list -> int",
      [](const std::vector<int>& xs) { return static_cast<int>(xs.size()); }, &error));
  CHECK_EQ(error,
           "bad: parameter 1: the signature says 'a list, which allows any type, but the C++ "
           "function takes int list (only a Value parameter can take any type)");

  CHECK(!define(interp, "bad2", "int -> 'a", [](int x) { return x; }, &error));
  CHECK_EQ(error,
           "bad2: the result: the signature says 'a, which allows any type, but the C++ "
           "function returns int (only a Value result can be any type)");

  CHECK(define(interp, "id", "'a -> 'a", [](Value v) { return v; }));
  CHECK_EQ(run(interp, "id \"x\";;").value, "\"x\"");
}

// ---------- Overloads ----------

TEST(overloads_choose_by_the_type_of_the_argument) {
  Interpreter interp;
  Overloads shower;
  shower.add("int -> string", [](int x) { return "int " + std::to_string(x); });
  shower.add("string -> string", [](const std::string& s) { return "string " + s; });
  shower.add("bool -> string", [](bool b) { return std::string(b ? "yes" : "no"); });
  std::string error;
  CHECK(define(interp, "show", shower, &error));
  CHECK_EQ(error, "");
  CHECK_EQ(run(interp, "show 7;;").value, "\"int 7\"");
  CHECK_EQ(run(interp, "show \"a\";;").value, "\"string a\"");
  CHECK_EQ(run(interp, "show true;;").value, "\"yes\"");
}

TEST(an_exact_match_wins_over_a_widened_one) {
  Interpreter interp;
  Overloads kind;
  kind.add("int -> string", [](int) { return std::string("int"); });
  kind.add("float -> string", [](double) { return std::string("float"); });
  CHECK(define(interp, "kind", kind));
  CHECK_EQ(run(interp, "kind 1;;").value, "\"int\"");
  CHECK_EQ(run(interp, "kind 1.5;;").value, "\"float\"");
}

TEST(a_widened_match_is_used_when_there_is_no_exact_one) {
  Interpreter interp;
  Overloads f;
  f.add("float -> string -> string",
        [](double x, const std::string& s) { return s + std::to_string(static_cast<int>(x)); });
  f.add("string -> string -> string",
        [](const std::string& a, const std::string& b) { return a + b; });
  CHECK(define(interp, "f", f));
  CHECK_EQ(run(interp, "f 3 \"n\";;").value, "\"n3\"");  // 3 is widened to a float
  CHECK_EQ(run(interp, "f \"a\" \"b\";;").value, "\"ab\"");
}

TEST(overloads_with_several_parameters_and_modules) {
  Interpreter interp;
  Overloads join;
  join.add("string -> string -> string",
           [](const std::string& a, const std::string& b) { return a + b; });
  join.add("string -> int -> string",
           [](const std::string& a, int n) { return a + std::to_string(n); });
  std::string error;
  CHECK(define(interp, "Txt", "join", join, &error));
  CHECK_EQ(error, "");
  CHECK_EQ(run(interp, "Txt.join \"a\" \"b\";;").value, "\"ab\"");
  CHECK_EQ(run(interp, "Txt.join \"a\" 5;;").value, "\"a5\"");
  // Partial application chooses when all arguments are there.
  CHECK_EQ(run(interp, "let p = Txt.join \"x\";; p 1;;").value, "\"x1\"");
  CHECK_EQ(run(interp, "let p = Txt.join \"x\";; p \"y\";;").value, "\"xy\"");
}

TEST(overloads_can_take_the_interpreter) {
  Interpreter interp;
  Overloads say;
  say.add("string -> unit", [](Interpreter& in, const std::string& s) { in.write(s + "\n"); });
  say.add("int -> unit", [](Interpreter& in, int n) { in.write(std::to_string(n) + "\n"); });
  CHECK(define(interp, "say", say));
  Outcome o = run(interp, "say \"hi\";; say 5;;");
  CHECK_EQ(o.error, "");
  CHECK_EQ(o.output, "hi\n5\n");
}

TEST(overloads_check_elements_of_lists_and_options) {
  Interpreter interp;
  Overloads f;
  f.add("int list -> string", [](const std::vector<int>&) { return std::string("ints"); });
  f.add("int -> string", [](int) { return std::string("int"); });
  f.add("(int * string) -> string",
        [](const std::pair<int, std::string>&) { return std::string("pair"); });
  CHECK(define(interp, "f", f));
  CHECK_EQ(run(interp, "f [1, 2];;").value, "\"ints\"");
  CHECK_EQ(run(interp, "f 1;;").value, "\"int\"");
  CHECK_EQ(run(interp, "f (1, \"a\");;").value, "\"pair\"");
}

TEST(a_call_that_fits_no_overload_lists_the_choices) {
  Interpreter interp;
  Overloads shower;
  shower.add("int -> string", [](int) { return std::string("i"); });
  shower.add("string -> string", [](const std::string&) { return std::string("s"); });
  CHECK(define(interp, "show", shower));
  Outcome o = run(interp, "let a = 1;;\nshow true;;");
  CHECK_EQ(o.error,
           "show: no overload accepts these arguments (bool true). The overloads are: int -> "
           "string, string -> string");
  CHECK_EQ(o.line, 2u);
  CHECK_EQ(run(interp, "show [1];;").error,
           "show: no overload accepts these arguments (list [1]). The overloads are: int -> "
           "string, string -> string");
}

TEST(the_chosen_overload_still_checks_its_c_types) {
  Interpreter interp;
  Overloads f;
  f.add("int -> string", [](uint8_t x) { return std::to_string(x); });
  f.add("string -> string", [](const std::string& s) { return s; });
  CHECK(define(interp, "f", f));
  CHECK_EQ(run(interp, "f 200;;").value, "\"200\"");
  CHECK_EQ(run(interp, "f 300;;").error,
           "f: argument 1: expected int, but got int 300, which does not fit in uint8 (0 to 255)");
}

TEST(an_ambiguous_widened_call_is_an_error) {
  Interpreter interp;
  Overloads f;
  f.add("int -> float -> string", [](int, double) { return std::string("if"); });
  f.add("float -> int -> string", [](double, int) { return std::string("fi"); });
  std::string error;
  CHECK(define(interp, "f", f, &error));  // the signatures are different enough
  CHECK_EQ(error, "");
  CHECK_EQ(run(interp, "f 1 2.5;;").value, "\"if\"");
  CHECK_EQ(run(interp, "f 1.5 2;;").value, "\"fi\"");
  CHECK_EQ(run(interp, "f 1 2;;").error,
           "f: the call is ambiguous. These overloads all accept the arguments: int -> float -> "
           "string, float -> int -> string");
}

TEST(one_overload_works_like_a_plain_define) {
  Interpreter interp;
  Overloads one;
  one.add("int -> int", [](int x) { return x + 1; });
  CHECK(define(interp, "inc", one));
  CHECK_EQ(run(interp, "inc 1;;").value, "2");
  CHECK_EQ(run(interp, "inc \"a\";;").error, "inc: argument 1: expected int, but got string \"a\"");
}

TEST(overloads_refuse_signatures_that_cannot_be_told_apart) {
  Interpreter interp;
  std::string error;

  Overloads same;
  same.add("int -> int", [](int x) { return x; });
  same.add("int -> string", [](int) { return std::string(); });
  CHECK(!define(interp, "a", same, &error));
  CHECK_EQ(error,
           "a: the overloads 'int -> int' and 'int -> string' cannot be told apart: no parameter "
           "has types that exclude each other");

  Overloads number;  // 3 is both an int and a number
  number.add("int -> int", [](int x) { return x; });
  number.add("number -> int", [](double x) { return static_cast<int>(x); });
  CHECK(!define(interp, "b", number, &error));
  CHECK(error.find("cannot be told apart") != std::string::npos);

  Overloads lists;  // [] is both an int list and a string list
  lists.add("int list -> int", [](const std::vector<int>& xs) { return int(xs.size()); });
  lists.add("string list -> int",
            [](const std::vector<std::string>& xs) { return int(xs.size()); });
  CHECK(!define(interp, "c", lists, &error));
  CHECK(error.find("cannot be told apart") != std::string::npos);

  Overloads options;  // None is both
  options.add("int option -> int", [](std::optional<int>) { return 1; });
  options.add("string option -> int", [](std::optional<std::string>) { return 2; });
  CHECK(!define(interp, "d", options, &error));

  Overloads dyn;  // a Value parameter takes everything
  dyn.add("int -> int", [](int x) { return x; });
  dyn.add("'a -> int", [](Value) { return 0; });
  CHECK(!define(interp, "e", dyn, &error));

  Overloads none;
  none.add("unit -> int", [] { return 1; });
  none.add("unit -> string", [] { return std::string(); });
  CHECK(!define(interp, "g", none, &error));
}

TEST(overloads_refuse_different_numbers_of_parameters) {
  Interpreter interp;
  std::string error;
  Overloads f;
  f.add("int -> int", [](int x) { return x; });
  f.add("int -> int -> int", [](int x, int y) { return x + y; });
  CHECK(!define(interp, "f", f, &error));
  CHECK_EQ(error,
           "f: all overloads need the same number of parameters, but 'int -> int' has 1 and "
           "'int -> int -> int' has 2");
}

TEST(overloads_report_a_bad_overload_and_register_nothing) {
  Interpreter interp;
  std::string error;
  Overloads f;
  f.add("int -> int", [](int x) { return x; });
  f.add("string -> int", [](int x) { return x; });  // the C++ type does not fit the signature
  CHECK(!define(interp, "f", f, &error));
  CHECK_EQ(error, "f: parameter 1: the signature says string, but the C++ function takes int");
  CHECK(run(interp, "f 1;;").error.find("unknown") != std::string::npos);

  Overloads empty;
  CHECK(!define(interp, "g", empty, &error));
  CHECK_EQ(error, "g: the Overloads object has no functions");

  Overloads ok;
  ok.add("int -> int", [](int x) { return x; });
  CHECK(!define(interp, "print", ok, &error));
  CHECK_EQ(error, "print is already defined");
  CHECK(!define(interp, "List", "map", ok, &error));
  CHECK_EQ(error, "List.map is already defined");
}

TEST(registrations_belong_to_one_interpreter) {
  Interpreter a;
  Interpreter b;
  Overloads f;
  f.add("int -> int", [](int x) { return x + 1; });
  CHECK(define(a, "f", f));
  CHECK_EQ(run(a, "f 1;;").value, "2");
  CHECK(run(b, "f 1;;").error.find("unknown") != std::string::npos);
  // The same name can be used in the other interpreter, with another meaning.
  Overloads g;
  g.add("int -> int", [](int x) { return x * 10; });
  CHECK(define(b, "f", g));
  CHECK_EQ(run(b, "f 1;;").value, "10");
  CHECK_EQ(run(a, "f 1;;").value, "2");
}

int main() { return harness::run_all(); }