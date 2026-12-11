// A small test harness shared by all test programs. It has no external dependencies.
// You can move to Catch2 or GoogleTest later.
#pragma once

#include <iostream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace harness {

inline int g_checks = 0;
inline int g_failures = 0;

struct TestCase {
  const char* name;
  void (*fn)();
};
inline std::vector<TestCase>& all_tests() {
  static std::vector<TestCase> tests;
  return tests;
}
struct Register {
  Register(const char* name, void (*fn)()) { all_tests().push_back({name, fn}); }
};

inline std::string show(const std::string& s) { return "\"" + s + "\""; }
inline std::string show(std::string_view s) { return "\"" + std::string(s) + "\""; }
inline std::string show(const char* s) { return "\"" + std::string(s) + "\""; }
template <class T>
std::string show(const T& v) {
  if constexpr (std::is_arithmetic_v<T>)
    return std::to_string(v);
  else
    return "<value>";
}

inline int run_all() {
  for (const TestCase& t : all_tests()) {
    int before = g_failures;
    // Print the name first and flush, so a crash shows which test was running.
    std::cout << "  " << t.name << " ... " << std::flush;
    t.fn();
    std::cout << (g_failures == before ? "ok" : "FAIL") << '\n';
  }
  std::cout << '\n'
            << all_tests().size() << " tests, " << g_checks << " checks, " << g_failures
            << " failures\n";
  return g_failures == 0 ? 0 : 1;
}

}  // namespace harness

#define TEST(name)                                       \
  static void name();                                    \
  static harness::Register register_##name(#name, name); \
  static void name()

#define CHECK(cond)                                                              \
  do {                                                                           \
    ++harness::g_checks;                                                         \
    if (!(cond)) {                                                               \
      ++harness::g_failures;                                                     \
      std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond "\n"; \
    }                                                                            \
  } while (0)

// The values are copied, because (a) can refer into a temporary.
#define CHECK_EQ(a, b)                                                                   \
  do {                                                                                   \
    ++harness::g_checks;                                                                 \
    const auto va_ = (a);                                                                \
    const auto vb_ = (b);                                                                \
    if (!(va_ == vb_)) {                                                                 \
      ++harness::g_failures;                                                             \
      std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK_EQ failed: " #a " == " #b     \
                << "\n    left:  " << show(va_) << "\n    right: " << show(vb_) << '\n'; \
    }                                                                                    \
  } while (0)
