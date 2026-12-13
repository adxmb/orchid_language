#pragma once

// Converting values between Orchid and C++.
//
// `Convert<T>` says how a C++ type T becomes an Orchid value and back, and which Orchid type
// it has. The conversions are strict:
//
// - An `int` becomes a `float` when C++ asks for a `double` (widening). A `float` never
//   becomes an `int`.
// - A C++ integer type with fewer than 64 bits (or an unsigned one) checks the range.
// - A wrong value gives a `Mismatch`. `argument_error` and `result_error` turn a Mismatch
//   into an error message that names the function.
//
// Supported C++ types:
//
//   C++ type                              Orchid type
//   bool                                  bool
//   int8_t .. int64_t, uint8_t .. uint64_t  int      (range checked)
//   double, float                         float    (an int is widened)
//   std::string                           string
//   Value                                 dyn      (no check)
//   std::vector<T>                        T list
//   std::optional<T>                      T option
//   std::pair<A, B>, std::tuple<...>      A * B * ...
//
// Not supported yet: std::string_view (the string can be gone before the script uses it),
// records and structs (a later stage), and functions (step 7).

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "orchid/types.hpp"
#include "orchid/value.hpp"

namespace orchid {

// What is wrong with a value that cannot be converted.
struct Mismatch {
  std::string path;  // where inside the value: "item 3", "item 3, element 1". Empty: the value
  std::string what;  // the bad part, for example `string "a"` or `int 300, which does not fit ...`

  // Adds one more outer step to the path.
  void in(const std::string& step) { path = path.empty() ? step : step + ", " + path; }
};

// "area: argument 2: expected float, but got string "x"". The index starts at 1.
// A path gives: "expected float list, but item 3 is string "a"".
std::string argument_error(const std::string& function, size_t index, const std::string& expected,
                           const Mismatch& m);

// "Geo.size: the host function returned a bad result: expected int, but got ...".
std::string result_error(const std::string& function, const std::string& expected,
                         const Mismatch& m);

// The primary template has no definition. A type without a specialisation does not compile.
template <class T, class Enable = void>
struct Convert;

// ---------- bool ----------

template <>
struct Convert<bool> {
  static TyPtr type() { return Ty::boolean(); }
  static bool from_value(const Value& v, bool& out, Mismatch& m) {
    if (!v.is_bool()) {
      m.what = describe_value(v);
      return false;
    }
    out = v.as_bool();
    return true;
  }
  static bool to_value(bool x, Value& out, Mismatch&) {
    out = Value::boolean(x);
    return true;
  }
};

// ---------- integers ----------

namespace host_detail {

// "int8", "uint64", ...
template <class T>
std::string int_name() {
  return std::string(std::is_signed_v<T> ? "int" : "uint") + std::to_string(sizeof(T) * 8);
}

template <class T>
std::string int_range() {
  if constexpr (std::is_signed_v<T>) {
    return std::to_string(static_cast<long long>(std::numeric_limits<T>::min())) + " to " +
           std::to_string(static_cast<long long>(std::numeric_limits<T>::max()));
  } else {
    return "0 to " + std::to_string(static_cast<unsigned long long>(std::numeric_limits<T>::max()));
  }
}

template <class T>
bool int_fits(int64_t x) {
  if constexpr (std::is_signed_v<T>) {
    if constexpr (sizeof(T) >= 8) {
      return true;
    } else {
      return x >= static_cast<int64_t>(std::numeric_limits<T>::min()) &&
             x <= static_cast<int64_t>(std::numeric_limits<T>::max());
    }
  } else {
    if (x < 0) return false;
    if constexpr (sizeof(T) >= 8) {
      return true;
    } else {
      return static_cast<uint64_t>(x) <= static_cast<uint64_t>(std::numeric_limits<T>::max());
    }
  }
}

}  // namespace host_detail

template <class T>
struct Convert<T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>>> {
  static TyPtr type() { return Ty::integer(); }

  static bool from_value(const Value& v, T& out, Mismatch& m) {
    if (!v.is_int()) {  // a float is never turned into an int
      m.what = describe_value(v);
      return false;
    }
    int64_t x = v.as_int();
    if (!host_detail::int_fits<T>(x)) {
      m.what = describe_value(v) + ", which does not fit in " + host_detail::int_name<T>() + " (" +
               host_detail::int_range<T>() + ")";
      return false;
    }
    out = static_cast<T>(x);
    return true;
  }

  static bool to_value(T x, Value& out, Mismatch& m) {
    if constexpr (std::is_unsigned_v<T> && sizeof(T) >= 8) {
      if (x > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        m.what =
            host_detail::int_name<T>() + " " + std::to_string(static_cast<unsigned long long>(x)) +
            ", which does not fit in int (" + std::to_string(std::numeric_limits<int64_t>::min()) +
            " to " + std::to_string(std::numeric_limits<int64_t>::max()) + ")";
        return false;
      }
    }
    out = Value::integer(static_cast<int64_t>(x));
    return true;
  }
};

// ---------- floating point ----------

template <class T>
struct Convert<T, std::enable_if_t<std::is_same_v<T, double> || std::is_same_v<T, float>>> {
  static TyPtr type() { return Ty::real(); }

  static bool from_value(const Value& v, T& out, Mismatch& m) {
    if (!v.is_number()) {
      m.what = describe_value(v);
      return false;
    }
    double d = v.as_number();  // an int is widened here
    if constexpr (std::is_same_v<T, float>) {
      if (std::isfinite(d) &&
          std::fabs(d) > static_cast<double>(std::numeric_limits<float>::max())) {
        m.what = describe_value(v) + ", which does not fit in a 32-bit float";
        return false;
      }
    }
    out = static_cast<T>(d);
    return true;
  }

  static bool to_value(T x, Value& out, Mismatch&) {
    out = Value::real(static_cast<double>(x));
    return true;
  }
};

// ---------- string ----------

template <>
struct Convert<std::string> {
  static TyPtr type() { return Ty::string(); }
  static bool from_value(const Value& v, std::string& out, Mismatch& m) {
    if (!v.is_string()) {
      m.what = describe_value(v);
      return false;
    }
    out = v.as_string();
    return true;
  }
  static bool to_value(std::string x, Value& out, Mismatch&) {
    out = Value::string(std::move(x));
    return true;
  }
};

// ---------- any value ----------

template <>
struct Convert<Value> {
  static TyPtr type() { return Ty::dyn(); }
  static bool from_value(const Value& v, Value& out, Mismatch&) {
    out = v;
    return true;
  }
  static bool to_value(Value x, Value& out, Mismatch&) {
    out = std::move(x);
    return true;
  }
};

// ---------- list ----------

template <class T>
struct Convert<std::vector<T>> {
  static TyPtr type() { return Ty::list(Convert<T>::type()); }

  static bool from_value(const Value& v, std::vector<T>& out, Mismatch& m) {
    if (!v.is_list()) {
      m.what = describe_value(v);
      return false;
    }
    std::vector<T> items;
    size_t i = 0;
    for (const Value& item : v.list_items()) {
      ++i;
      T x{};
      if (!Convert<T>::from_value(item, x, m)) {
        m.in("item " + std::to_string(i));
        return false;
      }
      items.push_back(std::move(x));
    }
    out = std::move(items);
    return true;
  }

  static bool to_value(std::vector<T> xs, Value& out, Mismatch& m) {
    std::vector<Value> items;
    items.reserve(xs.size());
    size_t i = 0;
    for (T& x : xs) {
      ++i;
      Value item;
      if (!Convert<T>::to_value(std::move(x), item, m)) {
        m.in("item " + std::to_string(i));
        return false;
      }
      items.push_back(std::move(item));
    }
    out = Value::list(std::move(items));
    return true;
  }
};

// ---------- option ----------

template <class T>
struct Convert<std::optional<T>> {
  static TyPtr type() { return Ty::option(Convert<T>::type()); }

  static bool from_value(const Value& v, std::optional<T>& out, Mismatch& m) {
    if (v.is_ctor() && v.as_ctor().name == "None" && !v.as_ctor().has_arg) {
      out.reset();
      return true;
    }
    if (v.is_ctor() && v.as_ctor().name == "Some" && v.as_ctor().has_arg) {
      T x{};
      if (!Convert<T>::from_value(v.as_ctor().arg, x, m)) {
        m.in("value in Some");
        return false;
      }
      out = std::move(x);
      return true;
    }
    m.what = describe_value(v);
    return false;
  }

  static bool to_value(std::optional<T> x, Value& out, Mismatch& m) {
    if (!x) {
      out = Value::ctor("None");
      return true;
    }
    Value inner;
    if (!Convert<T>::to_value(std::move(*x), inner, m)) {
      m.in("value in Some");
      return false;
    }
    out = Value::ctor("Some", std::move(inner));
    return true;
  }
};

// ---------- tuple and pair ----------

template <class... Ts>
struct Convert<std::tuple<Ts...>> {
  static_assert(sizeof...(Ts) >= 2, "a tuple type needs at least two elements");

  static TyPtr type() { return Ty::tuple({Convert<Ts>::type()...}); }

  static bool from_value(const Value& v, std::tuple<Ts...>& out, Mismatch& m) {
    if (!v.is_tuple() || v.as_tuple().items.size() != sizeof...(Ts)) {
      m.what = describe_value(v);
      return false;
    }
    std::tuple<Ts...> result;
    if (!read<0>(v.as_tuple().items, result, m)) return false;
    out = std::move(result);
    return true;
  }

  static bool to_value(std::tuple<Ts...> x, Value& out, Mismatch& m) {
    std::vector<Value> items;
    if (!write<0>(x, items, m)) return false;
    out = Value::tuple(std::move(items));
    return true;
  }

 private:
  template <size_t I>
  static bool read(const std::vector<Value>& items, std::tuple<Ts...>& result, Mismatch& m) {
    if constexpr (I == sizeof...(Ts)) {
      return true;
    } else {
      using E = std::tuple_element_t<I, std::tuple<Ts...>>;
      if (!Convert<E>::from_value(items[I], std::get<I>(result), m)) {
        m.in("element " + std::to_string(I + 1));
        return false;
      }
      return read<I + 1>(items, result, m);
    }
  }

  template <size_t I>
  static bool write(std::tuple<Ts...>& x, std::vector<Value>& items, Mismatch& m) {
    if constexpr (I == sizeof...(Ts)) {
      return true;
    } else {
      using E = std::tuple_element_t<I, std::tuple<Ts...>>;
      Value item;
      if (!Convert<E>::to_value(std::move(std::get<I>(x)), item, m)) {
        m.in("element " + std::to_string(I + 1));
        return false;
      }
      items.push_back(std::move(item));
      return write<I + 1>(x, items, m);
    }
  }
};

template <class A, class B>
struct Convert<std::pair<A, B>> {
  static TyPtr type() { return Convert<std::tuple<A, B>>::type(); }

  static bool from_value(const Value& v, std::pair<A, B>& out, Mismatch& m) {
    std::tuple<A, B> t;
    if (!Convert<std::tuple<A, B>>::from_value(v, t, m)) return false;
    out = {std::move(std::get<0>(t)), std::move(std::get<1>(t))};
    return true;
  }

  static bool to_value(std::pair<A, B> x, Value& out, Mismatch& m) {
    return Convert<std::tuple<A, B>>::to_value(
        std::tuple<A, B>(std::move(x.first), std::move(x.second)), out, m);
  }
};

}  // namespace orchid