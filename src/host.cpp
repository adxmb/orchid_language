#include "orchid/host.hpp"

#include <cctype>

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

}  // namespace orchid