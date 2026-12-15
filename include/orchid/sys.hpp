// The system library (orchid_sys): modules that let a script reach the operating system.
//
// This library is separate from the core library on purpose. The core library never reads
// files, never reads the environment, and never writes to standard error. A host that wants
// a script to do these things links `orchid::sys` and adds only the modules it wants. A host
// that adds none of them has a script that cannot reach the outside world, except through
// the functions that the host defines itself.
//
//   #include "orchid/sys.hpp"
//
//   orchid::Interpreter interp;
//   std::string error;
//   orchid::add_env_module(interp, {"one", "two"}, &error);   // Env.args, Env.get
//
// Every `add_*` function belongs to one Interpreter. There is no global state. Each one
// returns false and sets `error` (if it is not null) when a name is already taken. Nothing
// is added then. All the functions use the host API in `host.hpp`, so a script gets the same
// error messages as for any other host function.
#pragma once

#include <string>
#include <vector>

#include "orchid/interpreter.hpp"

namespace orchid {

// Adds the module `Env`:
//
//   Env.args : unit -> string list      the arguments of the script, in order
//   Env.get  : string -> string option  the value of an environment variable, or None
//
// `args` are the values that `Env.args ()` returns. The `orchid` program passes the
// arguments that follow the script name. A variable that is not set, and a name that cannot
// be a variable name (an empty name, or a name with `=`), give None.
bool add_env_module(Interpreter& interp, std::vector<std::string> args,
                    std::string* error = nullptr);

}  // namespace orchid