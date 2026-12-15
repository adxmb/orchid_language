#include "orchid/host.hpp"

#include <cctype>
#include <memory>

#include "orchid/parser.hpp"

namespace orchid {
namespace {
bool matches(const Value& v, const Ty& t, bool widen);  // defined in the Overloads section
}  // namespace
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

namespace host_detail {
namespace {

bool is_name(std::string_view s, bool capital) {
  if (s.empty()) return false;
  unsigned char first = static_cast<unsigned char>(s[0]);
  if (capital ? !std::isupper(first) : !(std::islower(first) || first == '_')) return false;
  for (char c : s) {
    unsigned char u = static_cast<unsigned char>(c);
    if (!(std::isalnum(u) || c == '_' || c == '\'')) return false;
  }
  return true;
}

std::string plural(size_t n, const char* word) {
  return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
}

std::string display_name(std::string_view module, std::string_view name) {
  return module.empty() ? std::string(name) : std::string(module) + "." + std::string(name);
}

// A type variable in the signature means "any type". The C++ type must be able to hold any
// value, which is `Value` (dyn). Returns the part of the signature type that breaks this rule,
// or null.
const Ty* variable_without_dyn(const Ty& sig, const Ty& cpp) {
  if (sig.kind() == Ty::Kind::Var) return cpp.kind() == Ty::Kind::Dyn ? nullptr : &sig;
  if (sig.kind() != cpp.kind() || sig.args().size() != cpp.args().size()) return nullptr;
  for (size_t i = 0; i < sig.args().size(); ++i)
    if (const Ty* bad = variable_without_dyn(*sig.args()[i], *cpp.args()[i])) return bad;
  return nullptr;
}

}  // namespace

bool check_name(Interpreter& interp, std::string_view module, std::string_view name,
                std::string& error) {
  if (!is_name(name, false)) {
    error =
        "'" + std::string(name) + "' is not a valid function name (start with a lowercase letter)";
    return false;
  }
  if (!module.empty() && !is_name(module, true)) {
    error =
        "'" + std::string(module) + "' is not a valid module name (start with a capital letter)";
    return false;
  }
  ResolveOptions names = interp.resolve_options();
  bool taken = false;
  if (module.empty()) {
    taken = names.globals.count(std::string(name)) > 0;
  } else {
    auto it = names.modules.find(std::string(module));
    taken = it != names.modules.end() && it->second.count(std::string(name)) > 0;
  }
  if (taken) {
    error = display_name(module, name) + " is already defined";
    return false;
  }
  return true;
}

// Does one type variable occur in more than one place? A host function cannot keep the promise
// that two places have the same type, because nothing checks it at run time.
bool has_repeated_variable(const Ty& t, std::vector<uint32_t>& seen) {
  if (t.kind() == Ty::Kind::Var) {
    for (uint32_t v : seen)
      if (v == t.var()) return true;
    seen.push_back(t.var());
    return false;
  }
  for (const TyPtr& a : t.args())
    if (has_repeated_variable(*a, seen)) return true;
  return false;
}

bool check_signature(const std::string& display, std::string_view signature,
                     const std::vector<TyPtr>& cpp_params, const TyPtr& cpp_result,
                     Checked& checked, std::string& error) {
  TypeEnv env;
  std::string why;
  std::optional<Scheme> scheme = parse_signature(signature, env, &why);
  if (!scheme) {
    error = display + ": the signature '" + std::string(signature) + "' is not a type: " + why;
    return false;
  }

  {
    std::vector<uint32_t> seen;
    if (has_repeated_variable(*scheme->type, seen)) {
      error = display + ": the signature '" + std::string(signature) +
              "' uses one type variable in more than one place. A host function cannot promise "
              "that these types are the same, because nothing checks it. Use a different "
              "variable for each place, or use dyn";
      return false;
    }
  }

  // A C++ function with no parameters is `unit -> R`. It still has one Orchid parameter.
  const size_t n = cpp_params.size();
  std::vector<TyPtr> sig_params;
  TyPtr rest = scheme->type;
  size_t wanted = n == 0 ? 1 : n;
  while (sig_params.size() < wanted && rest->kind() == Ty::Kind::Fun) {
    sig_params.push_back(rest->from());
    rest = rest->to();
  }
  if (sig_params.size() < wanted) {
    error = display + ": the signature '" + std::string(signature) + "' has " +
            plural(sig_params.size(), "parameter") + ", but the C++ function needs " +
            plural(wanted, "parameter");
    return false;
  }
  if (n == 0) {
    if (sig_params[0]->kind() != Ty::Kind::Prim || sig_params[0]->prim() != Prim::Unit) {
      error = display +
              ": a C++ function with no parameters needs the signature 'unit -> ...', "
              "but the signature starts with " +
              to_string(*sig_params[0]);
      return false;
    }
  }
  for (size_t i = 0; i < n; ++i) {
    if (compatible(*sig_params[i], *cpp_params[i]) == Compat::No) {
      error = display + ": parameter " + std::to_string(i + 1) + ": the signature says " +
              to_string(*sig_params[i]) + ", but the C++ function takes " +
              to_string(*cpp_params[i]);
      return false;
    }
    if (variable_without_dyn(*sig_params[i], *cpp_params[i]) != nullptr) {
      error = display + ": parameter " + std::to_string(i + 1) + ": the signature says " +
              to_string(*sig_params[i]) + ", which allows any type, but the C++ function takes " +
              to_string(*cpp_params[i]) + " (only a Value parameter can take any type)";
      return false;
    }
  }
  if (compatible(*cpp_result, *rest) == Compat::No) {
    error = display + ": the result: the C++ function returns " + to_string(*cpp_result) +
            ", but the signature says " + to_string(*rest);
    return false;
  }
  if (variable_without_dyn(*rest, *cpp_result) != nullptr) {
    error = display + ": the result: the signature says " + to_string(*rest) +
            ", which allows any type, but the C++ function returns " + to_string(*cpp_result) +
            " (only a Value result can be any type)";
    return false;
  }

  checked.params = std::move(sig_params);
  checked.result = rest;
  return true;
}

// The result that the C++ function returns can differ from the declared result type:
// - A declared `float` with a C++ integer: the int becomes a float. (The type system allows
//   int -> float, so the script must see a float.)
// - A C++ `Value` with a declared type that is not open: the value is checked here, because
//   nothing else would stop a wrong type from reaching the script.
// Other results already have the right form (`Convert` made them).
BuiltinFn checked_result(BuiltinFn fn, const TyPtr& declared, const TyPtr& cpp,
                         const std::string& display) {
  auto is_prim = [](const Ty& t, Prim p) { return t.kind() == Ty::Kind::Prim && t.prim() == p; };
  const bool to_float = is_prim(*declared, Prim::Float) && !is_prim(*cpp, Prim::Float);
  const bool open = declared->kind() == Ty::Kind::Dyn || declared->kind() == Ty::Kind::Var;
  const bool check = cpp->kind() == Ty::Kind::Dyn && !open;
  if (!to_float && !check) return fn;
  return [fn = std::move(fn), declared, to_float, check, display](Interpreter& in,
                                                                  std::vector<Value>& args) {
    Value v = fn(in, args);
    if (in.failed()) return v;
    if (to_float && v.is_int()) return Value::real(static_cast<double>(v.as_int()));
    if (check && !matches(v, *declared, false) && !(to_float && v.is_float())) {
      Mismatch m;
      m.what = describe_value(v);
      in.fail(result_error(display, to_string(*declared), m));
      return Value();
    }
    return v;
  };
}

bool check_and_register(Interpreter& interp, std::string_view module, std::string_view name,
                        std::string_view signature, const std::vector<TyPtr>& cpp_params,
                        const TyPtr& cpp_result, BuiltinFn fn, std::string& error) {
  if (!check_name(interp, module, name, error)) return false;
  Checked checked;
  if (!check_signature(display_name(module, name), signature, cpp_params, cpp_result, checked,
                       error))
    return false;
  fn = checked_result(std::move(fn), checked.result, cpp_result, display_name(module, name));
  if (module.empty()) {
    interp.define_function(std::string(name), checked.params.size(), std::move(fn));
  } else {
    interp.define_module_function(std::string(module), std::string(name), checked.params.size(),
                                  std::move(fn));
  }
  return true;
}

}  // namespace host_detail

// ---------- Overloads ----------

namespace {

// Can some value have both types (exactly, with no widening)? The test is on purpose too
// careful: it says "overlap" when it is not sure. Two lists overlap because `[]` is both, and
// two options overlap because `None` is both.
bool overlap(const Ty& a, const Ty& b) {
  if (a.kind() == Ty::Kind::Dyn || a.kind() == Ty::Kind::Var || b.kind() == Ty::Kind::Dyn ||
      b.kind() == Ty::Kind::Var)
    return true;
  if (a.kind() != b.kind()) return false;
  switch (a.kind()) {
    case Ty::Kind::Prim: {
      Prim x = a.prim(), y = b.prim();
      if (x == Prim::Number) return is_numeric(y);
      if (y == Prim::Number) return is_numeric(x);
      return x == y;
    }
    case Ty::Kind::Con: return a.name() == b.name();
    case Ty::Kind::Tuple:
      if (a.args().size() != b.args().size()) return false;
      for (size_t i = 0; i < a.args().size(); ++i)
        if (!overlap(*a.args()[i], *b.args()[i])) return false;
      return true;
    default: return true;  // two function types
  }
}

// Do all parameters of the two overloads overlap, so that some call fits both?
bool indistinguishable(const std::vector<TyPtr>& a, const std::vector<TyPtr>& b) {
  for (size_t i = 0; i < a.size(); ++i)
    if (!overlap(*a[i], *b[i])) return false;
  return true;
}

// ---- Ambiguity through widening ----
//
// The call picks an exact match first. It widens an int to a float only when no overload is
// an exact match. So two overloads are a problem when some call fits both only after widening:
// neither is exact, and the call has no best choice. Example: `int -> float -> _` and
// `float -> int -> _` with the call `f 1 2`.
//
// For one parameter, the analysis lists what can happen to the values that fit both types:
// "A widens" (A needs an int as a float), "B widens", both, or neither. An outcome is a
// number 0 to 3 (bit 0 = A widens, bit 1 = B widens). A set of outcomes is a bit mask.
using Mask = unsigned;

Mask combine(Mask s, Mask t) {  // the outcomes of two parameters (or tuple items) together
  Mask r = 0;
  for (unsigned i = 0; i < 4; ++i)
    for (unsigned j = 0; j < 4; ++j)
      if ((s >> i & 1u) && (t >> j & 1u)) r |= 1u << (i | j);
  return r;
}

Mask closure(Mask s) {  // a list has many items, and each can add an outcome
  for (;;) {
    Mask n = s | combine(s, s);
    if (n == s) return s;
    s = n;
  }
}

bool is_any(const Ty& t) { return t.kind() == Ty::Kind::Dyn || t.kind() == Ty::Kind::Var; }

// For a type against "any value" (dyn): can a value need widening for this type?
// The result is a mask over {0 = no widening, 1 = widening}.
Mask self_widening(const Ty& t) {
  switch (t.kind()) {
    case Ty::Kind::Prim: return t.prim() == Prim::Float ? 3u : 1u;
    case Ty::Kind::Tuple: {
      Mask m = 1;
      for (const TyPtr& a : t.args()) m = combine(m, self_widening(*a));
      return m;
    }
    case Ty::Kind::Con: {
      const std::string& n = t.name();
      const size_t k = t.args().size();
      if (n == "list" && k == 1) return 1u | closure(self_widening(*t.args()[0]));
      if (n == "option" && k == 1) return 1u | self_widening(*t.args()[0]);
      if (n == "result" && k == 2) return self_widening(*t.args()[0]) | self_widening(*t.args()[1]);
      if (n == "ref" && k == 1) return self_widening(*t.args()[0]);
      return 1u;
    }
    default: return 1u;
  }
}

// What can happen to a value that fits both types a and b (with widening allowed)?
// An empty mask means that no value fits both.
Mask widening_outcomes(const Ty& a, const Ty& b) {
  if (is_any(a) && is_any(b)) return 1u;
  if (is_any(a)) {  // only b can widen: widening of b is outcome 2
    Mask s = self_widening(b);
    return (s & 1u) | ((s & 2u) << 1);
  }
  if (is_any(b)) return self_widening(a);  // only a can widen: outcome 1
  if (a.kind() != b.kind()) return 0;
  switch (a.kind()) {
    case Ty::Kind::Prim: {
      Prim x = a.prim(), y = b.prim();
      if (x == y) return x == Prim::Float ? (1u | 1u << 3) : 1u;  // floats: an int widens both
      if (x == Prim::Int && y == Prim::Float) return 1u << 2;     // an int widens for b
      if (x == Prim::Float && y == Prim::Int) return 1u << 1;     // an int widens for a
      if (x == Prim::Number && y == Prim::Float) return 1u | 1u << 2;
      if (x == Prim::Float && y == Prim::Number) return 1u | 1u << 1;
      if ((x == Prim::Number && y == Prim::Int) || (x == Prim::Int && y == Prim::Number)) return 1u;
      return 0;
    }
    case Ty::Kind::Tuple: {
      if (a.args().size() != b.args().size()) return 0;
      Mask m = 1;
      for (size_t i = 0; i < a.args().size(); ++i)
        m = combine(m, widening_outcomes(*a.args()[i], *b.args()[i]));
      return m;
    }
    case Ty::Kind::Con: {
      if (a.name() != b.name()) return 0;
      const std::string& n = a.name();
      const size_t k = a.args().size();
      if (k != b.args().size()) return 0;
      if (n == "list" && k == 1)  // `[]` always fits
        return 1u | closure(widening_outcomes(*a.args()[0], *b.args()[0]));
      if (n == "option" && k == 1)  // `None` always fits
        return 1u | widening_outcomes(*a.args()[0], *b.args()[0]);
      if (n == "result" && k == 2)
        return widening_outcomes(*a.args()[0], *b.args()[0]) |
               widening_outcomes(*a.args()[1], *b.args()[1]);
      if (n == "ref" && k == 1) return widening_outcomes(*a.args()[0], *b.args()[0]);
      return 1u;
    }
    default: return 1u;  // two function types
  }
}

// Is there a call that fits both overloads only when both widen an int? Neither would be
// an exact match, so there would be no best choice. The test is on purpose too careful.
bool widening_ambiguous(const std::vector<TyPtr>& a, const std::vector<TyPtr>& b) {
  Mask total = 1;
  for (size_t i = 0; i < a.size(); ++i) {
    total = combine(total, widening_outcomes(*a[i], *b[i]));
    if (total == 0) return false;  // some parameter takes no common value
  }
  return (total >> 3 & 1u) != 0;
}

// Does the value have this type? With `widen`, an int is also a float.
bool matches(const Value& v, const Ty& t, bool widen) {
  switch (t.kind()) {
    case Ty::Kind::Dyn:
    case Ty::Kind::Var: return true;
    case Ty::Kind::Prim:
      switch (t.prim()) {
        case Prim::Unit: return v.is_unit();
        case Prim::Bool: return v.is_bool();
        case Prim::String: return v.is_string();
        case Prim::Int: return v.is_int();
        case Prim::Float: return widen ? v.is_number() : v.is_float();
        case Prim::Number: return v.is_number();
      }
      return false;
    case Ty::Kind::Fun: return v.is_function();
    case Ty::Kind::Tuple: {
      if (!v.is_tuple() || v.as_tuple().items.size() != t.args().size()) return false;
      for (size_t i = 0; i < t.args().size(); ++i)
        if (!matches(v.as_tuple().items[i], *t.args()[i], widen)) return false;
      return true;
    }
    case Ty::Kind::Con: {
      const std::string& name = t.name();
      if (name == "list" && t.args().size() == 1) {
        if (!v.is_list()) return false;
        for (const Cons* c = v.as_list().head.get(); c != nullptr; c = c->tail.head.get())
          if (!matches(c->head, *t.args()[0], widen)) return false;
        return true;
      }
      if (name == "option" && t.args().size() == 1) {
        if (!v.is_ctor()) return false;
        const Ctor& c = v.as_ctor();
        if (c.name == "None") return !c.has_arg;
        return c.name == "Some" && c.has_arg && matches(c.arg, *t.args()[0], widen);
      }
      if (name == "result" && t.args().size() == 2) {
        if (!v.is_ctor() || !v.as_ctor().has_arg) return false;
        const Ctor& c = v.as_ctor();
        if (c.name == "Ok") return matches(c.arg, *t.args()[0], widen);
        if (c.name == "Error") return matches(c.arg, *t.args()[1], widen);
        return false;
      }
      if (name == "ref" && t.args().size() == 1)
        return v.is_ref() && matches(v.as_ref().value, *t.args()[0], widen);
      if (name == "thunk") return v.is_lazy();
      return false;  // a type that the program declares: the host cannot take it yet
    }
  }
  return false;
}

struct Candidate {
  std::string signature;
  std::vector<TyPtr> params;  // from the signature
  BuiltinFn fn;
};

struct Dispatch {
  std::string display;
  std::vector<Candidate> candidates;
};

Value dispatch(const Dispatch& d, Interpreter& in, std::vector<Value>& args) {
  for (bool widen : {false, true}) {
    std::vector<const Candidate*> found;
    for (const Candidate& c : d.candidates) {
      bool ok = true;
      for (size_t i = 0; ok && i < c.params.size(); ++i) ok = matches(args[i], *c.params[i], widen);
      if (ok) found.push_back(&c);
    }
    if (found.size() == 1) return found[0]->fn(in, args);
    if (found.size() > 1) {  // registration refuses such sets, so this is only a guard
      std::string list;
      for (const Candidate* c : found) list += (list.empty() ? "" : ", ") + c->signature;
      in.fail(d.display +
              ": the call is ambiguous. These overloads all accept the arguments: " + list);
      return Value();
    }
  }
  std::string got, choices;
  for (size_t i = 0; i < args.size(); ++i) got += (i ? ", " : "") + describe_value(args[i]);
  for (const Candidate& c : d.candidates) choices += (choices.empty() ? "" : ", ") + c.signature;
  in.fail(d.display + ": no overload accepts these arguments (" + got +
          "). The overloads are: " + choices);
  return Value();
}

bool define_overloads(Interpreter& interp, std::string_view module, std::string_view name,
                      const Overloads& overloads, std::string* error) {
  std::string message;
  auto fail = [&](const std::string& text) {
    if (error != nullptr) *error = text;
    return false;
  };
  if (!host_detail::check_name(interp, module, name, message)) return fail(message);
  const std::string display = host_detail::display_name(module, name);

  const auto& entries = overloads.entries();
  if (entries.empty()) return fail(display + ": the Overloads object has no functions");

  std::vector<host_detail::Checked> checked(entries.size());
  for (size_t i = 0; i < entries.size(); ++i) {
    if (!host_detail::check_signature(display, entries[i].signature, entries[i].cpp_params,
                                      entries[i].cpp_result, checked[i], message))
      return fail(message);
  }
  for (size_t i = 1; i < entries.size(); ++i) {
    if (checked[i].params.size() != checked[0].params.size()) {
      return fail(display + ": all overloads need the same number of parameters, but '" +
                  entries[0].signature + "' has " + std::to_string(checked[0].params.size()) +
                  " and '" + entries[i].signature + "' has " +
                  std::to_string(checked[i].params.size()));
    }
  }
  for (size_t i = 0; i < entries.size(); ++i) {
    for (size_t j = i + 1; j < entries.size(); ++j) {
      if (indistinguishable(checked[i].params, checked[j].params)) {
        return fail(display + ": the overloads '" + entries[i].signature + "' and '" +
                    entries[j].signature +
                    "' cannot be told apart: no parameter has types that exclude each other");
      }
      if (widening_ambiguous(checked[i].params, checked[j].params)) {
        return fail(display + ": the overloads '" + entries[i].signature + "' and '" +
                    entries[j].signature +
                    "' are ambiguous: a call can fit both only by widening an int to a float, "
                    "so neither would be an exact match");
      }
    }
  }

  BuiltinFn fn;
  if (entries.size() == 1) {
    fn = host_detail::checked_result(entries[0].make(display), checked[0].result,
                                     entries[0].cpp_result, display);
  } else {
    auto d = std::make_shared<Dispatch>();
    d->display = display;
    for (size_t i = 0; i < entries.size(); ++i)
      d->candidates.push_back(
          {entries[i].signature, checked[i].params,
           host_detail::checked_result(entries[i].make(display), checked[i].result,
                                       entries[i].cpp_result, display)});
    fn = [d](Interpreter& in, std::vector<Value>& args) { return dispatch(*d, in, args); };
  }
  size_t arity = checked[0].params.size();
  if (module.empty()) {
    interp.define_function(std::string(name), arity, std::move(fn));
  } else {
    interp.define_module_function(std::string(module), std::string(name), arity, std::move(fn));
  }
  return true;
}

}  // namespace

bool define(Interpreter& interp, std::string_view name, const Overloads& overloads,
            std::string* error) {
  return define_overloads(interp, "", name, overloads, error);
}

bool define(Interpreter& interp, std::string_view module, std::string_view name,
            const Overloads& overloads, std::string* error) {
  return define_overloads(interp, module, name, overloads, error);
}

}  // namespace orchid