#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "orchid/ast.hpp"
#include "orchid/diagnostics.hpp"

namespace orchid {

// What the host program provides to scripts. The resolver needs this to know which
// names exist.
struct ResolveOptions {
  // Global functions and values, like `print`.
  std::set<std::string> globals;
  // Modules, with the names that each module exports, like `List` -> {map, filter, ...}.
  // A script can use `List.map` without `import List`. The `import` item checks that the
  // module exists.
  std::map<std::string, std::set<std::string>> modules;

  // The names that Orchid itself provides.
  static ResolveOptions standard();
};

// Checks names in a program that comes from `parse`. It does not change the tree.
//
// Checks:
// - Every variable, constructor, type and module that the script uses exists.
//   An unknown name gets a "did you mean ...?" hint when a similar name exists.
// - A constructor gets the right number of arguments (in expressions and in patterns).
// - A name is not bound twice in one pattern, one parameter list, or one record.
// - A top-level function is not defined twice, and a value does not reuse its name.
// - The left side of `:=` is a variable or a field, and not a function.
// - Type variables in a `type` declaration are declared.
//
// Scope rules:
// - A top-level function (a `let` with parameters, or with an `fn` value) is visible in the
//   whole file. Because of this, top-level functions can call each other. The interpreter
//   must create all top-level functions before it runs the first item.
// - A top-level value is visible after its definition. A later `let` can reuse the name of
//   an earlier value.
// - A local `let` function can call itself. A local value is visible only in the `in` part.
//
// Returns diagnostics in source order. The tree must come from `parse` (its height is
// limited, so the checker can use recursion).
std::vector<Diagnostic> resolve(const ast::Program& program,
                                const ResolveOptions& options = ResolveOptions::standard());

// The same check for one expression. Used by tests and tools.
std::vector<Diagnostic> resolve_expression(
    const ast::Expr& expr, const ResolveOptions& options = ResolveOptions::standard());

}  // namespace orchid
