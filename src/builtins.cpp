#include "builtins.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace orchid {
namespace {

using Args = std::vector<Value>&;

// The longest list that `List.range` makes. A script can come from an untrusted source.
constexpr int64_t kMaxRange = 10'000'000;

bool want_list(Interpreter& in, const Value& v, const char* function) {
  if (v.is_list()) return true;
  in.fail(std::string(function) + " needs a list, but got " + describe_value(v));
  return false;
}

bool want_string(Interpreter& in, const Value& v, const char* function) {
  if (v.is_string()) return true;
  in.fail(std::string(function) + " needs a string, but got " + describe_value(v));
  return false;
}

bool want_int(Interpreter& in, const Value& v, const char* function) {
  if (v.is_int()) return true;
  in.fail(std::string(function) + " needs an int, but got " + describe_value(v));
  return false;
}

// The result of a test function must be a bool.
bool want_bool(Interpreter& in, const Value& v, const char* function) {
  if (v.is_bool()) return true;
  in.fail(std::string(function) + ": the function must return a bool, but it returned " +
          describe_value(v));
  return false;
}

// ---------- Global functions ----------

void register_globals(Interpreter& in) {
  in.define_function("print", 1, [](Interpreter& interp, Args a) {
    interp.write(display_value(a[0]));
    interp.write("\n");
    return Value();
  });
  in.define_function("ref", 1, [](Interpreter&, Args a) { return Value::ref(a[0]); });
  in.define_function("force", 1, [](Interpreter& interp, Args a) {
    if (!a[0].is_lazy()) {
      interp.fail("force needs a lazy value (made with 'lazy'), but got " + describe_value(a[0]));
      return Value();
    }
    return interp.force(a[0]);
  });
  in.define_function("ignore", 1, [](Interpreter&, Args) { return Value(); });
  in.define_function("fst", 1, [](Interpreter& interp, Args a) {
    if (!a[0].is_tuple() || a[0].as_tuple().items.size() != 2) {
      interp.fail("fst needs a pair, but got " + describe_value(a[0]));
      return Value();
    }
    return a[0].as_tuple().items[0];
  });
  in.define_function("snd", 1, [](Interpreter& interp, Args a) {
    if (!a[0].is_tuple() || a[0].as_tuple().items.size() != 2) {
      interp.fail("snd needs a pair, but got " + describe_value(a[0]));
      return Value();
    }
    return a[0].as_tuple().items[1];
  });
  in.define_function("failwith", 1, [](Interpreter& interp, Args a) {
    interp.fail(display_value(a[0]));
    return Value();
  });
}

// ---------- List ----------

void register_list(Interpreter& in) {
  in.define_module_function("List", "map", 2, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[1], "List.map")) return Value();
    std::vector<Value> out;
    for (const Value& x : a[1].list_items()) {
      out.push_back(interp.call(a[0], {x}));
      if (interp.failed()) return Value();
    }
    return Value::list(std::move(out));
  });

  in.define_module_function("List", "filter", 2, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[1], "List.filter")) return Value();
    std::vector<Value> out;
    for (const Value& x : a[1].list_items()) {
      Value keep = interp.call(a[0], {x});
      if (interp.failed() || !want_bool(interp, keep, "List.filter")) return Value();
      if (keep.as_bool()) out.push_back(x);
    }
    return Value::list(std::move(out));
  });

  in.define_module_function("List", "iter", 2, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[1], "List.iter")) return Value();
    for (const Value& x : a[1].list_items()) {
      interp.call(a[0], {x});
      if (interp.failed()) return Value();
    }
    return Value();
  });

  // List.fold f init xs: f is called as `f acc x`, from the left.
  in.define_module_function("List", "fold", 3, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[2], "List.fold")) return Value();
    Value acc = a[1];
    for (const Value& x : a[2].list_items()) {
      acc = interp.call(a[0], {acc, x});
      if (interp.failed()) return Value();
    }
    return acc;
  });

  in.define_module_function("List", "sum", 1, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[0], "List.sum")) return Value();
    int64_t total = 0;
    double ftotal = 0;
    bool any_float = false;
    for (const Value& x : a[0].list_items()) {
      if (x.is_int()) {
        int64_t y = x.as_int();
        bool overflow = (y > 0 && total > std::numeric_limits<int64_t>::max() - y) ||
                        (y < 0 && total < std::numeric_limits<int64_t>::min() - y);
        if (overflow) {
          interp.fail("integer overflow in List.sum");
          return Value();
        }
        total += y;
        ftotal += static_cast<double>(y);
      } else if (x.is_float()) {
        any_float = true;
        ftotal += x.as_float();
      } else {
        interp.fail("List.sum needs numbers, but the list has " + describe_value(x));
        return Value();
      }
    }
    return any_float ? Value::real(ftotal) : Value::integer(total);
  });

  // List.range a b: the ints from a up to b, not including b.
  in.define_module_function("List", "range", 2, [](Interpreter& interp, Args a) {
    if (!want_int(interp, a[0], "List.range") || !want_int(interp, a[1], "List.range"))
      return Value();
    int64_t from = a[0].as_int(), to = a[1].as_int();
    if (to <= from) return Value::empty_list();
    // Unsigned subtraction cannot overflow here, because `to > from`.
    uint64_t length = static_cast<uint64_t>(to) - static_cast<uint64_t>(from);
    bool too_long = length > static_cast<uint64_t>(kMaxRange);
    if (too_long) {
      interp.fail("List.range would make a list with more than " + std::to_string(kMaxRange) +
                  " items");
      return Value();
    }
    std::vector<Value> out;
    out.reserve(static_cast<size_t>(to - from));
    for (int64_t i = from; i < to; ++i) out.push_back(Value::integer(i));
    return Value::list(std::move(out));
  });

  in.define_module_function("List", "length", 1, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[0], "List.length")) return Value();
    int64_t n = 0;
    for (const Cons* c = a[0].as_list().head.get(); c != nullptr; c = c->tail.head.get()) ++n;
    return Value::integer(n);
  });

  in.define_module_function("List", "rev", 1, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[0], "List.rev")) return Value();
    List result;
    for (const Cons* c = a[0].as_list().head.get(); c != nullptr; c = c->tail.head.get())
      result = Value::cons(c->head, result).as_list();
    return Value::from_list(std::move(result));
  });

  in.define_module_function("List", "head", 1, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[0], "List.head")) return Value();
    if (a[0].as_list().head == nullptr) {
      interp.fail("List.head needs a list that is not empty");
      return Value();
    }
    return a[0].as_list().head->head;
  });

  in.define_module_function("List", "tail", 1, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[0], "List.tail")) return Value();
    if (a[0].as_list().head == nullptr) {
      interp.fail("List.tail needs a list that is not empty");
      return Value();
    }
    return Value::from_list(a[0].as_list().head->tail);
  });

  in.define_module_function("List", "append", 2, [](Interpreter& interp, Args a) {
    if (!want_list(interp, a[0], "List.append") || !want_list(interp, a[1], "List.append"))
      return Value();
    std::vector<Value> items = a[0].list_items();
    List result = a[1].as_list();
    for (size_t i = items.size(); i-- > 0;) result = Value::cons(items[i], result).as_list();
    return Value::from_list(std::move(result));
  });
}

// ---------- String ----------

// The number of Unicode code points: every byte except the continuation bytes of UTF-8.
int64_t count_code_points(const std::string& s) {
  int64_t n = 0;
  for (unsigned char c : s)
    if ((c & 0xC0) != 0x80) ++n;
  return n;
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

void register_string(Interpreter& in) {
  in.define_module_function("String", "length", 1, [](Interpreter& interp, Args a) {
    if (!want_string(interp, a[0], "String.length")) return Value();
    return Value::integer(count_code_points(a[0].as_string()));
  });

  // Only the letters a-z and A-Z change.
  in.define_module_function("String", "upper", 1, [](Interpreter& interp, Args a) {
    if (!want_string(interp, a[0], "String.upper")) return Value();
    std::string s = a[0].as_string();
    for (char& c : s)
      if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return Value::string(std::move(s));
  });

  in.define_module_function("String", "lower", 1, [](Interpreter& interp, Args a) {
    if (!want_string(interp, a[0], "String.lower")) return Value();
    std::string s = a[0].as_string();
    for (char& c : s)
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return Value::string(std::move(s));
  });

  // String.split s sep: the parts of s between the separators. The separator is not empty.
  in.define_module_function("String", "split", 2, [](Interpreter& interp, Args a) {
    if (!want_string(interp, a[0], "String.split") || !want_string(interp, a[1], "String.split"))
      return Value();
    const std::string& s = a[0].as_string();
    const std::string& sep = a[1].as_string();
    if (sep.empty()) {
      interp.fail("String.split needs a separator that is not empty");
      return Value();
    }
    std::vector<Value> parts;
    size_t start = 0;
    for (;;) {
      size_t at = s.find(sep, start);
      if (at == std::string::npos) break;
      parts.push_back(Value::string(s.substr(start, at - start)));
      start = at + sep.size();
    }
    parts.push_back(Value::string(s.substr(start)));
    return Value::list(std::move(parts));
  });

  // String.join sep strings
  in.define_module_function("String", "join", 2, [](Interpreter& interp, Args a) {
    if (!want_string(interp, a[0], "String.join") || !want_list(interp, a[1], "String.join"))
      return Value();
    std::string out;
    bool first = true;
    for (const Value& item : a[1].list_items()) {
      if (!want_string(interp, item, "String.join")) return Value();
      if (!first) out += a[0].as_string();
      first = false;
      out += item.as_string();
    }
    return Value::string(std::move(out));
  });

  in.define_module_function("String", "contains", 2, [](Interpreter& interp, Args a) {
    if (!want_string(interp, a[0], "String.contains") ||
        !want_string(interp, a[1], "String.contains"))
      return Value();
    return Value::boolean(a[0].as_string().find(a[1].as_string()) != std::string::npos);
  });

  in.define_module_function("String", "trim", 1, [](Interpreter& interp, Args a) {
    if (!want_string(interp, a[0], "String.trim")) return Value();
    const std::string& s = a[0].as_string();
    size_t begin = 0, end = s.size();
    while (begin < end && is_space(s[begin])) ++begin;
    while (end > begin && is_space(s[end - 1])) --end;
    return Value::string(s.substr(begin, end - begin));
  });
}

}  // namespace

void register_builtins(Interpreter& interp) {
  register_globals(interp);
  register_list(interp);
  register_string(interp);
}

}  // namespace orchid
