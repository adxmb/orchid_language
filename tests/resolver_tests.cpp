// Resolver tests. Each test parses a small program and checks the diagnostics of the resolver.

#include <string>
#include <vector>

#include "orchid/parser.hpp"
#include "orchid/resolver.hpp"
#include "test_harness.hpp"

using namespace orchid;
using harness::show;

// ---------- Helpers ----------

namespace {

std::vector<Diagnostic> check(const std::string& src, const ResolveOptions& options) {
  ParseResult r = parse(src);
  CHECK(!has_errors(r.diagnostics));  // the test programs must have correct syntax
  return resolve(r.program, options);
}

std::vector<Diagnostic> check(const std::string& src) {
  return check(src, ResolveOptions::standard());
}

// The messages of all diagnostics with this severity.
std::vector<std::string> messages(const std::string& src, Severity severity) {
  std::vector<std::string> out;
  for (const Diagnostic& d : check(src))
    if (d.severity == severity) out.push_back(d.message);
  return out;
}

std::vector<std::string> errors(const std::string& src) { return messages(src, Severity::Error); }

// The first error, or "" when the program has no errors.
std::string err(const std::string& src) {
  std::vector<std::string> all = errors(src);
  return all.empty() ? "" : all[0];
}

bool ok(const std::string& src) { return check(src).empty(); }

bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

}  // namespace

// ---------- Names ----------

TEST(known_names_are_accepted) {
  CHECK(ok("let x = 1;; let y = x + 1;;"));
  CHECK(ok("let f a b = a + b;;"));
  CHECK(ok("let f x = fn y -> x + y;;"));
  CHECK(ok("print \"hi\";;"));
  CHECK(ok("let c = ref 0;; c := !c + 1;;"));
  CHECK(ok("let l = lazy (1 + 2);; force l;;"));
  CHECK(ok("let _ = print \"x\";;"));
  CHECK(ok("let x = 1 in x + 1;;"));
}

TEST(unknown_name_is_an_error) {
  CHECK_EQ(err("let x = y;;"), "unknown name 'y'");
  CHECK_EQ(err("let f a = a + b;;"), "unknown name 'b'");
  CHECK_EQ(errors("let x = a + b;;").size(), size_t{2});
}

TEST(error_position_points_at_the_name) {
  std::vector<Diagnostic> d = check("let x = 1;;\nlet y = abc;;");
  CHECK_EQ(d.size(), size_t{1});
  CHECK_EQ(d[0].span.line, 2u);
  CHECK_EQ(d[0].span.col, 9u);
  CHECK_EQ(d[0].span.length, 3u);
}

TEST(a_name_suggestion_is_given_for_a_small_typing_mistake) {
  CHECK(contains(err("let total = 1;; let y = totl;;"), "did you mean 'total'?"));
  CHECK(contains(err("let y = prnt \"x\";;"), "did you mean 'print'?"));
  CHECK(contains(err("let myVar = 1;; let y = myvar;;"), "did you mean 'myVar'?"));  // other case
  CHECK(contains(err("let area = 1;; let y = aera;;"), "did you mean 'area'?"));  // swapped letters
  CHECK(!contains(err("let abcdef = 1;; let y = zzzzzz;;"), "did you mean"));
  CHECK(!contains(err("let x = 1;; let y = z;;"), "did you mean"));  // names are too short
}

TEST(a_function_parameter_is_visible_in_the_body_only) {
  CHECK(ok("let f x = x;;"));
  CHECK_EQ(err("let f x = x;; let y = x;;"), "unknown name 'x'");
}

TEST(local_let_scope) {
  CHECK(ok("let f = let a = 1 in a + 1;;"));
  CHECK_EQ(err("let f = (let a = 1 in a) + a;;"), "unknown name 'a'");
  // A value is not visible in its own definition.
  CHECK_EQ(err("let f = let a = a + 1 in a;;"), "unknown name 'a'");
  // A function is visible in its own body.
  CHECK(ok("let f = let g n = if n == 0 then 0 else g (n - 1) in g 3;;"));
  CHECK(ok("let f = let g = fn n -> g in g;;"));
}

TEST(a_local_value_may_use_an_earlier_name_with_the_same_name) {
  CHECK(ok("let a = 1;; let b = let a = a + 1 in a;;"));
  CHECK(ok("let x = 1;; let x = x + 1;;"));
}

TEST(match_variables_are_visible_only_in_their_arm) {
  CHECK(ok("let f o = match o with | Some x -> x | None -> 0;;"));
  CHECK_EQ(err("let f o = match o with | Some x -> x | None -> x;;"), "unknown name 'x'");
  CHECK(ok("let f o = match o with | Some x when x > 0 -> x | _ -> 0;;"));
  CHECK_EQ(err("let f o = match o with | Some x when y > 0 -> x | _ -> 0;;"), "unknown name 'y'");
}

TEST(composition_operator_needs_both_functions) {
  CHECK(ok("let f x = x;; let g x = x;; let h = f >> g;;"));
  CHECK_EQ(err("let f x = x;; let h = f >> g;;"), "unknown name 'g'");
}

// ---------- Top-level order ----------

TEST(top_level_functions_can_call_each_other) {
  CHECK(
      ok("let even n = if n == 0 then true else odd (n - 1);;\n"
         "let odd n = if n == 0 then false else even (n - 1);;"));
  CHECK(ok("let a = f 1;; let f x = x;;"));  // a function is visible in the whole file
}

TEST(top_level_values_must_be_defined_before_use) {
  std::string e = err("let a = b;; let b = 1;;");
  CHECK(contains(e, "unknown name 'b'"));
  CHECK(contains(e, "defined on line 1"));
  CHECK(contains(e, "must be defined before"));
  CHECK(contains(err("let f x = x + total;;\nlet total = 5;;"), "defined on line 2"));
}

TEST(a_top_level_value_is_not_visible_in_its_own_definition) {
  CHECK(contains(err("let x = x + 1;;"), "a value cannot use itself in its own definition"));
  CHECK(contains(err("let x = x + 1;;"), "unknown name 'x'"));
}

TEST(top_level_definitions_cannot_clash) {
  CHECK(contains(err("let f x = 1;; let f x = 2;;"), "'f' is already defined on line 1"));
  CHECK(contains(err("let f x = 1;; let f = 2;;"), "already defined"));
  CHECK(contains(err("let f = 2;; let f x = 1;;"), "already defined"));
  CHECK(contains(err("let f = fn x -> x;; let f = fn y -> y;;"), "already defined"));
  CHECK(ok("let v = 1;; let v = 2;;"));  // a value may shadow a value
  CHECK(ok("let _ = print \"a\";; let _ = print \"b\";;"));
}

TEST(a_top_level_function_may_hide_a_global) { CHECK(ok("let print x = x;; print 1;;")); }

// ---------- Modules ----------

TEST(module_names_are_checked) {
  CHECK(ok("List.map (fn x -> x) [1];;"));
  CHECK(ok("import List;; List.length [1];;"));
  CHECK(ok("import List;; import String;;"));
  CHECK_EQ(err("Foo.bar 1;;"), "unknown module 'Foo'");
  CHECK(contains(err("Lisst.map 1;;"), "unknown module 'Lisst'; did you mean 'List'?"));
  CHECK(contains(err("List.mapp 1;;"), "the module 'List' has no 'mapp'; did you mean 'map'?"));
  CHECK(contains(err("List.zzz 1;;"), "the module 'List' has no 'zzz'"));
  CHECK(!contains(err("List.zzz 1;;"), "did you mean"));
}

TEST(imports_are_checked) {
  CHECK(contains(err("import Lisst;;"), "cannot find the module 'Lisst'; did you mean 'List'?"));
  CHECK(contains(err("import Nothing;;"), "cannot find the module 'Nothing'"));
  std::vector<std::string> w = messages("import List;;\nimport List;;", Severity::Warning);
  CHECK_EQ(w.size(), size_t{1});
  CHECK(contains(w[0], "already imported on line 1"));
  CHECK(errors("import List;; import List;;").empty());  // a repeated import is only a warning
}

TEST(host_can_give_its_own_names_and_modules) {
  ResolveOptions o;
  o.globals = {"log"};
  o.modules["Game"] = {"spawn", "kill"};
  CHECK(check("log \"x\";; Game.spawn 1;;", o).empty());
  CHECK(!check("print \"x\";;", o).empty());  // `print` is not in these options
  CHECK(!check("List.map 1;;", o).empty());
  CHECK(!check("Game.heal 1;;", o).empty());
}

// ---------- Constructors ----------

TEST(built_in_constructors) {
  CHECK(ok("let a = Some 1;; let b = None;; let c = Ok 1;; let d = Error \"x\";;"));
  CHECK(ok("let f o = match o with | Some x -> x | None -> 0;;"));
}

TEST(unknown_constructor_is_an_error) {
  CHECK_EQ(err("let a = Foo 1;;"), "unknown constructor 'Foo'");
  CHECK(contains(err("let a = Som 1;;"), "did you mean 'Some'?"));
  CHECK_EQ(err("let f x = match x with | Foo -> 1 | _ -> 2;;"), "unknown constructor 'Foo'");
}

TEST(user_constructors) {
  CHECK(ok("type color = Red | Green;; let c = Red;; let d = Green;;"));
  CHECK(
      ok("type shape = Circle of float | Rect of float * float;;\n"
         "let s = Rect (1.0, 2.0);;\n"
         "let f x = match x with | Circle r -> r | Rect (w, h) -> w * h;;"));
  CHECK(ok("let c = Red;; type color = Red | Green;;"));  // types are visible in the whole file
  CHECK(ok("let f = Circle;; type shape = Circle of float;;"));  // a constructor is a function
}

TEST(constructor_argument_count_is_checked) {
  CHECK(contains(err("let a = None 1;;"), "the constructor 'None' takes no argument"));
  CHECK(contains(err("let a = Some 1 2;;"), "the constructor 'Some' takes one argument"));
  CHECK(contains(err("let a = Some 1 2;;"), "use a tuple"));
  CHECK(contains(err("type t = A;; let a = A 1;;"), "takes no argument"));
  CHECK(ok("type t = Pair of int * int;; let a = Pair (1, 2);;"));
  CHECK(contains(err("type t = Pair of int * int;; let a = Pair 1 2;;"), "takes one argument"));
}

TEST(constructor_patterns_are_checked) {
  CHECK(contains(err("let f x = match x with | Some -> 1 | _ -> 2;;"), "needs an argument"));
  CHECK(contains(err("let f x = match x with | None y -> 1 | _ -> 2;;"), "takes no argument"));
}

TEST(a_constructor_cannot_be_defined_twice) {
  CHECK(contains(err("type a = X | Y;; type b = X;;"), "'X' is already defined on line 1"));
  CHECK(contains(err("type a = X | X;;"), "already defined"));
  CHECK(contains(err("type a = Some of int;;"), "is built in"));
}

TEST(a_type_cannot_be_defined_twice) {
  CHECK(contains(err("type t = A;; type t = B;;"), "the type 't' is already defined on line 1"));
  CHECK(contains(err("type int = A;;"), "'int' is a built-in type"));
}

// ---------- Patterns and parameters ----------

TEST(a_name_cannot_be_bound_twice_in_one_pattern) {
  CHECK(
      contains(err("let f p = match p with | (a, a) -> a;;"), "'a' is used twice in this pattern"));
  CHECK(contains(err("let f p = match p with | x :: x -> x | _ -> 0;;"), "used twice"));
  CHECK(contains(err("let f p = match p with | Some (a, [a]) -> a | _ -> 0;;"), "used twice"));
  CHECK(ok("let f p = match p with | (a, b) -> a + b;;"));
  CHECK(ok("let f p = match p with | (_, _) -> 0;;"));
}

TEST(record_patterns_bind_their_field_names) {
  CHECK(ok("let f p = match p with | { name, age = a } -> name ^ a;;"));
  CHECK_EQ(err("let f p = match p with | { name } -> age;;"), "unknown name 'age'");
  CHECK(contains(err("let f p = match p with | { name, name } -> name;;"), "used twice"));
}

TEST(a_name_cannot_be_used_twice_in_a_parameter_list) {
  CHECK(contains(err("let f x x = x;;"), "the parameter 'x' is used twice"));
  CHECK(contains(err("let f = fn a a -> a;;"), "the parameter 'a' is used twice"));
  CHECK(ok("let f _ _ = 1;;"));
  CHECK(ok("let f () () = 1;;"));
}

// ---------- Assignment ----------

TEST(assignment_targets) {
  CHECK(ok("let mut n = 0;; n := n + 1;;"));
  CHECK(ok("let c = ref 0;; c := 1;;"));
  CHECK(ok("let r = { v = ref 0 };; r.v := 1;;"));
  CHECK(contains(err("let f x = x;; f := 1;;"), "cannot assign to the function 'f'"));
  CHECK(contains(err("let f = let g x = x in g := 1;;"), "cannot assign to the function 'g'"));
  CHECK(contains(err("1 := 2;;"), "the left side of ':=' must be a variable or a field"));
  CHECK(contains(err("let c = ref 0;; !c := 2;;"), "the left side of ':='"));
  CHECK(contains(err("List.map := 1;;"), "belongs to another module"));
  CHECK_EQ(err("x := 1;;"), "unknown name 'x'");
}

// ---------- Records ----------

TEST(a_field_cannot_be_used_twice_in_a_record) {
  CHECK(contains(err("let r = { a = 1, a = 2 };;"), "the field 'a' is used twice"));
  CHECK(ok("let r = { a = 1, b = 2 };; let s = { r with a = 3 };;"));
  CHECK_EQ(err("let s = { r with a = 3 };;"), "unknown name 'r'");
}

// ---------- Types ----------

TEST(known_types_are_accepted) {
  CHECK(ok("let a : int = 1;;"));
  CHECK(ok("let a : int list = [];;"));
  CHECK(ok("let a : int thunk = lazy 1;;"));
  CHECK(ok("let a : 'a option = None;;"));
  CHECK(ok("let a : int? = None;;"));
  CHECK(ok("let f (x : number) : dyn = x;;"));
  CHECK(ok("let f (g : int -> int) (p : int * string) = g;;"));
  CHECK(ok("let a : (int, string) result = Ok 1;;"));
  CHECK(ok("let a : int ref = ref 1;;"));
}

TEST(unknown_type_is_an_error) {
  CHECK_EQ(err("let a : foo = 1;;"), "unknown type 'foo'");
  CHECK(contains(err("let a : strng = 1;;"), "did you mean 'string'?"));
  CHECK_EQ(err("let f (x : foo) = x;;"), "unknown type 'foo'");
  CHECK_EQ(err("let a = (1 : foo);;"), "unknown type 'foo'");
  CHECK_EQ(err("let f p = match p with | (x : foo) -> x;;"), "unknown type 'foo'");
}

TEST(user_types_are_visible_in_the_whole_file) {
  CHECK(ok("type person = { name : string, age : int };; let f (p : person) = p;;"));
  CHECK(ok("let f (p : person) = p;; type person = { name : string };;"));
  CHECK(ok("type 'a tree = Leaf | Node of 'a tree * 'a * 'a tree;;"));
  CHECK(ok("type a = A of b;; type b = B of a;;"));
}

TEST(type_argument_count_is_checked) {
  CHECK(
      contains(err("let a : list = [];;"), "the type 'list' takes 1 type argument, but it has 0"));
  CHECK(contains(err("let a : (int, int) list = [];;"), "takes 1 type argument, but it has 2"));
  CHECK(contains(err("let a : int int = 1;;"), "the type 'int' takes no type arguments"));
  CHECK(contains(err("type 'a box = B of 'a;; let a : box = B 1;;"), "takes 1 type argument"));
  CHECK(contains(err("let a : int result = Ok 1;;"), "takes 2 type arguments, but it has 1"));
}

TEST(type_variables_must_be_parameters_in_a_type_declaration) {
  CHECK(
      contains(err("type t = A of 'a;;"), "the type variable 'a is not a parameter of this type"));
  CHECK(ok("type 'a t = A of 'a;;"));
  CHECK(contains(err("type ('a, 'a) t = A;;"), "the type parameter 'a is used twice"));
  CHECK(contains(err("type t = { a : 'b };;"), "'b is not a parameter"));
  CHECK(ok("let f (x : 'a) : 'a = x;;"));  // free type variables are fine in annotations
}

TEST(a_field_cannot_be_declared_twice_in_a_record_type) {
  CHECK(
      contains(err("type t = { a : int, a : int };;"), "the field 'a' is used twice in this type"));
}

// ---------- Diagnostics ----------

TEST(diagnostics_are_in_source_order) {
  std::vector<Diagnostic> d = check("let a = x;;\ntype t = A of foo;;\nlet b = y;;");
  CHECK_EQ(d.size(), size_t{3});
  for (size_t i = 1; i < d.size(); ++i) CHECK(d[i - 1].span.offset < d[i].span.offset);
}

TEST(resolver_does_not_change_the_tree) {
  ParseResult r = parse("let f x = x + y;;");
  std::string before = ast::dump(r.program);
  resolve(r.program);
  CHECK_EQ(ast::dump(r.program), before);
}

TEST(resolve_expression_checks_one_expression) {
  ParseExprResult ok_expr = parse_expression("List.map (fn x -> x) [1]");
  CHECK(resolve_expression(*ok_expr.expr).empty());
  ParseExprResult bad = parse_expression("f 1");
  CHECK_EQ(resolve_expression(*bad.expr).size(), size_t{1});
}

TEST(a_tree_that_is_too_tall_is_refused) {
  // Only a tree that someone built by hand can be this tall.
  ast::Expr tall;
  tall.node = ast::EUnit{};
  tall.height = kMaxTreeHeight + 1;
  std::vector<Diagnostic> d = resolve_expression(tall);
  CHECK_EQ(d.size(), size_t{1});
  CHECK(contains(d[0].message, "too many levels"));
}

// ---------- Full program ----------

TEST(example_program) {
  const char* program = R"ml(
import List;;

type shape =
  | Circle of float
  | Rect of float * float;;

type person = { name : string, age : int };;

let area (s : shape) : float =
  match s with
  | Circle r -> 3.14 * r * r
  | Rect (w, h) -> w * h;;

let find_adult (people : person list) : person? =
  match people with
  | [] -> None
  | p :: rest -> if p.age >= 18 then Some p else find_adult rest;;

let make_counter () =
  let cell = ref 0 in
  fn () -> (cell := !cell + 1; !cell);;

let mut total = 0.0;;
let shapes = [Circle 1.0, Rect (2.0, 3.0)];;
List.iter (fn s -> total := total + area s) shapes;;
print "Total area: ${total}";;

let result =
  [1, 2, 3, 4, 5]
  |> List.filter (fn x -> x mod 2 == 0)
  |> List.map (fn x -> x * 10);;

let big = lazy (List.sum (List.range 1 1000000));;
if result <> [] then print "Sum: ${force big}";;
)ml";
  CHECK(check(program).empty());
}

TEST(example_program_with_mistakes_gives_one_error_for_each) {
  std::vector<std::string> e = errors(R"ml(
type shape = Circle of float;;
let area s = match s with | Circle r -> r * r | Square r -> r;;
let a = aera (Circle 1.0);;
let b : shap = Circle 2.0;;
)ml");
  CHECK_EQ(e.size(), size_t{3});
  CHECK(contains(e[0], "unknown constructor 'Square'"));
  CHECK(contains(e[1], "unknown name 'aera'; did you mean 'area'?"));
  CHECK(contains(e[2], "unknown type 'shap'; did you mean 'shape'?"));
}

int main() { return harness::run_all(); }
