# Orchid

**A gradually typed, ML-style scripting language for C++ applications.**

Script your C++ programme with pattern matching and optional types. Calls to the host API are checked even in untyped scripts, and code reloads whilst the programme is running.

> Status: early development. The lexer, parser and name resolver are complete. Next: an interpreter.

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

1. **Easy C++ integration.** A small API for registering C++ functions, converting values and calling Orchid code. Adding Orchid to a CMake project takes just a few lines.
2. **Types that grow with the code.** Scripts work without type annotations. Add types wherever they are useful, one function or module at a time.
3. **A typed host API.** The types of registered C++ functions are derived from their C++ signatures. Incorrect calls to the host fail when the script is loaded, not at run time.
4. **Errors that identify the correct code.** When untyped code passes an incorrect value to typed code, the error points to the script line that caused it.
5. **Hot reloading.** State is explicit (`ref` and `let mut`), allowing the runtime to preserve state and replace code whilst the host programme is running.
6. **Safe by default.** Scripts can only perform the I/O that the host makes available to them.
7. **Fast start-up and a small runtime.** A bytecode VM, rather than a native compiler.

## Non-goals

- **Replacing OCaml, F# or Haskell** as general-purpose languages.
- **Maximum performance.** Orchid aims to be fast enough for scripting, like Lua. An LLVM back end is not planned.
- **A large standard library.** The host programme provides most of the functions.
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

## Layout

| Path                             | Contents                                                       |
| -------------------------------- | -------------------------------------------------------------- |
| `include/orchid/token.hpp`       | Token kinds, `Span` (source position), `Token`                 |
| `include/orchid/lexer.hpp`       | `lex(source)` returns tokens and diagnostics                   |
| `include/orchid/ast.hpp`         | Syntax tree: types, patterns, expressions, items               |
| `include/orchid/parser.hpp`      | `parse(source)` returns a programme and diagnostics            |
| `include/orchid/resolver.hpp`    | `resolve(program)` checks names, constructors and types        |
| `tools/orchidcheck.cpp`          | Syntax and name checker                                        |
| `tests/`                         | Lexer, parser and resolver tests (small built-in test harness) |
| `include/orchid/diagnostics.hpp` | `Diagnostic`, `Severity` and the error printer                 |
| `src/`                           | Implementation                                                 |
| `tools/lexdump.cpp`              | Token-dump tool                                                |
| `tools/parsedump.cpp`            | Syntax-tree dump tool                                          |
| `tests/`                         | Lexer and parser tests (small built-in test harness)           |
| `examples/geometry.orch`         | Example programme that uses all syntax                         |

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
