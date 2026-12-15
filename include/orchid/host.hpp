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
// Adding a C++ function to a script (see `define` at the end of this file):
//
//   std::string error;
//   define(interp, "area", "float -> float -> float", [](double w, double h) { return w * h; },
//          &error);
//
// `define` reads the C++ parameter types, compares them with the signature text, and
// registers the function. Every call converts the arguments and the result. A wrong value is
// a script error with the name of the function, the parameter, and the script line.
//
// One name can have several C++ functions with different signatures (see `Overloads`):
//
//   Overloads describe;
//   describe.add("int -> string", [](int x) { return "int " + std::to_string(x); });
//   describe.add("string -> string", [](const std::string& s) { return "string " + s; });
//   define(interp, "describe", describe, &error);
//
// The host does not keep global state: every registration belongs to one Interpreter.
//
// A function that can fail in an expected way (a missing file, say) returns a `Result`, which
// the script sees as an Orchid `result` value (`Ok x` or `Error e`):
//
//   define(interp, "parse", "string -> (int, string) result",
//          [](const std::string& s) { return Result<int, std::string>::Ok(std::stoi(s)); });
//
// `std::monostate` is the C++ type of the unit value `()`, for example in
// `Result<std::monostate, std::string>`, the C++ type of `(unit, string) result`.
//
// Not supported yet: std::string_view (the string can be gone before the script uses it),
// records and structs (a later stage), and functions (step 7).

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "orchid/interpreter.hpp"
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

// ---------- unit ----------

// `std::monostate` is the C++ type of the unit value `()`. (A function that returns `void`
// already gives unit. This type is for the inside of other types, such as a `Result`.)
template <>
struct Convert<std::monostate> {
  static TyPtr type() { return Ty::unit(); }
  static bool from_value(const Value& v, std::monostate&, Mismatch& m) {
    if (!v.is_unit()) {
      m.what = describe_value(v);
      return false;
    }
    return true;
  }
  static bool to_value(std::monostate, Value& out, Mismatch&) {
    out = Value();
    return true;
  }
};

// ---------- result ----------

// The C++ side of the Orchid type `(T, E) result`: either `Ok` with a T, or `Error` with an E.
// Use it for the expected failures of a host function, so that the script can handle them
// with `match`. (A mistake in the program, such as a wrong argument, is a script error.)
//
//   Result<std::string, std::string> r = Result<std::string, std::string>::Ok("text");
//   Result<std::string, std::string> f = Result<std::string, std::string>::Error("no such file");
template <class T, class E>
class Result {
 public:
  static Result Ok(T value) {
    return Result(std::variant<T, E>(std::in_place_index<0>, std::move(value)));
  }
  static Result Error(E value) {
    return Result(std::variant<T, E>(std::in_place_index<1>, std::move(value)));
  }

  Result() = default;  // an `Ok` with a default T, so that `Convert` can fill it in

  bool is_ok() const { return state_.index() == 0; }
  const T& ok_value() const { return std::get<0>(state_); }
  const E& error_value() const { return std::get<1>(state_); }

 private:
  explicit Result(std::variant<T, E> state) : state_(std::move(state)) {}
  std::variant<T, E> state_;
};

template <class T, class E>
struct Convert<Result<T, E>> {
  static TyPtr type() { return Ty::result(Convert<T>::type(), Convert<E>::type()); }

  static bool from_value(const Value& v, Result<T, E>& out, Mismatch& m) {
    if (v.is_ctor() && v.as_ctor().has_arg && v.as_ctor().name == "Ok") {
      T x{};
      if (!Convert<T>::from_value(v.as_ctor().arg, x, m)) {
        m.in("value in Ok");
        return false;
      }
      out = Result<T, E>::Ok(std::move(x));
      return true;
    }
    if (v.is_ctor() && v.as_ctor().has_arg && v.as_ctor().name == "Error") {
      E x{};
      if (!Convert<E>::from_value(v.as_ctor().arg, x, m)) {
        m.in("value in Error");
        return false;
      }
      out = Result<T, E>::Error(std::move(x));
      return true;
    }
    m.what = describe_value(v);
    return false;
  }

  static bool to_value(Result<T, E> x, Value& out, Mismatch& m) {
    Value inner;
    if (x.is_ok()) {
      if (!Convert<T>::to_value(x.ok_value(), inner, m)) {
        m.in("value in Ok");
        return false;
      }
      out = Value::ctor("Ok", std::move(inner));
    } else {
      if (!Convert<E>::to_value(x.error_value(), inner, m)) {
        m.in("value in Error");
        return false;
      }
      out = Value::ctor("Error", std::move(inner));
    }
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

// ---------- Adding C++ functions to a script ----------

namespace host_detail {

// What a signature that was checked against C++ types means.
struct Checked {
  std::vector<TyPtr> params;  // the Orchid parameter types of the signature (at least one)
  TyPtr result;               // the Orchid result type of the signature
};

// The name must be a valid name that the interpreter does not have yet.
// Returns false and sets `error` when it is not.
bool check_name(Interpreter& interp, std::string_view module, std::string_view name,
                std::string& error);

// Checks the signature text against the C++ types. `cpp_params` are the Orchid types of the
// C++ parameters (without a leading Interpreter&). A C++ function with no parameters needs the
// signature `unit -> R`. Returns false and sets `error` when something is wrong.
bool check_signature(const std::string& display, std::string_view signature,
                     const std::vector<TyPtr>& cpp_params, const TyPtr& cpp_result,
                     Checked& checked, std::string& error);

// check_name, check_signature, and then the registration with the interpreter.
bool check_and_register(Interpreter& interp, std::string_view module, std::string_view name,
                        std::string_view signature, const std::vector<TyPtr>& cpp_params,
                        const TyPtr& cpp_result, BuiltinFn fn, std::string& error);

// ---- What a callable looks like ----

template <class F>
struct FnTraits;
template <class R, class... A>
struct FnTraits<R(A...)> {
  using Result = R;
  using Args = std::tuple<A...>;
};
template <class R, class... A>
struct FnTraits<R (*)(A...)> : FnTraits<R(A...)> {};
template <class R, class... A>
struct FnTraits<R (*)(A...) noexcept> : FnTraits<R(A...)> {};
template <class C, class R, class... A>
struct FnTraits<R (C::*)(A...)> : FnTraits<R(A...)> {};
template <class C, class R, class... A>
struct FnTraits<R (C::*)(A...) const> : FnTraits<R(A...)> {};
template <class C, class R, class... A>
struct FnTraits<R (C::*)(A...) noexcept> : FnTraits<R(A...)> {};
template <class C, class R, class... A>
struct FnTraits<R (C::*)(A...) const noexcept> : FnTraits<R(A...)> {};

// A lambda (or other function object) has one operator(). A function pointer is its own type.
template <class F, class = void>
struct CallTraits : FnTraits<decltype(&F::operator())> {};
template <class R, class... A>
struct CallTraits<R (*)(A...), void> : FnTraits<R(A...)> {};
template <class R, class... A>
struct CallTraits<R (*)(A...) noexcept, void> : FnTraits<R(A...)> {};

// Splits off a leading `Interpreter&` and removes const and references from the rest.
template <class Tuple>
struct SplitArgs;
template <class... A>
struct SplitArgs<std::tuple<Interpreter&, A...>> {
  static constexpr bool has_interp = true;
  using Params = std::tuple<std::decay_t<A>...>;
};
template <class... A>
struct SplitArgs<std::tuple<A...>> {
  static constexpr bool has_interp = false;
  using Params = std::tuple<std::decay_t<A>...>;
};

template <class Tuple>
struct ParamTypes;
template <class... P>
struct ParamTypes<std::tuple<P...>> {
  static std::vector<TyPtr> get() { return {Convert<P>::type()...}; }
};

template <class R>
TyPtr result_type() {
  if constexpr (std::is_void_v<R>) {
    return Ty::unit();
  } else {
    return Convert<std::decay_t<R>>::type();
  }
}

// ---- The function that the interpreter calls ----

template <class F, bool HasInterp, class R, class Params>
struct Invoker;

template <class F, bool HasInterp, class R, class... P>
struct Invoker<F, HasInterp, R, std::tuple<P...>> {
  F fn;
  std::string name;  // for messages: "area" or "Geo.scale"

  Value operator()(Interpreter& in, std::vector<Value>& args) {
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
    try {
      return run(in, args, std::index_sequence_for<P...>{});
    } catch (const std::exception& e) {
      in.fail(name + ": the host function threw an exception: " + e.what());
    } catch (...) {
      in.fail(name + ": the host function threw an exception");
    }
    return Value();
#else
    return run(in, args, std::index_sequence_for<P...>{});
#endif
  }

 private:
  template <size_t... I>
  Value run(Interpreter& in, std::vector<Value>& args, std::index_sequence<I...>) {
    if constexpr (sizeof...(P) == 0) {
      if (!args[0].is_unit()) {  // a function without parameters is called as `f ()`
        Mismatch m;
        m.what = describe_value(args[0]);
        in.fail(argument_error(name, 1, "unit", m));
        return Value();
      }
    }
    std::tuple<P...> values;
    bool good = ([&]() {
      Mismatch m;
      if (Convert<P>::from_value(args[I], std::get<I>(values), m)) return true;
      in.fail(argument_error(name, I + 1, to_string(*Convert<P>::type()), m));
      return false;
    }() && ...);
    if (!good) return Value();

    if constexpr (std::is_void_v<R>) {
      call(in, values, std::index_sequence<I...>{});
      return Value();
    } else {
      R result = call(in, values, std::index_sequence<I...>{});
      Value out;
      Mismatch m;
      if (!Convert<std::decay_t<R>>::to_value(std::move(result), out, m)) {
        in.fail(result_error(name, to_string(*Convert<std::decay_t<R>>::type()), m));
        return Value();
      }
      return out;
    }
  }

  template <size_t... I>
  R call(Interpreter& in, std::tuple<P...>& values, std::index_sequence<I...>) {
    if constexpr (HasInterp) {
      return fn(in, std::move(std::get<I>(values))...);
    } else {
      (void)in;
      return fn(std::move(std::get<I>(values))...);
    }
  }
};

template <class F>
bool define_impl(Interpreter& interp, std::string_view module, std::string_view name,
                 std::string_view signature, F&& fn, std::string* error) {
  using Fn = std::decay_t<F>;
  using Traits = CallTraits<Fn>;
  using Split = SplitArgs<typename Traits::Args>;
  using R = typename Traits::Result;
  using Params = typename Split::Params;

  std::string display =
      module.empty() ? std::string(name) : std::string(module) + "." + std::string(name);

  std::string message;
  bool ok = check_and_register(
      interp, module, name, signature, ParamTypes<Params>::get(), result_type<R>(),
      BuiltinFn(Invoker<Fn, Split::has_interp, R, Params>{std::forward<F>(fn), display}), message);
  if (!ok && error != nullptr) *error = message;
  return ok;
}

}  // namespace host_detail

class Overloads;

namespace host_detail {
// The define templates below are for one callable. They must not take an Overloads object.
template <class F>
using not_overloads = std::enable_if_t<!std::is_same_v<std::decay_t<F>, Overloads>>;
}  // namespace host_detail

// Adds a global function. `fn` is a lambda, a function pointer, or another function object
// with one `operator()`. It may take a first parameter `Interpreter&` (not part of the
// signature). The other parameters and the result must be types that `Convert` supports.
// A function with no parameters has the signature `unit -> R` and is called as `f ()`.
//
// Returns false and sets `error` (if it is not null) when the signature is wrong or does not
// match the C++ types, or when the name is already used. Nothing is registered then.
//
// The signature may be looser than the C++ types. For example, the signature `number -> float`
// with a C++ `double` parameter: Orchid accepts any number, and the conversion decides.
// A type variable in the signature (`'a`) says "any type". Only a C++ type that can hold any
// value (`Value`) fits it, for example `'a list -> int` with a `std::vector<Value>` parameter.
// A `'a` against `int` is an error, because the function would not work for other types.
template <class F, class = host_detail::not_overloads<F>>
bool define(Interpreter& interp, std::string_view name, std::string_view signature, F&& fn,
            std::string* error = nullptr) {
  return host_detail::define_impl(interp, "", name, signature, std::forward<F>(fn), error);
}

// Adds a function to a module (`Geo.scale`). The module is created when it does not exist.
template <class F, class = host_detail::not_overloads<F>>
bool define(Interpreter& interp, std::string_view module, std::string_view name,
            std::string_view signature, F&& fn, std::string* error = nullptr) {
  return host_detail::define_impl(interp, module, name, signature, std::forward<F>(fn), error);
}

// ---------- Overloads ----------

// Several C++ functions that share one Orchid name. Each has its own signature.
//
//   Overloads show;
//   show.add("int -> string", [](int x) { return std::to_string(x); });
//   show.add("float -> string", [](double x) { return std::to_string(x); });
//   define(interp, "show", show);
//
// Rules:
// - All overloads have the same number of parameters. (A function can be called with fewer
//   arguments than it has parameters, so overloads of different sizes would be ambiguous.)
// - Two overloads must differ in at least one parameter in a way that no value can match both.
//   `int` and `string` differ. `int` and `float` differ. `number` and `int` do not (3 is both).
//   `int list` and `string list` do not (`[]` is both), and neither do two `option` types.
//   Registration fails with an error that names both signatures.
// - Widening must not decide between two overloads. `int -> float -> _` and `float -> int -> _`
//   are refused, because the call `f 1 2` fits both only by widening an int to a float, and
//   neither is an exact match. `int -> _` and `float -> _` are fine: `f 1` is exact for the
//   first. The test is careful, so it can refuse a set that would work in practice.
// - Each overload is checked against its C++ types, like a single `define`.
//
// The interpreter chooses at each call, from the values of the arguments:
// 1. The overloads whose parameter types accept the values exactly (an int is not a float).
// 2. If there is none, the overloads that accept them with an int widened to a float.
// 3. Exactly one overload must remain. If none accepts the call, the call is an error that
//    lists the choices. (Registration makes sure that two never remain.)
class Overloads {
 public:
  struct Entry {
    std::string signature;
    std::vector<TyPtr> cpp_params;
    TyPtr cpp_result;
    // Makes the function for the interpreter. The text is the name for messages.
    std::function<BuiltinFn(const std::string&)> make;
  };

  // Adds one overload. A mistake in the signature shows when `define` runs.
  template <class F>
  Overloads& add(std::string_view signature, F&& fn) {
    using Fn = std::decay_t<F>;
    using Traits = host_detail::CallTraits<Fn>;
    using Split = host_detail::SplitArgs<typename Traits::Args>;
    using R = typename Traits::Result;
    using Params = typename Split::Params;

    Entry e;
    e.signature = std::string(signature);
    e.cpp_params = host_detail::ParamTypes<Params>::get();
    e.cpp_result = host_detail::result_type<R>();
    e.make = [fn = Fn(std::forward<F>(fn))](const std::string& display) {
      return BuiltinFn(host_detail::Invoker<Fn, Split::has_interp, R, Params>{fn, display});
    };
    entries_.push_back(std::move(e));
    return *this;
  }

  const std::vector<Entry>& entries() const { return entries_; }

 private:
  std::vector<Entry> entries_;
};

// Adds a global function with overloads. Same errors as `define` for one function, and the
// overload rules above. Nothing is registered when there is an error.
bool define(Interpreter& interp, std::string_view name, const Overloads& overloads,
            std::string* error = nullptr);

// The same for a function in a module.
bool define(Interpreter& interp, std::string_view module, std::string_view name,
            const Overloads& overloads, std::string* error = nullptr);

}  // namespace orchid