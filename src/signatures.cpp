#include "orchid/signatures.hpp"

namespace orchid {

const std::vector<BuiltinSignature>& builtin_signatures() {
  static const std::vector<BuiltinSignature> table = {
      // Global functions.
      {"", "print", "'a -> unit"},
      {"", "ref", "'a -> 'a ref"},
      {"", "force", "'a thunk -> 'a"},
      {"", "ignore", "'a -> unit"},
      {"", "fst", "'a * 'b -> 'a"},
      {"", "snd", "'a * 'b -> 'b"},
      {"", "failwith", "'a -> 'b"},

      // List. `List.sum` adds ints and floats. The result is a float if any item is a float.
      {"List", "map", "('a -> 'b) -> 'a list -> 'b list"},
      {"List", "filter", "('a -> bool) -> 'a list -> 'a list"},
      {"List", "iter", "('a -> 'b) -> 'a list -> unit"},
      {"List", "fold", "('a -> 'b -> 'a) -> 'a -> 'b list -> 'a"},
      {"List", "sum", "number list -> number"},
      {"List", "range", "int -> int -> int list"},
      {"List", "length", "'a list -> int"},
      {"List", "rev", "'a list -> 'a list"},
      {"List", "head", "'a list -> 'a"},
      {"List", "tail", "'a list -> 'a list"},
      {"List", "append", "'a list -> 'a list -> 'a list"},

      // String.
      {"String", "length", "string -> int"},
      {"String", "upper", "string -> string"},
      {"String", "lower", "string -> string"},
      {"String", "split", "string -> string -> string list"},
      {"String", "join", "string -> string list -> string"},
      {"String", "contains", "string -> string -> bool"},
      {"String", "trim", "string -> string"},
  };
  return table;
}

const BuiltinSignature* find_builtin_signature(std::string_view module, std::string_view name) {
  for (const BuiltinSignature& s : builtin_signatures())
    if (s.module == module && s.name == name) return &s;
  return nullptr;
}

}  // namespace orchid