#pragma once

// The types of the built-in functions.
//
// Each signature is written in Orchid type syntax. `parse_signature` (types.hpp) reads it.
// The interpreter does not check types yet, so a signature only describes what a function
// does. Later steps use these signatures: the type checker (step 5), and the host API
// (the C++ side can compare its own functions with them).
//
// The signatures describe what the functions accept today, not what we might want later.
// For example, `failwith` accepts any value (it prints it), so its parameter is `'a`.

#include <string>
#include <string_view>
#include <vector>

namespace orchid {

struct BuiltinSignature {
  std::string module;  // "" for a global function, like `print`
  std::string name;
  std::string type;  // for example "('a -> 'b) -> 'a list -> 'b list"
};

// All built-in functions. Keep this list equal to the names in builtins.cpp and in
// ResolveOptions::standard() (a test checks both).
const std::vector<BuiltinSignature>& builtin_signatures();

// Finds one signature, or returns null. Use module "" for a global function.
const BuiltinSignature* find_builtin_signature(std::string_view module, std::string_view name);

}  // namespace orchid