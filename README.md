# Orchid

**A gradually typed, ML-style scripting language for C++ applications.**

Script your C++ program with pattern matching and optional types. Calls to the
host API are checked even in untyped scripts, and code reloads while the program runs.

> Status: early development. The lexer and the parser are complete. Next: name resolution and an interpreter.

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

## Goals

1. **Embed in C++ easily.** A small API to register C++ functions, convert values,
   and call Orchid code. Adding Orchid to a CMake project takes a few lines.
2. **Types that grow with the code.** Scripts work with no type annotations.
   Add types where they help, one function or module at a time.
3. **A typed host API.** Types of registered C++ functions come from their C++
   signatures. Wrong calls to the host fail when the script loads, not at run time.
4. **Errors that blame the correct code.** When untyped code gives a wrong value
   to typed code, the error points to the script line that caused it.
5. **Hot reload.** State is explicit (`ref` and `let mut`), so the runtime can
   keep the state and replace the code while the host program runs.
6. **Safe by default.** Scripts can only do the I/O that the host gives them.
7. **Fast start-up and a small runtime.** A bytecode VM, not a native compiler.

## Non-goals

- **Replacing OCaml, F# or Haskell** as general-purpose languages.
- **Maximum performance.** Orchid aims to be fast enough for scripting, like Lua.
  An LLVM back end is not planned.
- **A large standard library.** The host program gives most of the functions.
- **Lazy evaluation by default.** Evaluation is strict. Use `lazy` and `force`
  where laziness is needed.
- **Purity.** Side effects are allowed, as in OCaml.

## Build and test

Needs CMake 3.21 or later and a C++20 compiler (GCC 11+, Clang 14+, MSVC 2019 16.10+, or Apple Clang 14+).

```sh
cmake -S . -B build            # Debug build, with AddressSanitizer and UBSan
cmake --build build
ctest --test-dir build --output-on-failure
```

For a fast build without sanitizers:

```sh
cmake -S . -B build-rel -DCMAKE_BUILD_TYPE=Release
cmake --build build-rel
```

If your compiler has no sanitizer runtime, add `-DORCHID_SANITIZE=OFF`.

## Use Orchid in your own CMake project

```cmake
add_subdirectory(orchid)   # or FetchContent
target_link_libraries(my_app PRIVATE orchid::orchid)
```

When Orchid is not the top-level project, its tests, tools and sanitizers are off,
and its compiler warnings do not apply to your code.

## Tools

`lexdump` prints the tokens of a file, then any errors:

```sh
./build/lexdump examples/geometry.orch
echo 'let x = "a ${b} c";;' | ./build/lexdump
```

`parsedump` prints the syntax tree of each top-level item as an S-expression, then any errors:

```sh
./build/parsedump examples/geometry.orch
echo 'let x = 1 + 2 * 3;;' | ./build/parsedump     # (def x () (+ 1 (* 2 3)))
```

## Layout

| Path                             | Contents                                             |
| -------------------------------- | ---------------------------------------------------- |
| `include/orchid/token.hpp`       | Token kinds, `Span` (source position), `Token`       |
| `include/orchid/lexer.hpp`       | `lex(source)` returns tokens and diagnostics         |
| `include/orchid/ast.hpp`         | Syntax tree: types, patterns, expressions, items     |
| `include/orchid/parser.hpp`      | `parse(source)` returns a program and diagnostics    |
| `include/orchid/diagnostics.hpp` | `Diagnostic`, `Severity`, and the error printer      |
| `src/`                           | Implementation                                       |
| `tools/lexdump.cpp`              | Token-dump tool                                      |
| `tools/parsedump.cpp`            | Syntax-tree dump tool                                |
| `tests/`                         | Lexer and parser tests (small built-in test harness) |
| `examples/geometry.orch`         | Example program that uses all syntax                 |

Source files use the `.orch` extension.

## Lexer rules

- **Names:** lowercase or `_` start = `IDENT`; uppercase start = `CONSTRUCTOR`; `'a` = `TYVAR`; `_` alone = wildcard. Names can contain `'` (`x'`).
- **Numbers:** `42`, `1_000`, `0xFF`, `0b1010`, `3.14`, `1e10`. A float needs a digit after `.`, so `1.x` is `1` `.` `x`. `-` is always a separate token.
- **Strings:** one line only. Escapes: `\n \t \r \0 \\ \" \$ \u{XXXX}`.
- **Interpolation:** `"a ${x} b"` gives `INTERP_START("a ")`, tokens of `x`, `INTERP_END(" b")`. More parts use `INTERP_MID`. Braces inside `${ }` are counted, and strings can nest.
- **Comments:** `// line` and `/* block */`. Block comments nest.
- **Errors:** the lexer does not stop. It records a diagnostic, emits an `ERROR` token, and continues.

## Parser rules

- **Precedence** (lowest first): `;`, `:=`, `|>`, `>>`, `||`, `&&`, comparisons, `::`, `@` `^`, `+` `-`, `*` `/` `mod`, unary `-` `not`, application and `lazy`, `!`, `.`
- **`x |> f` is `f x`** and **`f >> g` is `fn $x -> g (f $x)`**. The parser removes these operators, so later stages never see them.
- **`T?` is `T option`.**
- **A `let` is recursive** when it has parameters or its value is an `fn`.
- **`let`, `fn` and `match` arms extend as far right as possible.** Use parentheses to limit them. An inner `match` takes all the cases after it.
- **`f -1` is a subtraction.** Write `f (-1)` for a negative argument.
- **`lazy f x` is `lazy (f x)`.**
- **A trailing `;`** is allowed before `)` and `;;`.
- **A top-level item ends with `;;`.** The last item may end at the end of the file.
- **Limits** protect programs that run untrusted scripts. Nesting deeper than 200 steps (a bracket or a `let` uses about two steps), and chains longer than 1000 (`a + b + ...`, `a.b.c...`), give an error and do not overflow the stack. Sequences (`a; b; c`) and lists have no limit.
- **Errors:** after an error, the parser skips to the next `;;` and continues. Items with errors are not in the result.
