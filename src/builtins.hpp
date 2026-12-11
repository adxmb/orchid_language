#pragma once

#include "orchid/interpreter.hpp"

namespace orchid {

// Defines the built-in functions and modules (`print`, `List`, `String`, ...) in an
// interpreter. The names must match ResolveOptions::standard() in resolver.cpp.
void register_builtins(Interpreter& interp);

}  // namespace orchid
