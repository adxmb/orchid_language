# Orchid

**A gradually typed, ML-style programming language with strong C++ integration.**

Orchid works as a standalone language, and it also embeds in C++ programs. Both uses share one implementation. It has pattern matching, first-class functions and optional type annotations. A typed C++ host API is implemented (see [Embedding in C++](#embedding-in-c)). Type inference is planned.

> Status: early development. This README separates what exists today from what is planned. See [Status](#status).

```ocaml
type shape =
  | Circle of float
  | Rect of float * float;;

let area s =
  match s with
  | Circle r -> 3.14 * r * r
  | Rect (w, h) -> w * h;;

let total (shapes : shape list) : float =
  shapes |> List.map area |> List.sum;;

print "Total area: ${total [Circle 1.0, Rect (2.0, 3.0)]}";;
```

## Status

| Area                                                                                         | State                            |
| -------------------------------------------------------------------------------------------- | -------------------------------- |
| Lexer, parser, syntax tree                                                                   | Implemented                      |
| Name resolver (names, constructors, type names and arities)                                  | Implemented                      |
| Tree-walking interpreter                                                                     | Implemented                      |
| `orchid` program runner                                                                      | Implemented                      |
| C++ host functions without types (`define_function`, `call`)                                 | Implemented                      |
| Standard library                                                                             | Small: `print`, `List`, `String` |
| Types for the host: `Ty`, signatures, unifier (internal)                                     | Implemented                      |
| Typed host API (`define`, `Overloads`, `Convert<T>`)                                         | Implemented                      |
| Type checker: annotations first, then inference                                              | Planned                          |
| Blame for typed/untyped boundaries                                                           | Planned                          |
| System library `orchid_sys`: `Env`, `Process`, `File`, exit codes                            | Implemented                      |
| Standalone programs: modules, `Option` and `Result` functions, larger library, `Process.run` | Planned                          |
| Bytecode VM, hot reload                                                                      | Planned                          |

Type annotations are parsed and their names are checked, but the interpreter does not check types yet.

The internal type tools (`Ty`, `Unifier`, `compatible`) are not used to check scripts yet. `Unifier::generalise` is also not final: it quantifies every free variable, and the type checker will add the environment rule and the value restriction.

## Goals

These describe the direction. The Status table shows what exists today.

1. **A standalone language.** Orchid must work without C++. Developers can build applications, tools and automation with it.
2. **Strong C++ integration.** A small API for registering C++ functions, converting values and calling Orchid code. Embedding is a major feature, not a requirement. The standalone and embedded uses share the same language implementation.
3. **ML-style syntax and functional features.** Pattern matching, first-class functions, immutable data by default, and explicit mutable state.
4. **Types that grow with the code.** Type inference, optional annotations and gradual typing. Programs work without annotations. Add types wherever they are useful.
5. **A typed host API.** A host function has an Orchid type, written as text. Orchid checks it against the C++ types when the function is registered, and checks the values of each call at run time. Once the type checker exists (planned), a wrong call in a script will fail when the script is loaded.
6. **Errors that identify the correct code.** When untyped code passes an incorrect value to typed code, the error points to the script line that caused it.
7. **A practical standard library**, built up over time.
8. **Safe by default when embedded.** A script can only perform the I/O that the host makes available to it. The `orchid` program adds file and process access for standalone programs.
9. **Hot reloading.** State is explicit (`ref` and `let mut`), allowing the runtime to preserve state and replace code while the host programme is running.
10. **Fast start-up and a small runtime.** A bytecode VM, rather than a native compiler.

## Non-goals

- **Matching OCaml, F# or Haskell feature for feature.**
- **Maximum performance.** Orchid aims to be fast enough for scripts, tools and applications, like Lua. An LLVM back end is not planned.
- **A large standard library from the start.** The library grows in small steps.
- **Lazy evaluation by default.** Evaluation is strict. Use `lazy` and `force` where laziness is required.
- **Purity.** Side effects are allowed, as in OCaml.

## Build and test

Requires CMake 3.21 or later and a C++20 compiler (GCC 11+, Clang 14+, MSVC 2019 16.10+, or Apple Clang 14+).

```sh
cmake -S . -B build            # Debug build, with AddressSanitizer and UBSan
cmake --build build
ctest --test-dir build --output-on-failure
```

For a faster build without sanitizers:

```sh
cmake -S . -B build-rel -DCMAKE_BUILD_TYPE=Release
cmake --build build-rel
```

If your compiler does not have a sanitizer runtime, add `-DORCHID_SANITIZE=OFF`.

## Use Orchid in your own CMake project

```cmake
add_subdirectory(orchid)   # or FetchContent
target_link_libraries(my_app PRIVATE orchid::orchid)
# Only if the scripts may use files, arguments, or exit codes (see "System modules"):
target_link_libraries(my_app PRIVATE orchid::sys)
```

When Orchid is not the top-level project, its tests, tools and sanitizers are disabled, and its compiler warnings do not apply to your code.

## Tools

`lexdump` prints a file's tokens, followed by any errors:

```sh
./build/lexdump examples/geometry.orch
echo 'let x = "a ${b} c";;' | ./build/lexdump
```

`parsedump` prints the syntax tree of each top-level item as an S-expression, followed by any errors:

```sh
./build/parsedump examples/geometry.orch
echo 'let x = 1 + 2 * 3;;' | ./build/parsedump     # (def x () (+ 1 (* 2 3)))
```

`orchidcheck` parses a file, checks all names and prints every error. It produces no output when the file is correct:

```sh
./build/orchidcheck examples/geometry.orch
echo 'let total = 1;; let y = totl;;' | ./build/orchidcheck
```

`orchid` runs a program. It prints errors to the standard error stream, with a stack trace for run-time errors. The arguments after the file name go to the program (see [System modules](#system-modules)). The exit code is 0 for success, the code of `Process.exit` when the program stops that way, 1 for a syntax, name, or run-time error, and 2 for a wrong command line or a file that cannot be read:

```sh
./build/orchid examples/people.orch
./build/orchid examples/notes.orch /tmp          # `/tmp` is Env.args ()
echo 'print (List.sum [1, 2, 3]);;' | ./build/orchid
echo 'print (Env.args ());;' | ./build/orchid - one two
```

## Layout

| Path                                 | Contents                                                                     |
| ------------------------------------ | ---------------------------------------------------------------------------- |
| `include/orchid/token.hpp`           | Token kinds, `Span` (source position), `Token`                               |
| `include/orchid/lexer.hpp`           | `lex(source)` returns tokens and diagnostics                                 |
| `include/orchid/ast.hpp`             | Syntax tree: types, patterns, expressions, items                             |
| `include/orchid/parser.hpp`          | `parse(source)` returns a programme and diagnostics                          |
| `include/orchid/resolver.hpp`        | `resolve(program)` checks names, constructors and types                      |
| `tools/orchidcheck.cpp`              | Syntax and name checker                                                      |
| `tests/`                             | Lexer, parser and resolver tests (small built-in test harness)               |
| `include/orchid/value.hpp`           | `Value`: the run-time values, and how to print and compare them              |
| `include/orchid/interpreter.hpp`     | `Interpreter`: run a program, define host functions, call script functions   |
| `include/orchid/types.hpp`           | Semantic types (`Ty`), unifier, `compatible()`, signature parser             |
| `include/orchid/signatures.hpp`      | Type signatures of the built-in functions                                    |
| `include/orchid/host.hpp`            | Typed host API: `define`, `Overloads`, `Convert<T>`                          |
| `tools/orchid.cpp`                   | Program runner                                                               |
| `include/orchid/sys.hpp`             | System library: `add_env_module`, `add_process_module`, `add_file_module`    |
| `src/sys.cpp`                        | The `Env`, `Process`, and `File` modules (the `orchid_sys` library)          |
| `tests/cli/`, `tests/cli_test.cmake` | Scripts and the test runner for the `orchid` program (arguments, exit codes) |
| `examples/notes.orch`                | Example program that uses `Env`, `File`, and `Process`                       |
| `examples/people.orch`               | Example program that the interpreter runs                                    |
| `include/orchid/diagnostics.hpp`     | `Diagnostic`, `Severity` and the error printer                               |
| `src/`                               | Implementation                                                               |
| `tools/lexdump.cpp`                  | Token-dump tool                                                              |
| `tools/parsedump.cpp`                | Syntax-tree dump tool                                                        |
| `tests/`                             | Lexer, parser, resolver, and interpreter tests (small built-in test harness) |
| `examples/geometry.orch`             | Example programme that uses all syntax                                       |

Source files use the `.orch` extension.

## Lexer rules

- **Names:** lowercase letters or `_` at the start = `IDENT`; uppercase letter at the start = `CONSTRUCTOR`; `'a` = `TYVAR`; `_` alone = wildcard. Names can contain `'` (`x'`).
- **Numbers:** `42`, `1_000`, `0xFF`, `0b1010`, `3.14`, `1e10`. A float needs a digit after `.`, so `1.x` is tokenised as `1` `.` `x`. `-` is always a separate token.
- **Strings:** one line only. Escapes: `\n \t \r \0 \\ \" \$ \u{XXXX}`.
- **Interpolation:** `"a ${x} b"` produces `INTERP_START("a ")`, tokens for `x`, and `INTERP_END(" b")`. Additional parts use `INTERP_MID`. Braces inside `${ }` are counted, and strings can be nested.
- **Comments:** `// line` and `/* block */`. Block comments can be nested.
- **Errors:** the lexer does not stop. It records a diagnostic, emits an `ERROR` token and continues.

## Parser rules

- **Precedence** (lowest first): `;`, `:=`, `|>`, `>>`, `||`, `&&`, comparisons, `::`, `@` `^`, `+` `-`, `*` `/` `mod`, unary `-` `not`, application and `lazy`, `!`, `.`
- **`x |> f` is `f x`** and **`f >> g` is `fn $x -> g (f $x)`**. The parser removes these operators, so later stages never see them.
- **`T?` is `T option`.**
- **A `let` is recursive** when it has parameters or its value is an `fn`.
- **`let`, `fn` and `match` arms extend as far to the right as possible.** Use parentheses to limit them. An inner `match` takes all the cases that follow it.
- **`f -1` is a subtraction.** Write `f (-1)` for a negative argument.
- **`lazy f x` is `lazy (f x)`.**
- **A trailing `;`** is allowed before `)` and `;;`.
- **A top-level item ends with `;;`.** The final item may end at the end of the file.
- **Limits** protect programmes that run untrusted scripts. Nesting deeper than 200 steps (a bracket or a `let` uses approximately two steps) produces an error. A tree taller than 250 levels also produces an error. This includes a long chain such as `a + b + ...` or `a.b.c...` (approximately 250 terms), and chains inside brackets count towards the total. These limits prevent stack overflows. Every `Expr`, `Pattern` and `Type` has a `height` field, so code that traverses the tree can check its height first. Sequences (`a; b; c`) and lists have no limit.
- **Errors:** after an error, the parser skips to the next `;;` and continues. Items containing errors are excluded from the result.

## Resolver rules

The resolver does not modify the tree. It performs checks and reports errors with the line on which each mistake occurs. An unknown name receives a "did you mean ...?" suggestion when a similar name exists.

- **Names.** Every variable, constructor, type and module must exist. The host provides the global names and modules (`ResolveOptions`).
- **Top-level functions are visible throughout the file.** A `let` with parameters, or with an `fn` value, can be used before its definition, allowing functions to call each other. The interpreter must create all top-level functions before running the first item.
- **Top-level values are visible after their definition.** A value cannot refer to itself. A later `let` can reuse the name of an earlier value, but a function name cannot be defined twice, and a value cannot reuse a function's name.
- **Local `let`:** a function can call itself, but a value is only visible in the `in` part. There is no local mutual recursion. Use top-level functions instead.
- **Types are visible throughout the file.** `type` items can refer to each other, and a function can use a type defined further down.
- **Constructors** must receive the correct number of arguments, both in expressions and in patterns. `Some 1 2` is an error. Write `Some (1, 2)` instead.
- **No duplicate names.** A name cannot be bound twice in a single pattern, parameter list or record.
- **`:=`:** the left-hand side must be a variable or a field, not a function.
- **Types:** names and the number of type arguments are checked (`int list`, `(int, string) result`). In a `type` declaration, every type variable must be a parameter.
- **Modules:** `List.map` does not require an `import`. `import` checks that the module exists. Repeated `import` statements produce a warning.

## Interpreter rules

`Interpreter::run(source)` parses, resolves, and then runs the program. If there is a syntax or name error, nothing runs. Globals stay between calls to `run`, so a host can load a file and then call its functions.

- **Strict evaluation.** `lazy e` makes a value that runs `e` once, when it is first forced. A lazy value that needs itself is an error.
- **Numbers.** `int` is 64 bits. An overflow is a run-time error and does not wrap. `int / int` is integer division (it rounds toward zero). A mix of `int` and `float` gives a `float`. `==` compares `1` and `1.0` as equal.
- **Equality** is structural, for all values except functions and lazy values. Comparing those is an error.
- **Tail calls.** A call in tail position (the end of a function, `if`, `match`, `let`, or `;`) does not use stack. A loop of a million steps is fine. The right side of `&&` and `||` is not a tail position.
- **Top-level functions** are created first, so they can call each other in any order. Other top-level items run in order.
- **Partial application.** `add 1` gives a function that waits for the next argument. Too many arguments call the result of the function.
- **`print`** writes its argument and a new line. A string prints as plain text. Other values print as source code, for example `Some 1` or `["a", "b"]`.
- **Types are not checked yet.** Annotations are parsed and checked by the resolver, but the interpreter ignores them. A type checker is a later stage.
- **Errors** carry the line and column of the code that failed, and a stack trace. A tail call replaces its frame in the trace.
- **Stack limit.** The interpreter counts the stack it uses. When a script nests too deeply, it gives an error, not a crash (`Limits::max_stack_bytes`, 512 KB by default). The host stack must be clearly larger than this budget. The `orchid` tool starts the interpreter with a bigger budget.
- **Host calls.** `call` and `force` start clean each time. After an error, the result is unit and `failed()` is true. `take_error()` returns the message, position, and stack trace, and clears the error.
- **Requested exit.** `Interpreter::request_exit(code)` stops the run cleanly. It unwinds like an error, so every C++ destructor runs, and it never ends the host program. `RunResult::exit_code` has the code, `error` stays empty, and `ok()` is true. A normal end and an error have no exit code. The first stop counts: after an error, or an earlier exit request, `request_exit` does nothing. After an exit, the interpreter keeps its globals and can run again. A host that uses `call` directly reads `exit_code()` when `failed()` is true. `take_error()` clears an exit request too.
- **Memory** is not limited. `List.range` makes at most 10,000,000 items.
- **Reference cycles leak.** Values are counted by reference, so a cycle made with `ref` (a ref that holds a function that holds the ref) is never freed. Break the cycle by hand, or keep such values for the life of the program. A later stage may add a cycle collector.
- **Values must not live longer than their interpreter.** A `Value` that the host keeps after the `Interpreter` is destroyed may point to freed program text.
- **Standard library.** Built-in names are `print`, `ref`, `force`, `ignore`, `fst`, `snd`, `failwith`, and the modules `List` (`map filter iter fold sum range length rev head tail append`) and `String` (`length upper lower split join contains trim`). The resolver's list of names and the interpreter's list must be equal. A test checks this.

## Embedding in C++

Include `orchid/host.hpp`. It adds C++ functions to an `Interpreter`. You write the Orchid type of the function as text. Orchid checks it against the C++ types when you register the function.

```cpp
#include "orchid/host.hpp"

orchid::Interpreter interp;
std::string error;

// A global function: scale : float -> float -> float
orchid::define(interp, "scale", "float -> float -> float",
               [](double k, double x) { return k * x; }, &error);

// A function in a module: Geo.area. The module is made when it does not exist.
orchid::define(interp, "Geo", "area", "int * int -> int",
               [](const std::pair<int, int>& wh) { return wh.first * wh.second; }, &error);

// A function that needs the interpreter takes `Interpreter&` first. It is not in the signature.
orchid::define(interp, "say", "string -> unit",
               [](orchid::Interpreter& in, const std::string& s) { in.write(s + "\n"); }, &error);
```

You can also add a function to a module that already exists, such as `List`, if the name is free.

`define` returns `false` and sets `error` when something is wrong. Nothing is registered then. Registrations belong to one `Interpreter`. There is no global state.

**Types.** These C++ types convert to and from Orchid values:

| C++ type                                       | Orchid type                    |
| ---------------------------------------------- | ------------------------------ |
| `bool`                                         | `bool`                         |
| `int8_t` to `int64_t`, `uint8_t` to `uint64_t` | `int` (range-checked)          |
| `double`, `float`                              | `float` (an `int` is accepted) |
| `std::string`                                  | `string`                       |
| `std::vector<T>`                               | `T list`                       |
| `std::optional<T>`                             | `T option`                     |
| `std::pair<A, B>`, `std::tuple<...>`           | `A * B * ...`                  |
| `orchid::Value`                                | any type (`dyn` or `'a`)       |

Not supported yet: `std::string_view`, records and structs (a later stage), and function arguments.

**Rules for signatures.**

- The signature may be looser than the C++ types. `number -> float` with a C++ `double` is allowed. The conversion decides.
- It may not be stricter or different. `string -> int` with a C++ `int` parameter is an error.
- A type variable (`'a`) needs a C++ `Value` at that place. `'a -> int` with a C++ `int` parameter is an error, because the function would fail for other types.
- A type variable may occur only once in a signature. `'a -> 'a -> int` is an error, because nothing checks that both arguments have the same type. Use different variables (`'a -> 'b -> int`) or `dyn`.
- A C++ result that is an integer, for a declared `float`, becomes a float. A C++ `Value` result is checked against the declared type (unless that is `dyn` or a variable). A wrong result is a script error.
- A function with no parameters has the signature `unit -> R`. A script calls it as `f ()`.
- A function name starts with a lower-case letter or `_`. A module name starts with a capital. A name that is already defined is refused.

**Errors at run time.** A wrong value is a script error. It names the function, the parameter and the value. It carries the script line and the stack trace:

```
scale: argument 1: expected float, but got string "a"
f: argument 1: expected int, but got int 300, which does not fit in uint8 (0 to 255)
```

If the C++ function throws, the script gets an error with the function name and the message.

**Overloads.** One name can have several C++ functions with different signatures:

```cpp
orchid::Overloads show;
show.add("int -> string", [](int x) { return std::to_string(x); });
show.add("string -> string", [](const std::string& s) { return "\"" + s + "\""; });
orchid::define(interp, "show", show, &error);   // or define(interp, "Mod", "show", show, &error)
```

- All overloads have the same number of parameters.
- Two overloads must be distinguishable. `int` and `string` are. `number` and `int` are not (3 is both). Two `list` types, or two `option` types, are not (`[]` and `None` fit both). Registration fails, and the error names both signatures.
- Widening may not decide between two overloads. `int -> float -> string` and `float -> int -> string` are refused, because the call `f 1 2` fits both only by widening an `int` to a `float`. `int -> string` and `float -> string` are accepted, because `f 1` is an exact match for the first. The check is careful, so it can refuse a set that would work in practice.
- The interpreter picks the overload at each call from the argument values. An exact match wins. If there is none, it tries again with an `int` widened to a `float`. Registration makes sure that at most one overload fits. If none fits, the call is an error that lists the choices.
- The overloads are fixed by the `define` call. You cannot add to them later.

## System modules

Scripts reach the operating system through three modules: `Env`, `Process`, and `File`. They are in a separate library, `orchid_sys` (`orchid::sys` in CMake), and the core library never uses them. The `orchid` program adds all three. A host that embeds Orchid adds only the modules it wants, one by one. A script cannot use a module that the host did not add. The resolver reports an unknown module before the script runs.

```cpp
#include "orchid/sys.hpp"

orchid::Interpreter interp;
std::string error;
orchid::add_env_module(interp, {"one", "two"}, &error);   // Env: with these arguments
orchid::add_process_module(interp, {}, &error);           // Process: standard streams
// File is not added, so this script cannot read or write any file.
```

Every `add_*` function belongs to one `Interpreter`. It returns `false` and sets `error` when a name is already taken. Then it adds nothing, so a module is added in full or not at all. The functions use the typed host API, so a wrong argument gives the usual error message, for example `File.read: argument 1: expected string, but got int 1`.

**Failures are values.** A failure that can happen in a correct program, such as a missing file, is not a script error. The function returns `Error message`, and the script chooses what to do. A mistake in the program, such as a wrong argument type, is still a script error with a stack trace.

```
match File.read "notes.txt" with
| Ok text -> print text
| Error why -> print "problem: ${why}";;
```

### Env

| Function   | Type                      | Meaning                                                                   |
| ---------- | ------------------------- | ------------------------------------------------------------------------- |
| `Env.args` | `unit -> string list`     | The program arguments. For `orchid file.orch a b`, it gives `["a", "b"]`. |
| `Env.get`  | `string -> string option` | The value of an environment variable, or `None`.                          |

A name that cannot be a variable name (empty, or with `=`) gives `None`. The host gives the arguments to `add_env_module`.

### Process

| Function            | Type                    | Meaning                                                        |
| ------------------- | ----------------------- | -------------------------------------------------------------- |
| `Process.exit`      | `int -> 'a`             | Stops the script now, with an exit code from 0 to 255.         |
| `Process.read_line` | `unit -> string option` | The next line of standard input, or `None` at the end.         |
| `Process.read_all`  | `unit -> string`        | All the rest of standard input.                                |
| `Process.eprint`    | `string -> unit`        | A line on standard error. (`print` writes to standard output.) |

`Process.exit` asks the interpreter to stop (`Interpreter::request_exit`). The script stops cleanly: C++ destructors run, and an embedding host program is not ended. `RunResult::exit_code` has the code, and the `orchid` program uses it as its own exit code. A code outside 0 to 255 is a script error, because that range is the same on every platform. `read_line` removes the end of line (`\n` or `\r\n`). Its last line can lack the end of line. A host can give other streams with `ProcessStreams{&in, &err}`. The streams must live as long as the interpreter.

### File

| Function      | Type                                        | Meaning                                                     |
| ------------- | ------------------------------------------- | ----------------------------------------------------------- |
| `File.read`   | `string -> (string, string) result`         | The contents of a file.                                     |
| `File.write`  | `string -> string -> (unit, string) result` | Path, then text. Makes or replaces the file.                |
| `File.append` | `string -> string -> (unit, string) result` | Path, then text. Adds at the end. Makes the file if needed. |
| `File.exists` | `string -> bool`                            | A file or folder is there.                                  |
| `File.remove` | `string -> (unit, string) result`           | Deletes a file. It refuses a folder.                        |

The error message names the path and the reason, for example `cannot read 'a.txt': no such file`. The reasons for the common cases are the same on every platform: no such file, it is a folder, the folder does not exist, the path is empty. Files are read and written as bytes, with no change to line endings. Paths are UTF-8. A relative path starts in the current folder of the program.

### Not implemented yet

`Process.run` (starting another program) is not implemented. It needs its own design, because it must be portable and it is a security decision for the host. `Option` and `Result` functions (`Option.map`, `Result.map`, and so on), more `String` and `List` functions, and `Math` come after this step.

See `examples/notes.orch` for a program that uses all three modules.
