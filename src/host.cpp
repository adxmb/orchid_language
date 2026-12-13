#include "orchid/host.hpp"

#include <cctype>
#include <memory>

#include "orchid/parser.hpp"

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

bool check_and_register(Interpreter& interp, std::string_view module, std::string_view name,
                        std::string_view signature, const std::vector<TyPtr>& cpp_params,
                        const TyPtr& cpp_result, BuiltinFn fn, std::string& error) {
  if (!check_name(interp, module, name, error)) return false;
  Checked checked;
  if (!check_signature(display_name(module, name), signature, cpp_params, cpp_result, checked,
                       error))
    return false;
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
    if (found.size() > 1) {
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
    }
  }

  BuiltinFn fn;
  if (entries.size() == 1) {
    fn = entries[0].make(display);
  } else {
    auto d = std::make_shared<Dispatch>();
    d->display = display;
    for (size_t i = 0; i < entries.size(); ++i)
      d->candidates.push_back({entries[i].signature, checked[i].params, entries[i].make(display)});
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