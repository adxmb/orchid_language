// Tests for semantic types (types.hpp).

#include <string>
#include <variant>
#include <vector>

#include "orchid/parser.hpp"
#include "orchid/types.hpp"
#include "test_harness.hpp"

using namespace orchid;
using harness::show;

namespace {
std::string text(const TyPtr& t) { return to_string(*t); }
}  // namespace

// ---------- Numeric rules ----------

TEST(numeric_kinds) {
  CHECK(is_numeric(Prim::Int));
  CHECK(is_numeric(Prim::Float));
  CHECK(is_numeric(Prim::Number));
  CHECK(!is_numeric(Prim::String));
  CHECK(!is_numeric(Prim::Bool));
  CHECK(!is_numeric(Prim::Unit));
}

TEST(numeric_members_fit_the_family) {
  CHECK(numeric_fits(Prim::Int, Prim::Number));
  CHECK(numeric_fits(Prim::Float, Prim::Number));
  CHECK(numeric_fits(Prim::Int, Prim::Int));
  CHECK(numeric_fits(Prim::Number, Prim::Number));
  CHECK(!numeric_fits(Prim::Number, Prim::Int));  // the family does not fit a member
  CHECK(!numeric_fits(Prim::Int, Prim::Float));   // widening is a rule of `compatible`
  CHECK(!numeric_fits(Prim::Float, Prim::Int));
  CHECK(!numeric_fits(Prim::String, Prim::Number));
  CHECK(!numeric_fits(Prim::Int, Prim::String));
}

TEST(numeric_join_is_the_type_of_arithmetic) {
  CHECK(numeric_join(Prim::Int, Prim::Int) == Prim::Int);
  CHECK(numeric_join(Prim::Float, Prim::Float) == Prim::Float);
  CHECK(numeric_join(Prim::Int, Prim::Float) == Prim::Float);
  CHECK(numeric_join(Prim::Float, Prim::Int) == Prim::Float);
  CHECK(numeric_join(Prim::Number, Prim::Int) == Prim::Number);
  CHECK(numeric_join(Prim::Float, Prim::Number) == Prim::Number);
  CHECK(numeric_join(Prim::Number, Prim::Number) == Prim::Number);
}

// ---------- Making types ----------

TEST(primitive_types) {
  CHECK(Ty::integer()->kind() == Ty::Kind::Prim);
  CHECK(Ty::integer()->prim() == Prim::Int);
  CHECK(Ty::real()->prim() == Prim::Float);
  CHECK(Ty::number()->prim() == Prim::Number);
  CHECK(Ty::string()->prim() == Prim::String);
  CHECK(Ty::boolean()->prim() == Prim::Bool);
  CHECK(Ty::unit()->prim() == Prim::Unit);
  CHECK(Ty::dyn()->kind() == Ty::Kind::Dyn);
  CHECK(Ty::integer().get() == Ty::prim(Prim::Int).get());  // shared
}

TEST(constructed_types_have_the_right_parts) {
  TyPtr l = Ty::list(Ty::integer());
  CHECK(l->kind() == Ty::Kind::Con);
  CHECK_EQ(l->name(), "list");
  CHECK_EQ(l->args().size(), size_t{1});
  CHECK(l->args()[0]->prim() == Prim::Int);

  TyPtr f = Ty::fun(Ty::integer(), Ty::string());
  CHECK(f->kind() == Ty::Kind::Fun);
  CHECK(f->from()->prim() == Prim::Int);
  CHECK(f->to()->prim() == Prim::String);

  TyPtr t = Ty::tuple({Ty::integer(), Ty::string(), Ty::boolean()});
  CHECK(t->kind() == Ty::Kind::Tuple);
  CHECK_EQ(t->args().size(), size_t{3});

  TyPtr v = Ty::variable(7);
  CHECK(v->kind() == Ty::Kind::Var);
  CHECK(v->var() == 7u);
}

TEST(a_tuple_of_zero_or_one_elements_is_not_a_tuple) {
  CHECK(Ty::tuple({})->kind() == Ty::Kind::Prim);
  CHECK(Ty::tuple({})->prim() == Prim::Unit);
  CHECK(Ty::tuple({Ty::integer()})->prim() == Prim::Int);
}

TEST(curried_function_types) {
  TyPtr f = Ty::fun({Ty::integer(), Ty::string()}, Ty::boolean());
  CHECK_EQ(text(f), "int -> string -> bool");
  CHECK(f->to()->kind() == Ty::Kind::Fun);
  CHECK_EQ(text(Ty::fun(std::vector<TyPtr>{}, Ty::integer())), "int");
}

// ---------- Text ----------

TEST(simple_types_as_text) {
  CHECK_EQ(text(Ty::dyn()), "dyn");
  CHECK_EQ(text(Ty::unit()), "unit");
  CHECK_EQ(text(Ty::boolean()), "bool");
  CHECK_EQ(text(Ty::string()), "string");
  CHECK_EQ(text(Ty::integer()), "int");
  CHECK_EQ(text(Ty::real()), "float");
  CHECK_EQ(text(Ty::number()), "number");
  CHECK_EQ(text(Ty::con("person")), "person");
}

TEST(type_constructors_as_text) {
  CHECK_EQ(text(Ty::list(Ty::integer())), "int list");
  CHECK_EQ(text(Ty::list(Ty::list(Ty::integer()))), "int list list");
  CHECK_EQ(text(Ty::option(Ty::string())), "string option");
  CHECK_EQ(text(Ty::ref(Ty::integer())), "int ref");
  CHECK_EQ(text(Ty::thunk(Ty::real())), "float thunk");
  CHECK_EQ(text(Ty::list(Ty::con("person"))), "person list");
  CHECK_EQ(text(Ty::result(Ty::integer(), Ty::string())), "(int, string) result");
  CHECK_EQ(text(Ty::list(Ty::result(Ty::integer(), Ty::string()))), "(int, string) result list");
}

TEST(tuples_and_functions_as_text) {
  CHECK_EQ(text(Ty::tuple({Ty::integer(), Ty::string()})), "int * string");
  CHECK_EQ(text(Ty::fun(Ty::integer(), Ty::integer())), "int -> int");
  CHECK_EQ(text(Ty::fun({Ty::integer(), Ty::integer()}, Ty::integer())), "int -> int -> int");
  // A function on the left of an arrow needs parentheses.
  CHECK_EQ(text(Ty::fun(Ty::fun(Ty::integer(), Ty::integer()), Ty::integer())),
           "(int -> int) -> int");
  // A tuple binds tighter than an arrow.
  CHECK_EQ(text(Ty::fun(Ty::tuple({Ty::integer(), Ty::integer()}), Ty::integer())),
           "int * int -> int");
  CHECK_EQ(text(Ty::tuple({Ty::fun(Ty::integer(), Ty::integer()), Ty::string()})),
           "(int -> int) * string");
  CHECK_EQ(text(Ty::tuple({Ty::tuple({Ty::integer(), Ty::integer()}), Ty::string()})),
           "(int * int) * string");
}

TEST(arguments_that_need_parentheses) {
  CHECK_EQ(text(Ty::list(Ty::tuple({Ty::integer(), Ty::string()}))), "(int * string) list");
  CHECK_EQ(text(Ty::option(Ty::fun(Ty::integer(), Ty::integer()))), "(int -> int) option");
  CHECK_EQ(text(Ty::result(Ty::fun(Ty::integer(), Ty::integer()),
                           Ty::tuple({Ty::integer(), Ty::integer()}))),
           "(int -> int, int * int) result");
}

TEST(variables_are_named_in_order_of_appearance) {
  // The variable ids are 40 and 7, but the names are 'a and 'b.
  TyPtr f = Ty::fun(Ty::variable(40), Ty::fun(Ty::variable(7), Ty::variable(40)));
  CHECK_EQ(text(f), "'a -> 'b -> 'a");
  Scheme s{{40, 7},
           Ty::fun(Ty::fun(Ty::variable(1), Ty::variable(2)),
                   Ty::fun(Ty::list(Ty::variable(1)), Ty::list(Ty::variable(2))))};
  CHECK_EQ(to_string(s), "('a -> 'b) -> 'a list -> 'b list");
  CHECK_EQ(text(Ty::option(Ty::variable(3))), "'a option");
}

TEST(many_variables_get_distinct_names) {
  std::vector<TyPtr> items;
  for (uint32_t i = 0; i < 28; ++i) items.push_back(Ty::variable(100 + i));
  std::string t = text(Ty::tuple(items));
  CHECK(t.find("'a * 'b * 'c") == 0);
  CHECK(t.find("'z * 'a1 * 'b1") != std::string::npos);
}

// ---------- parse_type ----------

TEST(parse_type_reads_a_type) {
  ParseTypeResult r = parse_type("int -> string list");
  CHECK(r.type != nullptr);
  CHECK(r.diagnostics.empty());
  CHECK(std::holds_alternative<ast::TypeFun>(r.type->node));
}

TEST(parse_type_reports_errors) {
  ParseTypeResult a = parse_type("int ->");
  CHECK(a.type == nullptr);
  CHECK(has_errors(a.diagnostics));
  ParseTypeResult b = parse_type("int string int");  // `int string` is fine, then `int` too
  CHECK(b.type != nullptr);
  ParseTypeResult c = parse_type("int )");
  CHECK(c.type == nullptr);
  CHECK(has_errors(c.diagnostics));
  ParseTypeResult d = parse_type("");
  CHECK(d.type == nullptr);
  CHECK(has_errors(d.diagnostics));
}

// ---------- TypeEnv and from_syntax ----------

namespace {

// Parses `text` and converts it. Returns the type as text, or the first error.
std::string convert(const std::string& text, const TypeEnv& env) {
  ParseTypeResult p = parse_type(text);
  if (!p.type) return "syntax error";
  Unifier u;
  TyVarNames vars;
  std::vector<Diagnostic> diags;
  TyPtr t = from_syntax(*p.type, env, u, vars, diags);
  if (!diags.empty()) return diags[0].message;
  return to_string(*t);
}

}  // namespace

TEST(the_new_env_has_the_built_in_types_and_constructors) {
  TypeEnv env;
  for (const char* n : {"unit", "bool", "string", "int", "float", "number", "dyn", "list", "option",
                        "ref", "thunk", "result"})
    CHECK(env.find_type(n) != nullptr);
  CHECK(env.find_type("person") == nullptr);
  CHECK_EQ(env.find_type("result")->arity, size_t{2});
  CHECK(env.find_type("int")->is_builtin);

  const ConstructorInfo* some = env.find_constructor("Some");
  CHECK(some != nullptr);
  CHECK(some->has_arg);
  CHECK_EQ(to_string(some->scheme), "'a -> 'a option");
  CHECK_EQ(to_string(env.find_constructor("None")->scheme), "'a option");
  CHECK_EQ(to_string(env.find_constructor("Ok")->scheme), "'a -> ('a, 'b) result");
  CHECK_EQ(to_string(env.find_constructor("Error")->scheme), "'a -> ('b, 'a) result");
  CHECK(env.find_constructor("Circle") == nullptr);
}

TEST(a_declared_type_adds_its_constructors) {
  TypeEnv env;
  TypeDef shape;
  shape.name = "shape";
  shape.variants.push_back({"Circle", Ty::real()});
  shape.variants.push_back({"Empty", nullptr});
  CHECK(env.add_type(shape));
  CHECK(env.find_type("shape") != nullptr);
  CHECK_EQ(to_string(env.find_constructor("Circle")->scheme), "float -> shape");
  CHECK_EQ(to_string(env.find_constructor("Empty")->scheme), "shape");
  CHECK_EQ(env.find_constructor("Circle")->type_name, std::string("shape"));

  TypeDef pair;
  pair.name = "pair";
  pair.arity = 2;
  pair.variants.push_back({"Pair", Ty::tuple({Ty::variable(0), Ty::variable(1)})});
  CHECK(env.add_type(pair));
  CHECK_EQ(to_string(env.find_constructor("Pair")->scheme), "'a * 'b -> ('a, 'b) pair");
}

TEST(a_name_cannot_be_declared_twice) {
  TypeEnv env;
  TypeDef t;
  t.name = "int";
  CHECK(!env.add_type(t));
  TypeDef a;
  a.name = "a";
  a.variants.push_back({"Some", nullptr});  // the constructor is taken
  CHECK(!env.add_type(a));
  CHECK(env.find_type("a") == nullptr);
}

TEST(from_syntax_converts_built_in_types) {
  TypeEnv env;
  CHECK_EQ(convert("int", env), "int");
  CHECK_EQ(convert("number", env), "number");
  CHECK_EQ(convert("dyn", env), "dyn");
  CHECK_EQ(convert("int?", env), "int option");
  CHECK_EQ(convert("int thunk", env), "int thunk");
  CHECK_EQ(convert("(int, string) result list", env), "(int, string) result list");
  CHECK_EQ(convert("int * string -> bool", env), "int * string -> bool");
  CHECK_EQ(convert("(int -> int) -> int", env), "(int -> int) -> int");
}

TEST(from_syntax_shares_variables_by_name) {
  TypeEnv env;
  CHECK_EQ(convert("('a -> 'b) -> 'a list -> 'b list", env), "('a -> 'b) -> 'a list -> 'b list");
  CHECK_EQ(convert("'b -> 'a -> 'b", env), "'a -> 'b -> 'a");
}

TEST(from_syntax_uses_declared_types) {
  TypeEnv env;
  TypeDef person;
  person.name = "person";
  person.is_record = true;
  person.fields.push_back({"name", Ty::string()});
  CHECK(env.add_type(person));
  CHECK_EQ(convert("person list", env), "person list");
  Unifier u;
  TyVarNames vars;
  std::vector<Diagnostic> diags;
  ParseTypeResult p = parse_type("person");
  TyPtr t = from_syntax(*p.type, env, u, vars, diags);
  CHECK(t->kind() == Ty::Kind::Con);
  CHECK_EQ(t->name(), std::string("person"));
}

TEST(from_syntax_reports_errors_and_gives_dyn) {
  TypeEnv env;
  CHECK_EQ(convert("flot", env), "unknown type 'flot'");
  CHECK_EQ(convert("list", env), "the type 'list' takes 1 type argument, but it has 0");
  CHECK_EQ(convert("(int, int) list", env), "the type 'list' takes 1 type argument, but it has 2");
  CHECK_EQ(convert("int int", env), "the type 'int' takes 0 type arguments, but it has 1");

  // After an error the result is dyn, and each mistake is reported once.
  ParseTypeResult p = parse_type("flot -> flot list");
  Unifier u;
  TyVarNames vars;
  std::vector<Diagnostic> diags;
  TyPtr t = from_syntax(*p.type, env, u, vars, diags);
  CHECK_EQ(diags.size(), size_t{2});
  CHECK_EQ(to_string(*t), "dyn -> dyn list");
}

// ---------- compatible ----------

namespace {
Compat comp(const TyPtr& from, const TyPtr& to) { return compatible(*from, *to); }
}  // namespace

TEST(compatible_dyn_matches_everything) {
  CHECK(comp(Ty::integer(), Ty::dyn()) == Compat::Yes);
  CHECK(comp(Ty::dyn(), Ty::dyn()) == Compat::Yes);
  CHECK(comp(Ty::dyn(), Ty::integer()) == Compat::NeedsCheck);
  CHECK(comp(Ty::dyn(), Ty::list(Ty::string())) == Compat::NeedsCheck);
  CHECK(comp(Ty::list(Ty::dyn()), Ty::list(Ty::integer())) == Compat::NeedsCheck);
}

TEST(compatible_numbers) {
  CHECK(comp(Ty::integer(), Ty::integer()) == Compat::Yes);
  CHECK(comp(Ty::integer(), Ty::number()) == Compat::Yes);
  CHECK(comp(Ty::real(), Ty::number()) == Compat::Yes);
  CHECK(comp(Ty::number(), Ty::integer()) == Compat::NeedsCheck);
  CHECK(comp(Ty::number(), Ty::real()) == Compat::NeedsCheck);
  CHECK(comp(Ty::integer(), Ty::real()) == Compat::Yes);  // widening
  CHECK(comp(Ty::real(), Ty::integer()) == Compat::No);   // needs an explicit cast
  CHECK(comp(Ty::integer(), Ty::string()) == Compat::No);
  CHECK(comp(Ty::boolean(), Ty::integer()) == Compat::No);
}

TEST(compatible_widening_is_for_plain_values_only) {
  CHECK(comp(Ty::list(Ty::integer()), Ty::list(Ty::real())) == Compat::No);
  CHECK(comp(Ty::tuple({Ty::integer(), Ty::string()}), Ty::tuple({Ty::real(), Ty::string()})) ==
        Compat::No);
  CHECK(comp(Ty::list(Ty::integer()), Ty::list(Ty::number())) == Compat::Yes);
}

TEST(compatible_constructed_types) {
  CHECK(comp(Ty::list(Ty::integer()), Ty::list(Ty::integer())) == Compat::Yes);
  CHECK(comp(Ty::list(Ty::integer()), Ty::list(Ty::string())) == Compat::No);
  CHECK(comp(Ty::list(Ty::integer()), Ty::option(Ty::integer())) == Compat::No);
  CHECK(comp(Ty::con("a"), Ty::con("b")) == Compat::No);  // nominal
  CHECK(comp(Ty::con("a"), Ty::con("a")) == Compat::Yes);
  CHECK(comp(Ty::list(Ty::number()), Ty::list(Ty::integer())) == Compat::NeedsCheck);
  CHECK(comp(Ty::result(Ty::integer(), Ty::string()), Ty::result(Ty::number(), Ty::dyn())) ==
        Compat::Yes);
  CHECK(comp(Ty::list(Ty::integer()), Ty::integer()) == Compat::No);
}

TEST(compatible_ref_is_checked_both_ways) {
  CHECK(comp(Ty::ref(Ty::integer()), Ty::ref(Ty::integer())) == Compat::Yes);
  CHECK(comp(Ty::ref(Ty::integer()), Ty::ref(Ty::number())) == Compat::NeedsCheck);
  CHECK(comp(Ty::ref(Ty::integer()), Ty::ref(Ty::string())) == Compat::No);
}

TEST(compatible_functions_and_tuples) {
  TyPtr num_to_int = Ty::fun(Ty::number(), Ty::integer());
  TyPtr int_to_num = Ty::fun(Ty::integer(), Ty::number());
  CHECK(comp(num_to_int, int_to_num) == Compat::Yes);         // accepts more, returns less
  CHECK(comp(int_to_num, num_to_int) == Compat::NeedsCheck);  // the reverse needs checks
  CHECK(comp(Ty::fun(Ty::integer(), Ty::integer()), Ty::fun(Ty::string(), Ty::integer())) ==
        Compat::No);
  CHECK(comp(Ty::tuple({Ty::integer(), Ty::string()}), Ty::tuple({Ty::number(), Ty::dyn()})) ==
        Compat::Yes);
  CHECK(comp(Ty::tuple({Ty::integer(), Ty::string()}),
             Ty::tuple({Ty::integer(), Ty::string(), Ty::boolean()})) == Compat::No);
}

TEST(compatible_variables_are_left_to_the_unifier) {
  CHECK(comp(Ty::variable(0), Ty::integer()) == Compat::Yes);
  CHECK(comp(Ty::list(Ty::integer()), Ty::list(Ty::variable(3))) == Compat::Yes);
}

// ---------- Unifier ----------

TEST(unify_binds_variables) {
  Unifier u;
  TyPtr a = u.fresh();
  TyPtr b = u.fresh();
  CHECK(a->var() != b->var());
  CHECK(u.unify(a, Ty::integer()));
  CHECK_EQ(to_string(*u.resolve(a)), "int");
  CHECK(u.unify(b, Ty::list(a)));
  CHECK_EQ(to_string(*u.resolve(b)), "int list");
  CHECK(u.unify(Ty::fun(a, b), Ty::fun(Ty::integer(), u.fresh())));
}

TEST(unify_two_variables_then_one_type) {
  Unifier u;
  TyPtr a = u.fresh();
  TyPtr b = u.fresh();
  CHECK(u.unify(a, b));
  CHECK(u.unify(b, Ty::string()));
  CHECK_EQ(to_string(*u.resolve(a)), "string");
  CHECK(u.unify(a, a));
}

TEST(unify_rejects_conflicts) {
  Unifier u;
  CHECK(!u.unify(Ty::integer(), Ty::string()));
  CHECK(!u.unify(Ty::integer(), Ty::real()));  // exact match: widening is for `compatible`
  CHECK(!u.unify(Ty::list(Ty::integer()), Ty::option(Ty::integer())));
  CHECK(!u.unify(Ty::con("a"), Ty::con("b")));
  CHECK(!u.unify(Ty::tuple({Ty::integer(), Ty::integer()}),
                 Ty::tuple({Ty::integer(), Ty::integer(), Ty::integer()})));
  CHECK(!u.unify(Ty::integer(), Ty::fun(Ty::integer(), Ty::integer())));
}

TEST(unify_dyn_matches_without_binding) {
  Unifier u;
  TyPtr a = u.fresh();
  CHECK(u.unify(a, Ty::dyn()));
  CHECK_EQ(to_string(*u.resolve(a)), "'a");  // still unbound
  CHECK(u.unify(Ty::list(Ty::dyn()), Ty::list(Ty::integer())));
  CHECK(u.unify(Ty::dyn(), Ty::string()));
}

TEST(unify_has_an_occurs_check) {
  Unifier u;
  TyPtr a = u.fresh();
  CHECK(!u.unify(a, Ty::list(a)));
  CHECK(!u.unify(a, Ty::fun(Ty::integer(), a)));
}

TEST(a_failed_unify_changes_nothing) {
  Unifier u;
  TyPtr a = u.fresh();
  TyPtr b = u.fresh();
  // `a` is bound to int first, then `int` meets `string` and the whole call fails.
  CHECK(!u.unify(Ty::tuple({a, b, Ty::integer()}),
                 Ty::tuple({Ty::integer(), Ty::boolean(), Ty::string()})));
  CHECK_EQ(to_string(*u.resolve(a)), "'a");
  CHECK_EQ(to_string(*u.resolve(Ty::tuple({a, b}))), "'a * 'b");
  CHECK(u.unify(a, Ty::string()));  // still free
}

TEST(generalise_and_instantiate) {
  Unifier u;
  TyPtr a = u.fresh();
  TyPtr b = u.fresh();
  TyPtr id_list = Ty::fun(Ty::list(a), Ty::list(a));
  Scheme s = u.generalise(Ty::fun(id_list, b));
  CHECK_EQ(s.vars.size(), size_t{2});
  CHECK_EQ(to_string(s), "('a list -> 'a list) -> 'b");

  TyPtr one = u.instantiate(s);
  TyPtr two = u.instantiate(s);
  CHECK(u.unify(one,
                Ty::fun(Ty::fun(Ty::list(Ty::integer()), Ty::list(Ty::integer())), Ty::string())));
  // The second copy is independent of the first.
  CHECK(
      u.unify(two, Ty::fun(Ty::fun(Ty::list(Ty::boolean()), Ty::list(Ty::boolean())), Ty::unit())));
}

TEST(generalise_leaves_bound_variables_alone) {
  Unifier u;
  TyPtr a = u.fresh();
  TyPtr b = u.fresh();
  CHECK(u.unify(a, Ty::integer()));
  Scheme s = u.generalise(Ty::fun(a, b));
  CHECK_EQ(s.vars.size(), size_t{1});
  CHECK_EQ(to_string(s), "int -> 'a");
}

// `generalise` is not the final Hindley-Milner rule. It quantifies EVERY unbound variable of the
// type. That is right for a closed, top-level signature only. A type checker for `let` must
// leave out the variables that the surrounding environment still uses, and must not generalise
// an expression that is not a value (`ref []` is `'a list ref`, and a quantified `'a` would let
// a script put an int and then a string in it). When the checker adds both rules, this test
// changes with them.
TEST(generalise_quantifies_every_unbound_variable_for_now) {
  Unifier u;
  TyPtr a = u.fresh();  // imagine that an outer `let` still uses `a`
  TyPtr b = u.fresh();
  Scheme s = u.generalise(Ty::fun(a, b));
  CHECK_EQ(s.vars.size(), size_t{2});
  TyPtr cell = Ty::con("ref", {Ty::list(u.fresh())});  // the type of `ref []`
  CHECK_EQ(u.generalise(cell).vars.size(), size_t{1});
}

TEST(instantiate_a_constructor_scheme) {
  TypeEnv env;
  Unifier u;
  TyPtr some = u.instantiate(env.find_constructor("Some")->scheme);
  CHECK(u.unify(some, Ty::fun(Ty::integer(), u.fresh())));
  TyPtr none1 = u.instantiate(env.find_constructor("None")->scheme);
  TyPtr none2 = u.instantiate(env.find_constructor("None")->scheme);
  CHECK(u.unify(none1, Ty::option(Ty::integer())));
  CHECK(u.unify(none2, Ty::option(Ty::string())));
}

// ---------- parse_signature ----------

TEST(parse_signature_quantifies_the_variables) {
  TypeEnv env;
  std::optional<Scheme> s = parse_signature("('a -> 'b) -> 'a list -> 'b list", env);
  CHECK(s.has_value());
  CHECK_EQ(s->vars.size(), size_t{2});
  CHECK_EQ(to_string(*s), "('a -> 'b) -> 'a list -> 'b list");

  std::optional<Scheme> plain = parse_signature("int -> string", env);
  CHECK(plain.has_value());
  CHECK(plain->vars.empty());
  CHECK_EQ(to_string(*plain), "int -> string");
}

TEST(parse_signature_scheme_can_be_instantiated) {
  TypeEnv env;
  Unifier u;
  std::optional<Scheme> s = parse_signature("'a -> 'a list", env);
  CHECK(s.has_value());
  TyPtr one = u.instantiate(*s);
  TyPtr two = u.instantiate(*s);
  CHECK(u.unify(one, Ty::fun(Ty::integer(), u.fresh())));
  CHECK(u.unify(two, Ty::fun(Ty::string(), Ty::list(Ty::string()))));
  CHECK_EQ(to_string(*u.resolve(one)), "int -> int list");
}

TEST(parse_signature_uses_declared_types) {
  TypeEnv env;
  TypeDef person;
  person.name = "person";
  person.is_record = true;
  CHECK(env.add_type(person));
  std::optional<Scheme> s = parse_signature("person list -> person?", env);
  CHECK(s.has_value());
  CHECK_EQ(to_string(*s), "person list -> person option");
}

TEST(parse_signature_reports_the_reason) {
  TypeEnv env;
  std::string error;
  CHECK(!parse_signature("int ->", env, &error).has_value());
  CHECK(!error.empty());
  error.clear();
  CHECK(!parse_signature("flot -> int", env, &error).has_value());
  CHECK_EQ(error, "unknown type 'flot'");
  CHECK(!parse_signature("", env).has_value());  // no error pointer: no crash
}

int main() { return harness::run_all(); }