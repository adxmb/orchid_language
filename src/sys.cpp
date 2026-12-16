#include "orchid/sys.hpp"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <system_error>
#include <variant>
#include <version>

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

bool add_process_module(Interpreter& interp, const ProcessStreams& streams, std::string* error) {
  if (!names_free(interp, "Process", {"exit", "read_line", "read_all", "eprint"}, error))
    return false;
  std::istream* in = streams.in != nullptr ? streams.in : &std::cin;
  std::ostream* err = streams.err != nullptr ? streams.err : &std::cerr;

  bool ok = define(
      interp, "Process", "exit", "int -> 'a",
      [](Interpreter& interpreter, int64_t code) {
        if (code < 0 || code > 255) {
          interpreter.fail("Process.exit: the exit code must be from 0 to 255, but got " +
                           std::to_string(code));
        } else {
          interpreter.request_exit(static_cast<int>(code));
        }
        return Value();  // the script stops, so nobody uses this value
      },
      error);
  ok = ok && define(
                 interp, "Process", "read_line", "unit -> string option",
                 [in]() -> std::optional<std::string> {
                   std::string line;
                   if (!std::getline(*in, line)) return std::nullopt;
                   if (!line.empty() && line.back() == '\r') line.pop_back();
                   return line;
                 },
                 error);
  ok = ok && define(
                 interp, "Process", "read_all", "unit -> string",
                 [in]() {
                   return std::string(std::istreambuf_iterator<char>(*in),
                                      std::istreambuf_iterator<char>());
                 },
                 error);
  ok = ok && define(
                 interp, "Process", "eprint", "string -> unit",
                 [err](const std::string& text) {
                   *err << text << '\n';
                   err->flush();
                 },
                 error);
  return ok;
}

// ---------- File ----------

namespace {

namespace fs = std::filesystem;

using Text = Result<std::string, std::string>;
using Done = Result<std::monostate, std::string>;

// Paths are UTF-8 in scripts. On Windows, a plain `std::string` path would be read in the
// current code page, so we say that the bytes are UTF-8. On other systems it changes nothing.
fs::path to_path(const std::string& s) {
#if defined(__cpp_lib_char8_t)
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
#else
  return fs::path(s);
#endif
}

// "cannot read 'a.txt': no such file"
std::string failure(const char* action, const std::string& path, const std::string& reason) {
  return std::string("cannot ") + action + " '" + path + "': " + reason;
}

// A reason that is the same on every platform, for the cases that a script can act on.
// `parent_matters` is true when the file does not exist yet and the folder around it is the
// likely problem (writing).
std::string reason_for(const fs::path& p, bool parent_matters) {
  std::error_code ec;
  if (fs::is_directory(p, ec)) return "it is a folder";
  if (!fs::exists(p, ec)) {
    if (!parent_matters) return "no such file";
    fs::path parent = p.parent_path();
    if (!parent.empty() && !fs::exists(parent, ec)) return "the folder does not exist";
    return "the file cannot be created (check the permissions)";
  }
  return "the file cannot be opened (check the permissions)";
}

// An empty path, or a path with a null character, cannot be a file name.
std::optional<std::string> bad_path(const std::string& path) {
  if (path.empty()) return "the path is empty";
  if (path.find('\0') != std::string::npos) return "the path has a null character";
  return std::nullopt;
}

Text read_file(const std::string& path) {
  if (auto why = bad_path(path)) return Text::Error(failure("read", path, *why));
  fs::path p = to_path(path);
  std::error_code ec;
  if (fs::is_directory(p, ec)) return Text::Error(failure("read", path, "it is a folder"));
  std::ifstream file(p, std::ios::binary);
  if (!file) return Text::Error(failure("read", path, reason_for(p, false)));
  std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if (file.bad()) return Text::Error(failure("read", path, "the file cannot be read"));
  return Text::Ok(std::move(text));
}

Done write_file(const std::string& path, const std::string& text, bool append) {
  const char* action = append ? "append to" : "write";
  if (auto why = bad_path(path)) return Done::Error(failure(action, path, *why));
  fs::path p = to_path(path);
  std::ios::openmode mode = std::ios::binary | std::ios::out;
  mode |= append ? std::ios::app : std::ios::trunc;
  std::ofstream file(p, mode);
  if (!file) return Done::Error(failure(action, path, reason_for(p, true)));
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  file.flush();
  if (!file) return Done::Error(failure(action, path, "the data could not be written"));
  return Done::Ok({});
}

bool file_exists(const std::string& path) {
  if (bad_path(path)) return false;
  std::error_code ec;
  bool found = fs::exists(to_path(path), ec);
  return !ec && found;
}

Done remove_file(const std::string& path) {
  if (auto why = bad_path(path)) return Done::Error(failure("remove", path, *why));
  fs::path p = to_path(path);
  std::error_code ec;
  if (fs::is_directory(p, ec)) return Done::Error(failure("remove", path, "it is a folder"));
  bool removed = fs::remove(p, ec);
  if (ec) return Done::Error(failure("remove", path, ec.message()));
  if (!removed) return Done::Error(failure("remove", path, "no such file"));
  return Done::Ok({});
}

}  // namespace

bool add_file_module(Interpreter& interp, std::string* error) {
  if (!names_free(interp, "File", {"read", "write", "append", "exists", "remove"}, error))
    return false;
  bool ok = define(
      interp, "File", "read", "string -> (string, string) result",
      [](const std::string& path) { return read_file(path); }, error);
  ok = ok && define(
                 interp, "File", "write", "string -> string -> (unit, string) result",
                 [](const std::string& path, const std::string& text) {
                   return write_file(path, text, false);
                 },
                 error);
  ok = ok && define(
                 interp, "File", "append", "string -> string -> (unit, string) result",
                 [](const std::string& path, const std::string& text) {
                   return write_file(path, text, true);
                 },
                 error);
  ok = ok && define(
                 interp, "File", "exists", "string -> bool",
                 [](const std::string& path) { return file_exists(path); }, error);
  ok = ok && define(
                 interp, "File", "remove", "string -> (unit, string) result",
                 [](const std::string& path) { return remove_file(path); }, error);
  return ok;
}

}  // namespace orchid