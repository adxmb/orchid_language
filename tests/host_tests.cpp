// Tests for the conversion between Orchid values and C++ values (host.hpp).

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "orchid/host.hpp"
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

int main() { return harness::run_all(); }