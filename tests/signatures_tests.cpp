// Tests for the signatures of the built-in functions (signatures.hpp).

#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "orchid/interpreter.hpp"
#include "orchid/resolver.hpp"
#include "orchid/signatures.hpp"
#include "orchid/types.hpp"
#include "test_harness.hpp"

using namespace orchid;
using harness::show;

namespace {

std::string qualified(const BuiltinSignature& s) {
  return s.module.empty() ? s.name : s.module + "." + s.name;
}

// All names that a ResolveOptions has, as "name" and "Module.name".
std::set<std::string> names_of(const ResolveOptions& o) {
  std::set<std::string> out(o.globals.begin(), o.globals.end());
  for (const auto& m : o.modules)
    for (const std::string& n : m.second) out.insert(m.first + "." + n);
  return out;
}

}  // namespace

TEST(every_signature_is_a_valid_function_type) {
  TypeEnv env;
  for (const BuiltinSignature& s : builtin_signatures()) {
    std::string error;
    std::optional<Scheme> scheme = parse_signature(s.type, env, &error);
    CHECK(scheme.has_value());
    if (!scheme) {
      std::cout << "  " << qualified(s) << ": " << error << "\n";
      continue;
    }
    CHECK(scheme->type->kind() == Ty::Kind::Fun);  // every built-in takes an argument
    CHECK_EQ(to_string(*scheme), s.type);          // the text is in the same form that we print
  }
}

TEST(no_signature_is_listed_twice) {
  std::set<std::string> seen;
  for (const BuiltinSignature& s : builtin_signatures()) CHECK(seen.insert(qualified(s)).second);
}

TEST(the_signatures_match_the_names_in_the_interpreter) {
  std::set<std::string> from_signatures;
  for (const BuiltinSignature& s : builtin_signatures()) from_signatures.insert(qualified(s));
  Interpreter interp;
  CHECK(names_of(interp.resolve_options()) == from_signatures);
}

TEST(the_signatures_match_the_standard_resolver_names) {
  std::set<std::string> from_signatures;
  for (const BuiltinSignature& s : builtin_signatures()) from_signatures.insert(qualified(s));
  CHECK(names_of(ResolveOptions::standard()) == from_signatures);
}

TEST(find_builtin_signature_finds_by_module_and_name) {
  const BuiltinSignature* map = find_builtin_signature("List", "map");
  CHECK(map != nullptr);
  CHECK_EQ(map->type, std::string("('a -> 'b) -> 'a list -> 'b list"));
  CHECK(find_builtin_signature("", "print") != nullptr);
  CHECK(find_builtin_signature("", "map") == nullptr);
  CHECK(find_builtin_signature("List", "nothing") == nullptr);
}

TEST(the_number_of_parameters_matches_the_function) {
  // A function that has n parameters can be called with n arguments. Call each built-in with
  // its arrow count of unit values. It must fail inside the function, not with "too many
  // arguments". (We cannot check the arity directly, so this checks that the call is accepted
  // as far as the argument count goes.)
  for (const BuiltinSignature& s : builtin_signatures()) {
    TypeEnv env;
    std::optional<Scheme> scheme = parse_signature(s.type, env);
    CHECK(scheme.has_value());
    if (!scheme) continue;
    size_t n = 0;
    for (const Ty* t = scheme->type.get(); t->kind() == Ty::Kind::Fun; t = t->to().get()) ++n;

    std::string call = qualified(s);
    for (size_t i = 0; i < n; ++i) call += " ()";
    Interpreter interp;
    interp.set_output([](std::string_view) {});
    RunResult r = interp.run(call + ";;");
    std::string message;
    if (r.error) message = r.error->message;
    CHECK(message.find("too many") == std::string::npos);
    CHECK(message.find("not a function") == std::string::npos);

    // One more argument than the signature has must be refused, unless the result of the
    // function could itself be a function (a type variable, or a function type).
    const Ty* result = scheme->type.get();
    while (result->kind() == Ty::Kind::Fun) result = result->to().get();
    if (result->kind() == Ty::Kind::Var) continue;
    Interpreter interp2;
    interp2.set_output([](std::string_view) {});
    RunResult r2 = interp2.run(call + " ();;");
    CHECK(r2.error.has_value() || !r2.ok());
  }
}

int main() { return harness::run_all(); }