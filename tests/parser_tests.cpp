// Parser tests. The tests compare the S-expression dump of the tree with the expected text.

#include <string>
#include <vector>

#include "orchid/parser.hpp"
#include "test_harness.hpp"

using namespace orchid;
using harness::show;

// ---------- Helpers ----------

namespace {

std::string first_error(const std::vector<Diagnostic>& diags) {
  for (const Diagnostic& d : diags)
    if (d.severity == Severity::Error) return d.message;
  return "";
}

// The dump of one expression, or "ERROR: message".
std::string e(const std::string& src) {
  ParseExprResult r = parse_expression(src);
  if (!r.expr) return "ERROR: " + first_error(r.diagnostics);
  return ast::dump(*r.expr);
}

// The dump of a program, one item for each line, without the last line break.
std::string prog(const std::string& src) {
  ParseResult r = parse(src);
  if (has_errors(r.diagnostics)) return "ERROR: " + first_error(r.diagnostics);
  std::string out = ast::dump(r.program);
  if (!out.empty()) out.pop_back();
  return out;
}

std::vector<std::string> errors(const std::string& src) {
  std::vector<std::string> out;
  for (const Diagnostic& d : parse(src).diagnostics)
    if (d.severity == Severity::Error) out.push_back(d.message);
  return out;
}

bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

// The dump of the pattern in `match v with | <src> -> 0`.
std::string pat(const std::string& src) {
  ParseExprResult r = parse_expression("match v with | " + src + " -> 0");
  if (!r.expr) return "ERROR: " + first_error(r.diagnostics);
  return ast::dump(*std::get<ast::EMatch>(r.expr->node).cases[0].pattern);
}

// The dump of the type in `let x : <src> = 0;;`.
std::string ty(const std::string& src) {
  ParseResult r = parse("let x : " + src + " = 0;;");
  if (has_errors(r.diagnostics)) return "ERROR: " + first_error(r.diagnostics);
  return ast::dump(*std::get<ast::ILet>(r.program.items[0].node).binding.return_type);
}

std::string repeat(const std::string& s, int n) {
  std::string out;
  out.reserve(s.size() * static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) out += s;
  return out;
}

}  // namespace

// ---------- Precedence and associativity ----------

TEST(arithmetic_precedence) {
  CHECK_EQ(e("1 + 2 * 3"), "(+ 1 (* 2 3))");
  CHECK_EQ(e("1 * 2 + 3"), "(+ (* 1 2) 3)");
  CHECK_EQ(e("1 - 2 - 3"), "(- (- 1 2) 3)");
  CHECK_EQ(e("8 / 4 / 2"), "(/ (/ 8 4) 2)");
  CHECK_EQ(e("x mod 2 == 0"), "(== (mod x 2) 0)");
  CHECK_EQ(e("a + b < c + d"), "(< (+ a b) (+ c d))");
}

TEST(right_associative_operators) {
  CHECK_EQ(e("a :: b :: c"), "(:: a (:: b c))");
  CHECK_EQ(e("a @ b @ c"), "(@ a (@ b c))");
  CHECK_EQ(e("\"a\" ^ \"b\""), "(^ \"a\" \"b\")");
  CHECK_EQ(e("a := b := c"), "(:= a (:= b c))");
  CHECK_EQ(e("a || b || c"), "(|| a (|| b c))");
}

TEST(logic_and_comparison) {
  CHECK_EQ(e("a || b && c"), "(|| a (&& b c))");
  CHECK_EQ(e("a == b && c <> d"), "(&& (== a b) (<> c d))");
  CHECK_EQ(e("a <= b"), "(<= a b)");
  CHECK_EQ(e("a >= b"), "(>= a b)");
}

TEST(pipes_and_composition) {
  CHECK_EQ(e("a |> f |> g"), "(app g (app f a))");
  CHECK_EQ(e("x |> List.map f"), "(app List.map f x)");
  CHECK_EQ(e("1 + 2 |> f"), "(app f (+ 1 2))");
  CHECK_EQ(e("x := a |> f"), "(:= x (app f a))");
  CHECK_EQ(e("f >> g"), "(fn ($x) (app g (app f $x)))");
  CHECK_EQ(e("x |> fn y -> y + 1"), "(app (fn (y) (+ y 1)) x)");
}

TEST(unary_operators) {
  CHECK_EQ(e("-a * b"), "(* (neg a) b)");
  CHECK_EQ(e("- - a"), "(neg (neg a))");
  CHECK_EQ(e("not a && b"), "(&& (not a) b)");
  CHECK_EQ(e("-f x"), "(neg (app f x))");
  CHECK_EQ(e("1 - -2"), "(- 1 (neg 2))");
}

TEST(minus_after_a_name_is_subtraction) {
  CHECK_EQ(e("f -1"), "(- f 1)");
  CHECK_EQ(e("f (-1)"), "(app f (neg 1))");
}

TEST(application) {
  CHECK_EQ(e("f x y"), "(app f x y)");
  CHECK_EQ(e("f (g x) y"), "(app f (app g x) y)");
  CHECK_EQ(e("f x + g y"), "(+ (app f x) (app g y))");
  CHECK_EQ(e("Some 1"), "(app Some 1)");
  CHECK_EQ(e("Rect (2.0, 3.0)"), "(app Rect (tuple 2.0 3.0))");
}

TEST(deref_and_field_access) {
  CHECK_EQ(e("!x + 1"), "(+ (! x) 1)");
  CHECK_EQ(e("!r.v"), "(! (. r v))");
  CHECK_EQ(e("f !x"), "(app f (! x))");
  CHECK_EQ(e("p.a.b"), "(. (. p a) b)");
  CHECK_EQ(e("f p.x"), "(app f (. p x))");
}

TEST(sequences) {
  CHECK_EQ(e("a; b; c"), "(; a b c)");
  CHECK_EQ(e("a; b;"), "(; a b)");
  CHECK_EQ(e("(a; b)"), "(; a b)");
  CHECK_EQ(e("(a; b;)"), "(; a b)");
  CHECK_EQ(e("a := 1; b := 2"), "(; (:= a 1) (:= b 2))");
}

// ---------- Atoms ----------

TEST(literals) {
  CHECK_EQ(e("()"), "()");
  CHECK_EQ(e("true"), "true");
  CHECK_EQ(e("false"), "false");
  CHECK_EQ(e("42"), "42");
  CHECK_EQ(e("2.5"), "2.5");
  CHECK_EQ(e("1.0"), "1.0");
  CHECK_EQ(e("\"hi\""), "\"hi\"");
}

TEST(tuples_lists_and_annotations) {
  CHECK_EQ(e("(1, \"a\")"), "(tuple 1 \"a\")");
  CHECK_EQ(e("(x := 1, 2)"), "(tuple (:= x 1) 2)");
  CHECK_EQ(e("(a)"), "a");
  CHECK_EQ(e("[]"), "(list)");
  CHECK_EQ(e("[1, 2, 3]"), "(list 1 2 3)");
  CHECK_EQ(e("[(1, 2), (3, 4)]"), "(list (tuple 1 2) (tuple 3 4))");
  CHECK_EQ(e("(x : int)"), "(: x int)");
  CHECK_EQ(e("(x : int list)"), "(: x (list int))");
}

TEST(records) {
  CHECK_EQ(e("{ a = 1, b = 2 }"), "(record (a 1) (b 2))");
  CHECK_EQ(e("{ a = 1, }"), "(record (a 1))");
  CHECK_EQ(e("{ p with age = 31 }"), "(record-with p (age 31))");
  CHECK_EQ(e("{ p.q with a = 1, b = 2 }"), "(record-with (. p q) (a 1) (b 2))");
}

TEST(string_interpolation) {
  CHECK_EQ(e("\"a ${x} b ${y + 1}\""), "(interp \"a \" x \" b \" (+ y 1) \"\")");
  CHECK_EQ(e("\"${a}\""), "(interp \"\" a \"\")");
  CHECK_EQ(e("f \"x ${g \"y ${z}\"}\""),
           "(app f (interp \"x \" (app g (interp \"y \" z \"\")) \"\"))");
}

TEST(module_paths_and_constructors) {
  CHECK_EQ(e("List.map"), "List.map");
  CHECK_EQ(e("Math.Geo.area"), "Math.Geo.area");
  CHECK_EQ(e("Some"), "Some");
  CHECK_EQ(e("Option.Some"), "Option.Some");
  CHECK_EQ(e("List.iter f xs"), "(app List.iter f xs)");
}

// ---------- Control flow and binding ----------

TEST(if_expressions) {
  CHECK_EQ(e("if a then b else c"), "(if a b c)");
  CHECK_EQ(e("if a then b"), "(if a b)");
  CHECK_EQ(e("if a then if b then c else d"), "(if a (if b c d))");
  CHECK_EQ(e("if a then b else c; d"), "(; (if a b c) d)");
  CHECK_EQ(e("if a then b; c"), "(; (if a b) c)");
  CHECK_EQ(e("if a then b else c + 1"), "(if a b (+ c 1))");
  CHECK_EQ(e("if a then x := 1 else x := 2"), "(if a (:= x 1) (:= x 2))");
  CHECK_EQ(e("if a then (b; c)"), "(if a (; b c))");
}

TEST(lambdas) {
  CHECK_EQ(e("fn x -> x + 1"), "(fn (x) (+ x 1))");
  CHECK_EQ(e("fn x y -> x"), "(fn (x y) x)");
  CHECK_EQ(e("fn (x : int) -> x"), "(fn (x:int) x)");
  CHECK_EQ(e("fn () -> 1"), "(fn (_:unit) 1)");
  CHECK_EQ(e("fn _ -> 1"), "(fn (_) 1)");
  CHECK_EQ(e("fn x -> a; b"), "(fn (x) (; a b))");
  CHECK_EQ(e("map (fn x -> x) xs"), "(app map (fn (x) x) xs)");
}

TEST(let_expressions) {
  CHECK_EQ(e("let x = 1 in x"), "(let x () 1 x)");
  CHECK_EQ(e("let x : int = 1 in x"), "(let x () :int 1 x)");
  CHECK_EQ(e("let mut n = 0 in n"), "(let mut n () 0 n)");
  CHECK_EQ(e("let a = 1 in let b = 2 in a + b"), "(let a () 1 (let b () 2 (+ a b)))");
  CHECK_EQ(e("let x = a; b in x"), "(let x () (; a b) x)");
}

TEST(let_extends_as_far_right_as_possible) {
  CHECK_EQ(e("let x = 1 in x; y"), "(let x () 1 (; x y))");
  CHECK_EQ(e("let x = 1 in x + 1"), "(let x () 1 (+ x 1))");
}

TEST(functions_are_recursive_automatically) {
  CHECK_EQ(e("let f x = x in f"), "(let rec f (x) x f)");
  CHECK_EQ(e("let f = fn x -> x in f"), "(let rec f () (fn (x) x) f)");
  CHECK_EQ(e("let f (x : int) : int = x in f"), "(let rec f (x:int) :int x f)");
  CHECK_EQ(e("let x = 5 in x"), "(let x () 5 x)");  // values are not recursive
}

TEST(match_expressions) {
  CHECK_EQ(e("match x with | A -> 1 | B -> 2"), "(match x (A 1) (B 2))");
  CHECK_EQ(e("match x with A -> 1 | B -> 2"), "(match x (A 1) (B 2))");
  CHECK_EQ(e("match x with | n when n > 0 -> 1 | _ -> 0"), "(match x (n when (> n 0) 1) (_ 0))");
  CHECK_EQ(e("match f x with | A -> 1"), "(match (app f x) (A 1))");
}

TEST(match_arm_takes_a_whole_sequence) {
  CHECK_EQ(e("match x with | A -> f (); g () | B -> h ()"),
           "(match x (A (; (app f ()) (app g ()))) (B (app h ())))");
}

TEST(nested_match_takes_the_following_cases) {
  CHECK_EQ(e("match a with | X -> match b with | Y -> 1 | Z -> 2"),
           "(match a (X (match b (Y 1) (Z 2))))");
  CHECK_EQ(e("match a with | X -> (match b with | Y -> 1) | Z -> 2"),
           "(match a (X (match b (Y 1))) (Z 2))");
}

TEST(lazy_and_references) {
  CHECK_EQ(e("lazy f x"), "(lazy (app f x))");
  CHECK_EQ(e("lazy (f x)"), "(lazy (app f x))");
  CHECK_EQ(e("force t"), "(app force t)");
  CHECK_EQ(e("ref 0"), "(app ref 0)");
  CHECK_EQ(e("cell := !cell + 1"), "(:= cell (+ (! cell) 1))");
}

// ---------- Patterns ----------

TEST(simple_patterns) {
  CHECK_EQ(pat("_"), "_");
  CHECK_EQ(pat("x"), "x");
  CHECK_EQ(pat("0"), "0");
  CHECK_EQ(pat("-1"), "-1");
  CHECK_EQ(pat("2.5"), "2.5");
  CHECK_EQ(pat("\"s\""), "\"s\"");
  CHECK_EQ(pat("true"), "true");
  CHECK_EQ(pat("()"), "()");
}

TEST(constructor_patterns) {
  CHECK_EQ(pat("None"), "None");
  CHECK_EQ(pat("Some x"), "(Some x)");
  CHECK_EQ(pat("Some (a, b)"), "(Some (tuple a b))");
  CHECK_EQ(pat("Some None"), "(Some None)");
  CHECK_EQ(pat("Rect (w, h)"), "(Rect (tuple w h))");
  CHECK_EQ(pat("(Some x)"), "(Some x)");
}

TEST(list_and_cons_patterns) {
  CHECK_EQ(pat("[]"), "(list)");
  CHECK_EQ(pat("[a, b]"), "(list a b)");
  CHECK_EQ(pat("x :: rest"), "(:: x rest)");
  CHECK_EQ(pat("a :: b :: rest"), "(:: a (:: b rest))");
  CHECK_EQ(pat("Some x :: rest"), "(:: (Some x) rest)");
}

TEST(tuple_record_and_annotated_patterns) {
  CHECK_EQ(pat("(a, b)"), "(tuple a b)");
  CHECK_EQ(pat("(x : int)"), "(: x int)");
  CHECK_EQ(pat("{ name, age = a }"), "(record name (age a))");
}

// ---------- Types ----------

TEST(types) {
  CHECK_EQ(ty("int"), "int");
  CHECK_EQ(ty("number"), "number");
  CHECK_EQ(ty("dyn"), "dyn");
  CHECK_EQ(ty("int list"), "(list int)");
  CHECK_EQ(ty("'a option"), "(option 'a)");
  CHECK_EQ(ty("'a list list"), "(list (list 'a))");
  CHECK_EQ(ty("int * string"), "(* int string)");
  CHECK_EQ(ty("int -> int -> int"), "(-> int (-> int int))");
  CHECK_EQ(ty("float * float -> float"), "(-> (* float float) float)");
  CHECK_EQ(ty("(int -> int) list"), "(list (-> int int))");
  CHECK_EQ(ty("(int, string) result"), "(result int string)");
}

TEST(optional_type_shorthand) {
  CHECK_EQ(ty("int?"), "(option int)");
  CHECK_EQ(ty("person list?"), "(option (list person))");
  CHECK_EQ(ty("int option"), ty("int?"));
}

// ---------- Items ----------

TEST(let_items) {
  CHECK_EQ(prog("let x = 5;;"), "(def x () 5)");
  CHECK_EQ(prog("let add x y = x + y;;"), "(def rec add (x y) (+ x y))");
  CHECK_EQ(prog("let mut n = 0;;"), "(def mut n () 0)");
  CHECK_EQ(prog("let f (x : int) : int = x;;"), "(def rec f (x:int) :int x)");
  CHECK_EQ(prog("let main () = print \"x\";;"), "(def rec main (_:unit) (app print \"x\"))");
  CHECK_EQ(prog("let _ = f ();;"), "(def _ () (app f ()))");
}

TEST(type_items) {
  CHECK_EQ(prog("type color = Red | Green | Blue;;"), "(type color (Red) (Green) (Blue))");
  CHECK_EQ(prog("type 'a option = None | Some of 'a;;"), "(type 'a option (None) (Some 'a))");
  CHECK_EQ(prog("type ('a, 'b) result = Ok of 'a | Error of 'b;;"),
           "(type 'a 'b result (Ok 'a) (Error 'b))");
  CHECK_EQ(prog("type shape = | Circle of float | Rect of float * float;;"),
           "(type shape (Circle float) (Rect (* float float)))");
  CHECK_EQ(prog("type point = { x : int, y : int };;"), "(type point (record (x int) (y int)))");
}

TEST(import_and_expression_items) {
  CHECK_EQ(prog("import List;;"), "(import List)");
  CHECK_EQ(prog("print \"hi\";;"), "(app print \"hi\")");
  CHECK_EQ(prog("let x = 1 in x;;"), "(let x () 1 x)");
  CHECK_EQ(prog("a; b;;"), "(; a b)");
}

TEST(several_items) {
  CHECK_EQ(prog("let a = 1;; let b = 2;;"), "(def a () 1)\n(def b () 2)");
  CHECK_EQ(prog("let a = 1;;\nlet f x = a + x;;\nf 2;;"),
           "(def a () 1)\n(def rec f (x) (+ a x))\n(app f 2)");
}

TEST(last_item_may_end_at_end_of_input) {
  CHECK_EQ(prog("let a = 1"), "(def a () 1)");
  CHECK_EQ(prog("let a = 1;; let b = 2"), "(def a () 1)\n(def b () 2)");
}

TEST(empty_programs) {
  CHECK_EQ(prog(""), "");
  CHECK_EQ(prog(";; ;;"), "");
  CHECK_EQ(prog("// only a comment\n"), "");
}

// ---------- Positions ----------

TEST(expression_spans) {
  ParseExprResult r = parse_expression("  a + b");
  CHECK(r.expr != nullptr);
  CHECK_EQ(r.expr->span.offset, 2u);
  CHECK_EQ(r.expr->span.length, 5u);
  CHECK_EQ(r.expr->span.col, 3u);

  ParseExprResult app = parse_expression("f (x + 1)");
  CHECK_EQ(app.expr->span.length, 9u);
  const auto& args = std::get<ast::EApply>(app.expr->node).args;
  CHECK_EQ(args[0]->span.offset, 3u);  // the inner expression, without the parentheses
  CHECK_EQ(args[0]->span.length, 5u);
}

TEST(item_spans) {
  ParseResult r = parse("let a = 1;;\nlet b = 22;;");
  CHECK_EQ(r.program.items.size(), size_t{2});
  CHECK_EQ(r.program.items[1].span.line, 2u);
  CHECK_EQ(r.program.items[1].span.col, 1u);
  CHECK_EQ(r.program.items[1].span.length, 10u);
}

// ---------- Errors ----------

TEST(error_messages_name_what_was_expected) {
  CHECK(contains(e("let x = 1"), "expected 'in'"));
  CHECK(contains(e("if a then b else"), "expected an expression, but found end of input"));
  CHECK(contains(e("fn -> 1"), "expected a parameter after 'fn'"));
  CHECK(contains(e("match x with | -> 1"), "expected a pattern"));
  CHECK(contains(e("p.Name"), "field name"));
  CHECK(contains(e("{ }"), "expected a field"));
  CHECK(contains(e("1 + 2 )"), "expected the end of the expression"));
}

TEST(error_hint_for_equals_in_condition) {
  CHECK(contains(e("if x = 1 then 2 else 3"), "use '=='"));
}

TEST(error_names_the_line_of_the_open_bracket) {
  CHECK(contains(e("(1 +\n 2"), "to close the bracket on line 1"));
  CHECK(contains(e("[1, 2"), "to close the bracket on line 1"));
  CHECK(contains(e("{ a = 1"), "to close the bracket"));
  CHECK(contains(e("f (g (x)"), "to close the bracket"));
}

TEST(item_errors) {
  CHECK(contains(prog("let x = ;;"), "expected an expression, but found ';;'"));
  CHECK(contains(prog("let x 5;;"), "expected a parameter"));
  CHECK(contains(prog("type Foo = A;;"), "type names start with a lowercase letter"));
  CHECK(contains(prog("type foo = a;;"), "constructor name"));
  CHECK(contains(prog("import list;;"), "module names start with a capital letter"));
  CHECK(contains(prog("let mut f x = x;;"), "a function cannot be 'mut'"));
  CHECK(contains(prog("let a = 1 let b = 2;;"), "expected ';;' at the end of the item"));
}

TEST(error_position_points_at_the_bad_token) {
  ParseResult r = parse("let x = ;;");
  CHECK_EQ(r.diagnostics.size(), size_t{1});
  CHECK_EQ(r.diagnostics[0].span.line, 1u);
  CHECK_EQ(r.diagnostics[0].span.col, 9u);
}

TEST(parser_recovers_at_the_next_item) {
  ParseResult r = parse("let x = ;; let y = 2;;");
  CHECK_EQ(r.diagnostics.size(), size_t{1});
  CHECK_EQ(ast::dump(r.program), "(def y () 2)\n");
}

TEST(parser_reports_one_error_for_each_bad_item) {
  CHECK_EQ(errors("let a = ;; let b = ;; let c = ;;").size(), size_t{3});
  CHECK_EQ(errors("let a = (1;; let b = 2;; let c = [;;").size(), size_t{2});
}

TEST(lexer_errors_are_not_reported_twice) {
  std::vector<std::string> errs = errors("let x = 12abc;;");
  CHECK_EQ(errs.size(), size_t{1});
  CHECK(contains(errs[0], "invalid numeric literal"));
}

TEST(diagnostics_are_in_source_order) {
  ParseResult r = parse("let a = ;;\nlet b = 12abc;;\nlet c = ;;");
  CHECK_EQ(r.diagnostics.size(), size_t{3});
  for (size_t i = 1; i < r.diagnostics.size(); ++i)
    CHECK(r.diagnostics[i - 1].span.offset < r.diagnostics[i].span.offset);
}

// ---------- Safety limits (scripts can come from untrusted sources) ----------

TEST(deep_nesting_gives_an_error_and_does_not_crash) {
  CHECK(contains(e(repeat("(", 100000) + "1" + repeat(")", 100000)), "nested too deeply"));
  CHECK(contains(e(repeat("[", 100000)), "nested too deeply"));
  CHECK(contains(e(repeat("-", 100000) + "1"), "nested too deeply"));
  CHECK(contains(e(repeat("a :: ", 100000) + "a"), "nested too deeply"));
  CHECK(contains(e(repeat("!", 100000) + "x"), "nested too deeply"));
  CHECK(contains(e(repeat("if a then ", 100000) + "b"), "nested too deeply"));
}

TEST(deep_types_and_patterns_give_an_error) {
  CHECK(contains(prog("let x : " + repeat("(", 100000) + "int;;"), "nested too deeply"));
  CHECK(contains(e("match v with | " + repeat("(", 100000) + "a -> 0"), "nested too deeply"));
  CHECK(contains(e("match v with | " + repeat("a :: ", 100000) + "b -> 0"), "nested too deeply"));
}

TEST(long_operator_chains_give_an_error) {
  CHECK(contains(e(repeat("a + ", 5000) + "a"), "too many levels"));
  CHECK(contains(e("p" + repeat(".a", 5000)), "too many levels"));
  CHECK(contains(ty(repeat("int ", 1) + repeat("list ", 5000)), "too many levels"));
}

TEST(nested_chains_add_up_and_give_an_error) {
  // Each level adds 100 to the height of the tree. The tree must not grow without limit.
  std::string s = "a";
  for (int i = 0; i < 60; ++i) s = "(" + s + repeat(" + a", 100) + ")";
  CHECK(contains(e(s), "too many levels"));
  std::string f = "a";
  for (int i = 0; i < 60; ++i) f = "(" + f + ")" + repeat(".b", 100);
  CHECK(contains(e(f), "too many levels"));
}

TEST(trees_are_never_taller_than_the_limit) {
  ParseExprResult r = parse_expression(repeat("a + ", 200) + "a");
  CHECK(r.expr != nullptr);
  CHECK(r.expr->height <= kMaxTreeHeight);
  CHECK_EQ(r.expr->height, 201u);  // 200 additions and the leftmost name
  CHECK_EQ(parse_expression("a").expr->height, 1u);
  CHECK_EQ(parse_expression("f a b").expr->height, 2u);
  CHECK_EQ(parse_expression("f (g (h x))").expr->height, 4u);
}

TEST(reasonable_nesting_is_accepted) {
  CHECK_EQ(errors("let x = " + repeat("let a = 1 in ", 60) + "a;;").size(), size_t{0});
  CHECK_EQ(errors("let x = " + repeat("(", 60) + "1" + repeat(")", 60) + ";;").size(), size_t{0});
  CHECK_EQ(errors("let x = " + repeat("a + ", 200) + "a;;").size(), size_t{0});
}

TEST(very_long_sequences_are_flat_and_accepted) {
  ParseExprResult r = parse_expression(repeat("a; ", 100000) + "a");
  CHECK(r.expr != nullptr);
  CHECK_EQ(std::get<ast::ESeq>(r.expr->node).exprs.size(), size_t{100001});
}

TEST(long_lists_and_applications_are_accepted) {
  CHECK_EQ(errors("let x = [" + repeat("1, ", 100000) + "1];;").size(), size_t{0});
  CHECK_EQ(errors("let x = f " + repeat("a ", 100000) + ";;").size(), size_t{0});
}

// ---------- Full program ----------

TEST(example_program) {
  const char* program = R"ml(
import List;;

type shape =
  | Circle of float
  | Rect of float * float;;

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
List.iter (fn s -> total := total + area s) shapes;;
print "Total area: ${total}";;

let result =
  [1, 2, 3, 4, 5]
  |> List.filter (fn x -> x mod 2 == 0)
  |> List.map (fn x -> x * 10);;

let big = lazy (List.sum (List.range 1 1000000));;
if result <> [] then print "Sum: ${force big}";;
)ml";
  ParseResult r = parse(program);
  CHECK(r.diagnostics.empty());
  CHECK_EQ(r.program.items.size(), size_t{11});
  std::string text = ast::dump(r.program);
  CHECK(contains(text, "(def rec area (s:shape) :float (match s ((Circle r) (* (* 3.14 r) r))"));
  CHECK(contains(text,
                 "(def result () (app List.map (fn (x) (* x 10)) "
                 "(app List.filter (fn (x) (== (mod x 2) 0)) (list 1 2 3 4 5))))"));
  CHECK(contains(text, "(def big () (lazy (app List.sum (app List.range 1 1000000))))"));
}

int main() { return harness::run_all(); }
