#include "orchid/sys.hpp"

#include <cstdlib>
#include <optional>

#include "orchid/host.hpp"

namespace orchid {
namespace {

// True when none of the names exists yet in the module (an empty module means a global
// function). A module is added all together or not at all.
bool names_free(const Interpreter& interp, const std::string& module,
                const std::vector<std::string>& names, std::string* error) {
  ResolveOptions options = interp.resolve_options();
  for (const std::string& name : names) {
    bool taken = false;
    if (module.empty()) {
      taken = options.globals.count(name) != 0;
    } else {
      auto m = options.modules.find(module);
      taken = m != options.modules.end() && m->second.count(name) != 0;
    }
    if (taken) {
      if (error != nullptr)
        *error = (module.empty() ? name : module + "." + name) + " is already defined";
      return false;
    }
  }
  return true;
}

std::optional<std::string> get_env(const std::string& name) {
  if (name.empty() || name.find('=') != std::string::npos || name.find('\0') != std::string::npos)
    return std::nullopt;
#ifdef _WIN32
  // getenv is deprecated on Windows. _dupenv_s gives a copy, which we free.
  char* buffer = nullptr;
  size_t size = 0;
  if (_dupenv_s(&buffer, &size, name.c_str()) != 0 || buffer == nullptr) return std::nullopt;
  std::string value(buffer);
  std::free(buffer);
  return value;
#else
  const char* value = std::getenv(name.c_str());
  if (value == nullptr) return std::nullopt;
  return std::string(value);
#endif
}

}  // namespace

bool add_env_module(Interpreter& interp, std::vector<std::string> args, std::string* error) {
  if (!names_free(interp, "Env", {"args", "get"}, error)) return false;
  bool ok = define(
      interp, "Env", "args", "unit -> string list", [args = std::move(args)]() { return args; },
      error);
  ok = ok && define(
                 interp, "Env", "get", "string -> string option",
                 [](const std::string& name) { return get_env(name); }, error);
  return ok;
}

}  // namespace orchid