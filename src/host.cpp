#include "orchid/host.hpp"

namespace orchid {
namespace {

// "got string "a"" for a bad value, and "item 3 is string "a"" for a bad part of it.
std::string problem(const Mismatch& m) {
  if (m.path.empty()) return "got " + m.what;
  return "the " + m.path + " is " + m.what;
}

}  // namespace

std::string argument_error(const std::string& function, size_t index, const std::string& expected,
                           const Mismatch& m) {
  return function + ": argument " + std::to_string(index) + ": expected " + expected + ", but " +
         problem(m);
}

std::string result_error(const std::string& function, const std::string& expected,
                         const Mismatch& m) {
  return function + ": the host function returned a bad result: expected " + expected + ", but " +
         problem(m);
}

}  // namespace orchid