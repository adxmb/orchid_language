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

#include <iosfwd>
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

// The streams that the module `Process` uses. A null pointer means the standard stream
// (standard input, or standard error). A host can give other streams, for example to test a
// script. The streams must live as long as the Interpreter. The standard output is not here:
// `print` writes there already, and a host chooses where with `Interpreter::set_output`.
struct ProcessStreams {
  std::istream* in = nullptr;   // for read_line and read_all
  std::ostream* err = nullptr;  // for eprint
};

// Adds the module `Process`:
//
//   Process.exit      : int -> 'a             stop the script now, with this exit code
//   Process.read_line : unit -> string option the next line of the input, or None at the end
//   Process.read_all  : unit -> string        all the rest of the input
//   Process.eprint    : string -> unit        a line to the error stream
//
// `Process.exit` calls `Interpreter::request_exit`. The script stops cleanly: C++ cleanup
// runs, and the host program goes on. The exit code must be from 0 to 255 (a code outside
// this range is a script error), because that is the range that every platform keeps.
// `RunResult::exit_code` has the code.
//
// `read_line` takes the line without its end of line (`\n` or `\r\n`). The last line can
// lack the end of line. It gives None when no more input is left. `read_all` gives the rest
// of the input as it is. `eprint` writes the text and a new line, and flushes the stream.
bool add_process_module(Interpreter& interp, const ProcessStreams& streams = {},
                        std::string* error = nullptr);
}  // namespace orchid