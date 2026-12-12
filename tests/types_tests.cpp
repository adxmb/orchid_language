// Tests for semantic types (types.hpp).

#include <string>
#include <vector>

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

int main() { return harness::run_all(); }