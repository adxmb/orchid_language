// Interpreter tests. Each test runs a small program and checks the output, the value, or the error.

#include <cmath>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "orchid/interpreter.hpp"
#include "test_harness.hpp"

using namespace orchid;
using harness::show;

// ---------- Helpers ----------

namespace {

struct Outcome {
  std::string output;  // what the program printed
  std::string value;   // the value of the last expression, as text
  std::string error;   // the first error (syntax, name, or runtime), or ""
  std::vector<StackFrame> trace;
  Span error_span;
  bool ok = true;
};

Outcome run(const std::string& source) {
  Interpreter interp;
  Outcome o;
  interp.set_output([&](std::string_view text) { o.output += text; });
  RunResult r = interp.run(source);
  o.ok = r.ok();
  for (const Diagnostic& d : r.diagnostics) {
    if (d.severity == Severity::Error && o.error.empty()) o.error = d.message;
  }
  if (r.error) {
    o.error = r.error->message;
    o.trace = r.error->trace;
    o.error_span = r.error->span;
  }
  o.value = show_value(r.value);
  return o;
}

// The value of an expression, as text. Or "ERROR: message".
std::string ev(const std::string& expr) {
  Outcome o = run(expr + ";;");
  return o.error.empty() ? o.value : "ERROR: " + o.error;
}

// What a program prints, or "ERROR: message".
std::string out(const std::string& source) {
  Outcome o = run(source);
  return o.error.empty() ? o.output : "ERROR: " + o.error;
}

bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

}  // namespace

// ---------- Numbers ----------

TEST(arithmetic) {
  CHECK_EQ(ev("1 + 2 * 3"), "7");
  CHECK_EQ(ev("10 - 4 - 3"), "3");
  CHECK_EQ(ev("7 / 2"), "3");
  CHECK_EQ(ev("-7 / 2"), "-3");
  CHECK_EQ(ev("7 mod 3"), "1");
  CHECK_EQ(ev("-7 mod 3"), "-1");
  CHECK_EQ(ev("-(2 + 3)"), "-5");
  CHECK_EQ(ev("1_000 * 1_000"), "1000000");
}

TEST(floats_and_mixed_numbers) {
  CHECK_EQ(ev("1.5 + 2.25"), "3.75");
  CHECK_EQ(ev("1 + 2.5"), "3.5");
  CHECK_EQ(ev("7.0 / 2"), "3.5");
  CHECK_EQ(ev("7 / 2.0"), "3.5");
  CHECK_EQ(ev("2.0 * 3"), "6.0");
  CHECK_EQ(ev("-1.5"), "-1.5");
  CHECK_EQ(ev("1.0 / 0.0"), "inf");
}

TEST(integer_overflow_is_an_error) {
  CHECK(contains(ev("9223372036854775807 + 1"), "integer overflow"));
  CHECK(contains(ev("-9223372036854775807 - 2"), "integer overflow"));
  CHECK(contains(ev("4611686018427387904 * 2"), "integer overflow"));
  CHECK(contains(ev("(-9223372036854775807 - 1) / -1"), "integer overflow"));
  CHECK(contains(ev("-(-9223372036854775807 - 1)"), "integer overflow"));
  CHECK_EQ(ev("9223372036854775807 + 0"), "9223372036854775807");
  CHECK_EQ(ev("(-9223372036854775807 - 1) mod -1"), "0");
}

TEST(division_by_zero_is_an_error) {
  CHECK(contains(ev("1 / 0"), "division by zero"));
  CHECK(contains(ev("1 mod 0"), "division by zero"));
}

TEST(wrong_types_for_arithmetic_give_an_error) {
  CHECK(contains(ev("1 + \"a\""), "cannot use '+' with int 1 and string \"a\""));
  CHECK(contains(ev("\"a\" + \"b\""), "to join strings, use '^'"));
  CHECK(contains(ev("1.5 mod 2"), "'mod' needs two ints"));
  CHECK(contains(ev("-\"a\""), "cannot negate"));
}

// ---------- Comparison and logic ----------

TEST(comparison) {
  CHECK_EQ(ev("1 < 2"), "true");
  CHECK_EQ(ev("2 <= 2"), "true");
  CHECK_EQ(ev("3 > 4"), "false");
  CHECK_EQ(ev("1.5 >= 1"), "true");
  CHECK_EQ(ev("\"apple\" < \"banana\""), "true");
  CHECK(contains(ev("1 < \"a\""), "cannot compare int 1 and string \"a\" with '<'"));
}

TEST(equality_is_structural) {
  CHECK_EQ(ev("1 == 1"), "true");
  CHECK_EQ(ev("1 == 1.0"), "true");
  CHECK_EQ(ev("1 <> 2"), "true");
  CHECK_EQ(ev("\"a\" == \"a\""), "true");
  CHECK_EQ(ev("[1, 2] == [1, 2]"), "true");
  CHECK_EQ(ev("[1, 2] == [1, 3]"), "false");
  CHECK_EQ(ev("[1] == [1, 2]"), "false");
  CHECK_EQ(ev("(1, \"a\") <> (1, \"b\")"), "true");
  CHECK_EQ(ev("Some 1 == Some 1"), "true");
  CHECK_EQ(ev("Some 1 == None"), "false");
  CHECK_EQ(ev("{ a = 1, b = 2 } == { b = 2, a = 1 }"), "true");
  CHECK_EQ(ev("() == ()"), "true");
  CHECK_EQ(ev("ref 1 == ref 1"), "true");
}

TEST(functions_cannot_be_compared) {
  CHECK(contains(ev("(fn x -> x) == (fn x -> x)"), "functions and lazy values cannot be compared"));
  CHECK(contains(ev("[print] == [print]"), "cannot be compared"));
}

TEST(logic_operators_short_circuit) {
  CHECK_EQ(ev("true && false"), "false");
  CHECK_EQ(ev("false || true"), "true");
  CHECK_EQ(ev("not true"), "false");
  CHECK_EQ(ev("false && (1 / 0 == 0)"), "false");  // the right side does not run
  CHECK_EQ(ev("true || (1 / 0 == 0)"), "true");
  CHECK(contains(ev("1 && true"), "'&&' needs a bool"));
  CHECK(contains(ev("true && 1"), "'&&' needs a bool"));
  CHECK(contains(ev("not 1"), "'not' needs a bool"));
}

// ---------- Strings ----------

TEST(strings) {
  CHECK_EQ(ev("\"a\" ^ \"b\""), "\"ab\"");
  CHECK_EQ(ev("\"x = ${1 + 2}\""), "\"x = 3\"");
  CHECK_EQ(ev("\"${\"in\"} ${1.5} ${true} ${[1, 2]} ${(1, \"a\")}\""),
           "\"in 1.5 true [1, 2] (1, \\\"a\\\")\"");
  CHECK_EQ(ev("\"a${\"b${1}\"}c\""), "\"ab1c\"");
  CHECK(contains(ev("\"a\" ^ 1"), "to join other values, use"));
}

// ---------- Binding, functions, closures ----------

TEST(let_if_and_sequences) {
  CHECK_EQ(ev("let x = 2 in let y = 3 in x * y"), "6");
  CHECK_EQ(ev("let x = 1 in let x = x + 1 in x"), "2");
  CHECK_EQ(ev("if 1 < 2 then \"yes\" else \"no\""), "\"yes\"");
  CHECK_EQ(ev("if false then 1"), "()");
  CHECK_EQ(ev("1; 2; 3"), "3");
  CHECK(contains(ev("if 1 then 2 else 3"), "'if' needs a bool"));
}

TEST(functions_and_partial_application) {
  CHECK_EQ(ev("let add x y = x + y in add 1 2"), "3");
  CHECK_EQ(ev("let add x y = x + y in let inc = add 1 in inc 5"), "6");
  CHECK_EQ(ev("let add x y z = x + y + z in add 1 2 3"), "6");
  CHECK_EQ(ev("let add x y z = x + y + z in (add 1) 2 3"), "6");
  CHECK_EQ(ev("let add x y z = x + y + z in (add 1 2) 3"), "6");
  CHECK_EQ(ev("let f x = fn y -> x + y in f 1 2"), "3");  // more arguments than parameters
  CHECK_EQ(ev("(fn x y -> x * y) 3 4"), "12");
  CHECK_EQ(ev("let f () = 7 in f ()"), "7");
  CHECK(contains(ev("1 2"), "cannot call int 1; it is not a function"));
  CHECK(contains(ev("let f x = x in f 1 2"), "cannot call int 1"));
}

TEST(closures_capture_variables) {
  CHECK_EQ(ev("let make n = fn x -> x + n in let add5 = make 5 in add5 1"), "6");
  CHECK_EQ(out("let counter () = let c = ref 0 in fn () -> (c := !c + 1; !c);;\n"
               "let a = counter ();; let b = counter ();;\n"
               "print (a ());; print (a ());; print (b ());; print (a ());;"),
           "1\n2\n1\n3\n");
}

TEST(pipe_and_compose) {
  CHECK_EQ(ev("[1, 2, 3] |> List.map (fn x -> x * 2)"), "[2, 4, 6]");
  CHECK_EQ(ev("let inc x = x + 1 in let dbl x = x * 2 in (inc >> dbl) 5"), "12");
  CHECK_EQ(ev("3 |> (fn x -> x + 1) |> (fn x -> x * 10)"), "40");
}

// ---------- Recursion ----------

TEST(recursion) {
  CHECK_EQ(out("let fact n = if n <= 1 then 1 else n * fact (n - 1);; print (fact 10);;"),
           "3628800\n");
  CHECK_EQ(out("let fib n = if n < 2 then n else fib (n - 1) + fib (n - 2);; print (fib 15);;"),
           "610\n");
  CHECK_EQ(ev("let g n = if n == 0 then 0 else n + g (n - 1) in g 10"), "55");
  CHECK_EQ(ev("let g = fn n -> if n == 0 then 0 else n + g (n - 1) in g 10"), "55");
}

TEST(top_level_functions_can_call_each_other_in_any_order) {
  CHECK_EQ(out("let even n = if n == 0 then true else odd (n - 1);;\n"
               "let odd n = if n == 0 then false else even (n - 1);;\n"
               "print (even 10);; print (odd 7);;"),
           "true\ntrue\n");
  CHECK_EQ(out("print (twice 5);;\nlet twice x = x * 2;;"), "10\n");
}

TEST(tail_calls_do_not_use_stack) {
  CHECK_EQ(out("let loop n acc = if n == 0 then acc else loop (n - 1) (acc + n);;\n"
               "print (loop 200000 0);;"),
           "20000100000\n");
  CHECK_EQ(out("let even n = if n == 0 then true else odd (n - 1);;\n"
               "let odd n = if n == 0 then false else even (n - 1);;\n"
               "print (even 200001);;"),
           "false\n");
  CHECK_EQ(out("let count n = match n with | 0 -> \"done\" | _ -> count (n - 1);; print (count "
               "200000);;"),
           "done\n");
  CHECK_EQ(out("let go n = if n == 0 then \"ok\" else go (n - 1);; print (go 100000);;"), "ok\n");
  CHECK_EQ(out("let f n = if n == 0 then 0 else (ignore n; f (n - 1));; print (f 100000);;"),
           "0\n");
}

TEST(deep_recursion_gives_an_error_and_does_not_crash) {
  std::string e = ev("let f n = if n == 0 then 0 else 1 + f (n - 1) in f 100000000");
  CHECK(contains(e, "nested too deeply"));
  CHECK(contains(e, "tail call"));
  // Deep recursion through a built-in function that calls back.
  CHECK(contains(out("let f x = List.map f [x];; f 1;;"), "nested too deeply"));
  // A smaller budget stops sooner.
  Interpreter interp;
  interp.limits().max_stack_bytes = 64 * 1024;
  RunResult r = interp.run("let f n = if n == 0 then 0 else 1 + f (n - 1);; f 100000;;");
  CHECK(r.error.has_value());
  CHECK(r.error.has_value() && contains(r.error->message, "64 KB"));
  // And the interpreter works after the error. (Debug and sanitizer builds use a lot of stack
  // for each call, so give this run a larger budget.)
  interp.limits().max_stack_bytes = 4 * 1024 * 1024;
  RunResult r2 = interp.run("f 10;;");
  CHECK(r2.ok());
  CHECK_EQ(show_value(r2.value), "10");
}

// ---------- Pattern matching ----------

TEST(match_literals_and_variables) {
  CHECK_EQ(ev("match 2 with | 1 -> \"one\" | 2 -> \"two\" | _ -> \"many\""), "\"two\"");
  CHECK_EQ(ev("match 9 with | 1 -> \"one\" | n -> \"n=${n}\""), "\"n=9\"");
  CHECK_EQ(ev("match \"b\" with | \"a\" -> 1 | \"b\" -> 2 | _ -> 3"), "2");
  CHECK_EQ(ev("match true with | false -> 0 | true -> 1"), "1");
  CHECK_EQ(ev("match -1 with | -1 -> \"neg\" | _ -> \"other\""), "\"neg\"");
  CHECK_EQ(ev("match 2.5 with | 2.5 -> \"yes\" | _ -> \"no\""), "\"yes\"");
  CHECK_EQ(ev("match () with | () -> 1"), "1");
}

TEST(match_lists) {
  std::string f =
      "let describe xs = match xs with | [] -> \"empty\" | [a] -> \"one ${a}\""
      " | [a, b] -> \"two\" | x :: y :: rest -> \"many\" in ";
  CHECK_EQ(ev(f + "describe []"), "\"empty\"");
  CHECK_EQ(ev(f + "describe [7]"), "\"one 7\"");
  CHECK_EQ(ev(f + "describe [1, 2]"), "\"two\"");
  CHECK_EQ(ev(f + "describe [1, 2, 3, 4]"), "\"many\"");
  CHECK_EQ(
      ev("let sum xs = match xs with | [] -> 0 | x :: rest -> x + sum rest in sum [1, 2, 3, 4]"),
      "10");
}

TEST(match_constructors_tuples_and_records) {
  CHECK_EQ(ev("match Some 5 with | Some x -> x | None -> 0"), "5");
  CHECK_EQ(ev("match None with | Some x -> x | None -> 0"), "0");
  CHECK_EQ(ev("match Some (Some 3) with | Some (Some n) -> n | _ -> 0"), "3");
  CHECK_EQ(ev("match (1, \"a\") with | (n, s) -> s ^ \"!\""), "\"a!\"");
  CHECK_EQ(ev("match (1, 2) with | (1, y) -> y | _ -> 0"), "2");
  CHECK_EQ(ev("match { name = \"Ana\", age = 30 } with | { name, age = a } -> name ^ \"/${a}\""),
           "\"Ana/30\"");
  CHECK_EQ(ev("match { name = \"Ana\" } with | { age } -> age | _ -> 0"), "0");
  CHECK_EQ(ev("match Ok 1 with | Ok n -> n | Error e -> 0"), "1");
}

TEST(match_guards_and_scope) {
  CHECK_EQ(ev("match 5 with | n when n > 10 -> \"big\" | n when n > 3 -> \"mid\" | _ -> \"small\""),
           "\"mid\"");
  CHECK_EQ(ev("let x = 100 in match 1 with | x -> x"),
           "1");  // the pattern variable hides the outer x
  CHECK(contains(ev("match 1 with | n when 5 -> n | _ -> 0"), "a 'when' guard needs a bool"));
}

TEST(no_matching_pattern_is_an_error) {
  CHECK(contains(ev("match 3 with | 1 -> 0 | 2 -> 0"), "no pattern matches the value 3"));
  CHECK(contains(ev("match [1, 2] with | [] -> 0"), "no pattern matches the value [1, 2]"));
  CHECK(
      contains(ev("match Some \"x\" with | None -> 0"), "no pattern matches the value Some \"x\""));
}

// ---------- Records, tuples, constructors ----------

TEST(records) {
  CHECK_EQ(ev("{ name = \"Ana\", age = 30 }"), "{ name = \"Ana\", age = 30 }");
  CHECK_EQ(ev("let p = { name = \"Ana\", age = 30 } in p.name"), "\"Ana\"");
  CHECK_EQ(ev("let p = { a = 1, b = 2 } in { p with b = 3 }"), "{ a = 1, b = 3 }");
  CHECK_EQ(ev("let p = { a = { b = 5 } } in p.a.b"), "5");
  CHECK(contains(ev("{ a = 1 }.b"), "the record has no field 'b'"));
  CHECK(contains(ev("let p = { a = 1 } in { p with z = 2 }"), "the record has no field 'z'"));
  CHECK(contains(ev("(1).a"), "cannot read the field 'a' of int 1"));
  CHECK(contains(ev("{ 1 with a = 2 }"), "'with' needs a record"));
}

TEST(tuples_and_unit) {
  CHECK_EQ(ev("(1, \"a\", true)"), "(1, \"a\", true)");
  CHECK_EQ(ev("fst (1, 2)"), "1");
  CHECK_EQ(ev("snd (1, 2)"), "2");
  CHECK(contains(ev("fst 1"), "fst needs a pair"));
  CHECK_EQ(ev("()"), "()");
}

TEST(constructors) {
  CHECK_EQ(ev("Some 1"), "Some 1");
  CHECK_EQ(ev("Some (Some 1)"), "Some (Some 1)");
  CHECK_EQ(ev("Some (-1)"), "Some (-1)");
  CHECK_EQ(ev("Some (1, 2)"), "Some (1, 2)");
  CHECK_EQ(ev("[Some 1, None]"), "[Some 1, None]");
  CHECK_EQ(ev("List.map Some [1, 2]"), "[Some 1, Some 2]");  // a constructor is a function
  CHECK_EQ(out("type shape = Circle of float | Rect of float * float | Dot;;\n"
               "print (Circle 1.5);; print (Rect (1.0, 2.0));; print Dot;;"),
           "Circle 1.5\nRect (1.0, 2.0)\nDot\n");
}

// ---------- Lists and the standard library ----------

TEST(list_operators) {
  CHECK_EQ(ev("1 :: [2, 3]"), "[1, 2, 3]");
  CHECK_EQ(ev("1 :: 2 :: []"), "[1, 2]");
  CHECK_EQ(ev("[1, 2] @ [3]"), "[1, 2, 3]");
  CHECK_EQ(ev("[] @ []"), "[]");
  CHECK(contains(ev("1 :: 2"), "the right side of '::' must be a list"));
  CHECK(contains(ev("[1] @ 2"), "'@' needs two lists"));
}

TEST(list_module) {
  CHECK_EQ(ev("List.map (fn x -> x * x) [1, 2, 3]"), "[1, 4, 9]");
  CHECK_EQ(ev("List.filter (fn x -> x > 1) [1, 2, 3]"), "[2, 3]");
  CHECK_EQ(ev("List.fold (fn acc x -> acc - x) 10 [1, 2, 3]"), "4");
  CHECK_EQ(ev("List.sum [1, 2, 3]"), "6");
  CHECK_EQ(ev("List.sum [1, 2.5]"), "3.5");
  CHECK_EQ(ev("List.sum []"), "0");
  CHECK_EQ(ev("List.range 1 5"), "[1, 2, 3, 4]");
  CHECK_EQ(ev("List.range 5 1"), "[]");
  CHECK_EQ(ev("List.length [1, 2, 3]"), "3");
  CHECK_EQ(ev("List.rev [1, 2, 3]"), "[3, 2, 1]");
  CHECK_EQ(ev("List.head [4, 5]"), "4");
  CHECK_EQ(ev("List.tail [4, 5]"), "[5]");
  CHECK_EQ(ev("List.append [1] [2]"), "[1, 2]");
  CHECK_EQ(out("List.iter print [1, 2];;"), "1\n2\n");
  CHECK_EQ(ev("List.map (List.map (fn x -> x + 1)) [[1], [2, 3]]"),
           "[[2], [3, 4]]");  // partial application
}

TEST(list_module_errors) {
  CHECK(contains(ev("List.head []"), "List.head needs a list that is not empty"));
  CHECK(contains(ev("List.tail []"), "not empty"));
  CHECK(contains(ev("List.map (fn x -> x) 1"), "List.map needs a list, but got int 1"));
  CHECK(contains(ev("List.filter (fn x -> 1) [1]"), "the function must return a bool"));
  CHECK(contains(ev("List.sum [1, \"a\"]"), "List.sum needs numbers"));
  CHECK(contains(ev("List.sum [9223372036854775807, 1]"), "integer overflow in List.sum"));
  CHECK(contains(ev("List.range 0 1000000000"), "more than 10000000 items"));
  CHECK(contains(ev("List.range (-9223372036854775807) 9223372036854775807"), "more than"));
  CHECK(contains(ev("List.range (-5) 9223372036854775807"), "more than"));
  CHECK(contains(ev("List.map (fn x -> 1 / 0) [1]"),
                 "division by zero"));  // an error inside the callback
}

TEST(string_module) {
  CHECK_EQ(ev("String.length \"hello\""), "5");
  CHECK_EQ(ev("String.length \"h\\u{e9}llo\""), "5");  // code points, not bytes
  CHECK_EQ(ev("String.upper \"abc1\""), "\"ABC1\"");
  CHECK_EQ(ev("String.lower \"ABC1\""), "\"abc1\"");
  CHECK_EQ(ev("String.split \"a,b,,c\" \",\""), "[\"a\", \"b\", \"\", \"c\"]");
  CHECK_EQ(ev("String.split \"abc\" \",\""), "[\"abc\"]");
  CHECK_EQ(ev("String.join \", \" [\"a\", \"b\"]"), "\"a, b\"");
  CHECK_EQ(ev("String.join \",\" []"), "\"\"");
  CHECK_EQ(ev("String.contains \"hello\" \"ell\""), "true");
  CHECK_EQ(ev("String.contains \"hello\" \"xyz\""), "false");
  CHECK_EQ(ev("String.trim \"  hi \\n\""), "\"hi\"");
  CHECK(contains(ev("String.length 1"), "String.length needs a string"));
  CHECK(contains(ev("String.split \"a\" \"\""), "separator that is not empty"));
  CHECK(contains(ev("String.join \",\" [1]"), "String.join needs a string"));
}

// ---------- State: refs, mutable variables, lazy ----------

TEST(refs_and_mutable_variables) {
  CHECK_EQ(ev("let c = ref 0 in c := 5; !c"), "5");
  CHECK_EQ(ev("let mut n = 1 in n := n + 1; n := n * 10; n"), "20");
  CHECK_EQ(
      out("let mut total = 0;; let add x = total := total + x;;\nadd 1;; add 2;; print total;;"),
      "3\n");
  CHECK_EQ(ev("let r = { v = ref 1 } in r.v := 9; !r.v"), "9");
  CHECK_EQ(ev("ref 5"), "ref 5");
  // A closure sees later changes of a mutable variable.
  CHECK_EQ(ev("let mut n = 1 in let get = fn () -> n in n := 2; get ()"), "2");
}

TEST(assignment_errors) {
  CHECK(contains(ev("let x = 1 in x := 2"), "cannot assign to 'x', because it is int 1"));
  CHECK(contains(ev("let n = 1 in !n"), "'!' needs a ref"));
  CHECK(contains(ev("let r = { v = 1 } in r.v := 2"), "not a ref"));
}

TEST(lazy_values) {
  CHECK_EQ(out("let t = lazy (print \"computing\"; 42);; print \"before\";;\n"
               "print (force t);; print (force t);;"),
           "before\ncomputing\n42\n42\n");
  CHECK_EQ(out("let t = lazy (print \"never\"; 1);; print \"done\";;"), "done\n");
  CHECK(contains(ev("force 1"), "force needs a lazy value"));
  {
    // A lazy value that needs itself. This makes a reference cycle (the ref holds the lazy
    // value, and the lazy value holds the ref). Reference counting cannot free a cycle,
    // so the test breaks it before the interpreter is destroyed.
    Interpreter interp;
    RunResult r = interp.run("let r = ref ();; let l = lazy (force !r);; r := l;; force l;;");
    CHECK(r.error.has_value());
    CHECK(r.error.has_value() && contains(r.error->message, "needs its own value"));
    CHECK(interp.run("r := ();;").ok());
  }
  // An error inside a lazy value leaves it unforced, and the next force fails again.
  CHECK_EQ(out("let t = lazy (1 / 0);; print \"x\";;"), "x\n");
  CHECK(contains(out("let t = lazy (1 / 0);; force t;;"), "division by zero"));
}

// ---------- Output ----------

TEST(print_formats) {
  CHECK_EQ(out("print 1;; print 2.5;; print \"text\";; print true;; print ();;"),
           "1\n2.5\ntext\ntrue\n()\n");
  CHECK_EQ(out("print [\"a\", \"b\"];; print (1, \"x\");;"), "[\"a\", \"b\"]\n(1, \"x\")\n");
  CHECK_EQ(out("print print;; print (fn x -> x);;"), "<builtin print>\n<fun <fn>>\n");
}

TEST(float_formatting) {
  CHECK_EQ(format_float(3.0), "3.0");
  CHECK_EQ(format_float(0.1), "0.1");
  CHECK_EQ(format_float(-2.5), "-2.5");
  CHECK_EQ(format_float(123456789.0), "123456789.0");
  CHECK_EQ(format_float(1e100), "1e+100");
  CHECK_EQ(format_float(1.0 / 3.0), "0.3333333333333333");
  CHECK_EQ(format_float(std::nan("")), "nan");
  CHECK_EQ(format_float(-INFINITY), "-inf");
  CHECK_EQ(format_float(0.0), "0.0");
  CHECK_EQ(format_float(-0.0), "-0.0");
}

TEST(whole_floats_with_trailing_zeros_print_in_full) {
  // These printed as "1e+01", "1e+02", and so on before.
  CHECK_EQ(format_float(10.0), "10.0");
  CHECK_EQ(format_float(100.0), "100.0");
  CHECK_EQ(format_float(1000.0), "1000.0");
  CHECK_EQ(format_float(120.0), "120.0");
  CHECK_EQ(format_float(-10.0), "-10.0");
  CHECK_EQ(format_float(1e15), "1000000000000000.0");
  CHECK_EQ(format_float(1.5e10), "15000000000.0");
  CHECK_EQ(format_float(1e20), "100000000000000000000.0");
  CHECK_EQ(format_float(12.5), "12.5");
  CHECK_EQ(format_float(1234.5678), "1234.5678");
  CHECK_EQ(out("print 10.0;; print 100.0;; print (2.5 * 4.0);;"), "10.0\n100.0\n10.0\n");
}

TEST(small_and_large_floats_change_to_an_exponent) {
  CHECK_EQ(format_float(1e21), "1e+21");
  CHECK_EQ(format_float(-1.5e22), "-1.5e+22");
  CHECK_EQ(format_float(0.5), "0.5");
  CHECK_EQ(format_float(0.001), "0.001");
  CHECK_EQ(format_float(0.000001), "0.000001");
  CHECK_EQ(format_float(0.00001234), "0.00001234");
  CHECK_EQ(format_float(1e-7), "1e-07");
  CHECK_EQ(format_float(1.5e-7), "1.5e-07");
  CHECK_EQ(format_float(-2e-10), "-2e-10");
  CHECK_EQ(format_float(5e-324), "5e-324");
  CHECK_EQ(format_float(1.7976931348623157e308), "1.7976931348623157e+308");
}

TEST(float_text_always_reads_back_as_the_same_value) {
  const double samples[] = {0.1,
                            0.2,
                            0.3,
                            1.0 / 3.0,
                            2.0 / 3.0,
                            1e-5,
                            123.456,
                            1e21,
                            9.99e20,
                            1e-6,
                            9.9e-7,
                            4.35,
                            1e22,
                            1e23,
                            2.5e-8,
                            6.02e23,
                            299792458.0,
                            1.0000000000000002,
                            0.30000000000000004};
  for (double d : samples) {
    for (double sign : {1.0, -1.0}) {
      std::string text = format_float(sign * d);
      CHECK_EQ(std::strtod(text.c_str(), nullptr), sign * d);
      // The text must look like a float: a point or an exponent.
      CHECK(text.find_first_of(".e") != std::string::npos);
    }
  }
  // A sweep of whole numbers and their tenths.
  for (int i = 1; i <= 2000; ++i) {
    double whole = static_cast<double>(i);
    CHECK_EQ(std::strtod(format_float(whole).c_str(), nullptr), whole);
    CHECK_EQ(std::strtod(format_float(whole / 10.0).c_str(), nullptr), whole / 10.0);
    CHECK_EQ(std::strtod(format_float(whole * 1000.0).c_str(), nullptr), whole * 1000.0);
  }
}

TEST(strings_are_shown_with_escapes) {
  CHECK_EQ(show_value(Value::string("a\"b\\c\nd\te$")), "\"a\\\"b\\\\c\\nd\\te$\"");
  CHECK_EQ(show_value(Value::string("${x}")), "\"\\${x}\"");
}

// ---------- Errors: positions and stack traces ----------

TEST(runtime_error_points_at_the_code) {
  Outcome o = run("let x = 1;;\nlet y = 10 / (x - 1);;");
  CHECK(contains(o.error, "division by zero"));
  CHECK_EQ(o.error_span.line, 2u);
  CHECK_EQ(o.error_span.col, 9u);
}

TEST(stack_trace_names_the_functions) {
  Outcome o = run(
      "let inner x = x / 0;;\nlet outer x = inner x + 1;;\nlet main () = outer 5 + 0;;\nmain ();;");
  CHECK(contains(o.error, "division by zero"));
  CHECK_EQ(o.trace.size(), size_t{3});
  CHECK_EQ(o.trace[0].function, "inner");
  CHECK_EQ(o.trace[0].call_site.line, 2u);
  CHECK_EQ(o.trace[1].function, "outer");
  CHECK_EQ(o.trace[1].call_site.line, 3u);
  CHECK_EQ(o.trace[2].function, "main");
  CHECK_EQ(o.trace[2].call_site.line, 4u);
}

TEST(stack_trace_of_an_anonymous_function_and_a_builtin) {
  Outcome o = run("let f xs = List.map (fn x -> 1 / x) xs;;\nf [1, 0];;");
  CHECK(contains(o.error, "division by zero"));
  CHECK(o.trace.size() >= 2);
  CHECK_EQ(o.trace[0].function, "<fn>");
  CHECK_EQ(o.trace.back().function, "f");
}

TEST(errors_in_builtins_point_at_the_call) {
  Outcome o = run("let xs = [1];;\nlet y = List.head (List.tail xs);;");
  CHECK(contains(o.error, "List.head needs a list that is not empty"));
  CHECK_EQ(o.error_span.line, 2u);
}

TEST(failwith_stops_the_program) {
  Outcome o = run("print \"a\";; failwith \"stop here\";; print \"b\";;");
  CHECK_EQ(o.error, "stop here");
  CHECK_EQ(o.output, "a\n");
}

TEST(print_runtime_error_writes_the_trace) {
  std::string source = "let f x = x / 0;;\nf 1;;";
  Interpreter interp;
  RunResult r = interp.run(source);
  CHECK(r.error.has_value());
  std::ostringstream text;
  print_runtime_error(text, "main.orch", source, *r.error);
  std::string s = text.str();
  CHECK(contains(s, "main.orch:1:11: error: division by zero"));
  CHECK(contains(s, "in 'f' (called at main.orch:2:1)"));
}

TEST(a_long_trace_is_shortened_when_printed) {
  std::string source = "let f n = if n == 0 then 1 / 0 else 1 + f (n - 1);;\nf 20;;";
  Interpreter interp;
  RunResult r = interp.run(source);
  CHECK(r.error.has_value());
  CHECK_EQ(r.error->trace.size(), size_t{21});
  std::ostringstream text;
  print_runtime_error(text, "m.orch", source, *r.error);
  CHECK(contains(text.str(), "... 6 more calls"));
}

// ---------- Running programs ----------

TEST(syntax_errors_stop_the_run) {
  Outcome o = run("print \"a\";; let x = ;; print \"b\";;");
  CHECK(!o.ok);
  CHECK(contains(o.error, "expected an expression"));
  CHECK_EQ(o.output, "");  // nothing ran
}

TEST(name_errors_stop_the_run) {
  Outcome o = run("print \"a\";; print (totl + 1);;");
  CHECK(!o.ok);
  CHECK(contains(o.error, "unknown name 'totl'"));
  CHECK_EQ(o.output, "");
}

TEST(warnings_do_not_stop_the_run) {
  Outcome o = run("import List;; import List;; print 1;;");
  CHECK(o.ok);
  CHECK_EQ(o.output, "1\n");
}

TEST(a_run_returns_the_value_of_the_last_expression) {
  CHECK_EQ(run("1;; 2;; 3 + 4;;").value, "7");
  CHECK_EQ(run("let x = 1;;").value, "()");
}

TEST(the_program_runs_in_order) {
  CHECK_EQ(out("print 1;; let x = (print 2; 5);; print 3;; print x;;"), "1\n2\n3\n5\n");
  CHECK_EQ(out("let _ = print \"a\";; let _ = print \"b\";;"), "a\nb\n");
}

TEST(globals_stay_between_runs) {
  Interpreter interp;
  std::string output;
  interp.set_output([&](std::string_view t) { output += t; });
  CHECK(interp.run("let x = 10;; let add a = a + x;;").ok());
  RunResult r = interp.run("add 5;;");
  CHECK(r.ok());
  CHECK_EQ(show_value(r.value), "15");
  CHECK(interp.run("let x = 100;;").ok());  // a new value of x
  CHECK_EQ(show_value(interp.run("add 5;;").value), "105");
  CHECK(interp.run("let add a = a + 1;;").ok());  // a new function
  CHECK_EQ(show_value(interp.run("add 5;;").value), "6");
  CHECK(!interp.run("nothing;;").ok());  // an unknown name is still an error
}

TEST(an_error_stops_that_run_but_not_the_interpreter) {
  Interpreter interp;
  CHECK(interp.run("let a = 1;; let b = 1 / 0;; let c = 3;;").error.has_value());
  CHECK(interp.global("a").has_value());
  CHECK(!interp.global("b").has_value());
  CHECK(!interp.global("c").has_value());
  CHECK(interp.run("a + 1;;").ok());
}

// ---------- The host API ----------

TEST(host_can_define_functions) {
  Interpreter interp;
  interp.define_function("twice", 1, [](Interpreter&, std::vector<Value>& a) {
    return Value::integer(a[0].as_int() * 2);
  });
  interp.define_function("add3", 3, [](Interpreter&, std::vector<Value>& a) {
    return Value::integer(a[0].as_int() + a[1].as_int() + a[2].as_int());
  });
  interp.define_module_function("Game", "score", 1, [](Interpreter& in, std::vector<Value>& a) {
    if (!a[0].is_string()) {
      in.fail("Game.score needs a string");
      return Value();
    }
    return Value::integer(static_cast<int64_t>(a[0].as_string().size()));
  });
  interp.define_global("version", Value::string("1.0"));

  CHECK_EQ(show_value(interp.run("twice 21;;").value), "42");
  CHECK_EQ(show_value(interp.run("let f = add3 1 2 in f 3;;").value), "6");
  CHECK_EQ(show_value(interp.run("Game.score \"abc\";;").value), "3");
  CHECK_EQ(show_value(interp.run("version;;").value), "\"1.0\"");
  RunResult bad = interp.run("Game.score 1;;");
  CHECK(bad.error.has_value());
  CHECK(bad.error.has_value() && contains(bad.error->message, "Game.score needs a string"));
}

TEST(host_can_call_script_functions) {
  Interpreter interp;
  CHECK(interp.run("let square x = x * x;; let add a b = a + b;;").ok());
  Value square = *interp.global("square");
  Value result = interp.call(square, {Value::integer(7)});
  CHECK(!interp.failed());
  CHECK_EQ(show_value(result), "49");
  Value add = *interp.global("add");
  CHECK_EQ(show_value(interp.call(add, {Value::integer(1), Value::integer(2)})), "3");
  // A script function that fails: the host sees it with failed().
  CHECK(interp.run("let bad x = x / 0;;").ok());
  interp.call(*interp.global("bad"), {Value::integer(1)});
  CHECK(interp.failed());
}

TEST(a_failed_host_call_does_not_break_later_calls) {
  Interpreter interp;
  CHECK(interp.run("let bad x = x / 0;; let good x = x + 1;;").ok());
  Value bad = *interp.global("bad");
  Value good = *interp.global("good");

  interp.call(bad, {Value::integer(1)});
  CHECK(interp.failed());
  std::optional<RuntimeError> e = interp.take_error();
  CHECK(e.has_value());
  CHECK(e.has_value() && contains(e->message, "division by zero"));
  CHECK(e.has_value() && e->trace.size() == 1);
  CHECK(e.has_value() && e->trace.size() == 1 && e->trace[0].function == "bad");
  CHECK(!interp.failed());
  CHECK(!interp.take_error().has_value());  // the error was taken

  CHECK_EQ(show_value(interp.call(good, {Value::integer(1)})), "2");
  CHECK(!interp.failed());

  // The host does not read the error: the next call still starts clean.
  interp.call(bad, {Value::integer(1)});
  CHECK(interp.failed());
  CHECK_EQ(show_value(interp.call(good, {Value::integer(10)})), "11");
  CHECK(!interp.failed());

  // `force` works in the same way.
  CHECK(interp.run("let t = lazy (1 / 0);;").ok());
  interp.force(*interp.global("t"));
  CHECK(interp.failed());
  std::optional<RuntimeError> fe = interp.take_error();
  CHECK(fe.has_value() && contains(fe->message, "division by zero"));
  CHECK_EQ(show_value(interp.call(good, {Value::integer(2)})), "3");
}

TEST(an_error_in_a_callback_from_a_builtin_is_kept) {
  Interpreter interp;
  RunResult r = interp.run("List.map (fn x -> 10 / x) [1, 0, 2];;");
  CHECK(r.error.has_value());
  CHECK(r.error.has_value() && contains(r.error->message, "division by zero"));
  // The first error stays, and the next run starts clean.
  CHECK_EQ(show_value(interp.run("List.map (fn x -> 10 / x) [1, 2];;").value), "[10, 5]");
}

TEST(resolver_names_match_the_interpreter) {
  Interpreter interp;
  ResolveOptions have = interp.resolve_options();
  ResolveOptions standard = ResolveOptions::standard();
  CHECK(have.globals == standard.globals);
  CHECK(have.modules == standard.modules);
}

// ---------- Values ----------

TEST(very_long_lists_are_made_and_freed) {
  CHECK_EQ(ev("List.length (List.range 0 500000)"), "500000");
  CHECK_EQ(ev("List.sum (List.range 0 200000)"), "19999900000");
  std::vector<Value> items;
  for (int i = 0; i < 300000; ++i) items.push_back(Value::integer(i));
  Value big = Value::list(std::move(items));
  CHECK_EQ(show_value(Value::integer(0)), "0");
  big = Value();  // frees 300,000 cells without overflowing the stack
  CHECK(big.is_unit());
}

TEST(very_deep_values_are_freed) {
  // A chain of 200,000 `Some`, made by a tail call.
  CHECK_EQ(out("let build n acc = if n == 0 then acc else build (n - 1) (Some acc);;\n"
               "let x = build 200000 None;; print \"built\";;"),
           "built\n");
  // The same with tuples, and with nested lists.
  CHECK_EQ(out("let build n acc = if n == 0 then acc else build (n - 1) (acc, n);;\n"
               "let x = build 100000 ();; print \"built\";;"),
           "built\n");
  CHECK_EQ(out("let build n acc = if n == 0 then acc else build (n - 1) [acc];;\n"
               "let x = build 100000 [];; print \"built\";;"),
           "built\n");
  // A chain of closures: each one keeps the one before it.
  CHECK_EQ(out("let build n f = if n == 0 then f else build (n - 1) (fn x -> f x);;\n"
               "let g = build 50000 (fn x -> x);; print \"built\";;"),
           "built\n");
}

TEST(very_deep_values_can_be_printed_and_compared) {
  std::string build = "let build n acc = if n == 0 then acc else build (n - 1) (Some acc);;\n";
  Outcome o = run(build + "print (build 100000 None);;");
  CHECK(o.ok);
  CHECK(contains(o.output, "..."));  // the output stops at a fixed depth
  Outcome c = run(build + "print (build 100000 None == build 100000 None);;");
  CHECK(contains(c.error, "cannot be compared"));  // too deep to compare, and no crash
}

TEST(value_equality_in_c_plus_plus) {
  CHECK(values_equal(Value::integer(1), Value::real(1.0)) == Equality::Equal);
  CHECK(values_equal(Value::string("a"), Value::string("b")) == Equality::NotEqual);
  CHECK(values_equal(Value::list({Value::integer(1)}), Value::list({Value::integer(1)})) ==
        Equality::Equal);
  CHECK(values_equal(Value::integer(1), Value::string("1")) == Equality::NotEqual);
}

TEST(describe_value_is_short) {
  CHECK_EQ(describe_value(Value::integer(5)), "int 5");
  CHECK_EQ(describe_value(Value::string("ab")), "string \"ab\"");
  CHECK_EQ(describe_value(Value::ctor("Some", Value::integer(1))), "Some 1");
  std::string long_text = describe_value(Value::string(std::string(100, 'x')));
  CHECK(long_text.size() < 60);
  CHECK(contains(long_text, "..."));
}

// ---------- A full program ----------

TEST(example_program) {
  const char* program = R"ml(
import List;;

type shape =
  | Circle of float
  | Rect of float * float;;

type person = { name : string, age : int };;

let area (s : shape) : float =
  match s with
  | Circle r -> 3.0 * r * r
  | Rect (w, h) -> w * h;;

let find_adult (people : person list) : person? =
  match people with
  | [] -> None
  | p :: rest -> if p.age >= 18 then Some p else find_adult rest;;

let people = [{ name = "Bo", age = 9 }, { name = "Cy", age = 40 }];;
match find_adult people with
| Some p -> print "adult: ${p.name}"
| None -> print "no adult";;

let mut total = 0.0;;
let shapes = [Circle 1.0, Rect (2.0, 3.0)];;
List.iter (fn s -> total := total + area s) shapes;;
print "Total area: ${total}";;

let result =
  [1, 2, 3, 4, 5]
  |> List.filter (fn x -> x mod 2 == 0)
  |> List.map (fn x -> x * 10);;
print result;;

let big = lazy (List.sum (List.range 1 1000));;
if result <> [] then print "Sum: ${force big}";;
)ml";
  CHECK_EQ(out(program), "adult: Cy\nTotal area: 9.0\n[20, 40]\nSum: 499500\n");
}

// ---------- Requested exit ----------

namespace {

// A host function `quit n`. It asks the interpreter to stop with the exit code n.
void add_quit(Interpreter& interp) {
  interp.define_function("quit", 1, [](Interpreter& in, std::vector<Value>& a) {
    in.request_exit(static_cast<int>(a[0].as_int()));
    return Value();
  });
}

// Runs a program in an interpreter that has `quit`. The output goes to `output`.
RunResult run_with_quit(Interpreter& interp, const std::string& source, std::string& output) {
  interp.set_output([&](std::string_view text) { output += text; });
  return interp.run(source);
}

// Counts how many times it is destroyed, to see that C++ cleanup ran.
struct Guard {
  int& count;
  explicit Guard(int& c) : count(c) {}
  ~Guard() { ++count; }
};

}  // namespace

TEST(a_requested_exit_stops_the_run_and_is_not_an_error) {
  Interpreter interp;
  add_quit(interp);
  std::string output;
  RunResult r = run_with_quit(interp, "print \"a\";; quit 3;; print \"b\";;", output);
  CHECK_EQ(output, "a\n");
  CHECK(r.exit_code.has_value());
  CHECK_EQ(r.exit_code.value_or(-1), 3);
  CHECK(!r.error.has_value());
  CHECK(r.diagnostics.empty());
  CHECK(r.ok());  // an exit is not an error
  CHECK_EQ(show_value(r.value), "()");
}

TEST(exit_code_zero_is_still_a_requested_exit) {
  Interpreter interp;
  add_quit(interp);
  std::string output;
  RunResult r = run_with_quit(interp, "quit 0;; print \"never\";;", output);
  CHECK(r.exit_code.has_value());
  CHECK_EQ(r.exit_code.value_or(-1), 0);
  CHECK_EQ(output, "");
}

TEST(a_normal_end_and_an_error_have_no_exit_code) {
  Interpreter interp;
  add_quit(interp);
  std::string output;
  RunResult ok = run_with_quit(interp, "1 + 1;;", output);
  CHECK(!ok.exit_code.has_value());
  CHECK(ok.ok());
  RunResult bad = run_with_quit(interp, "1 / 0;;", output);
  CHECK(!bad.exit_code.has_value());
  CHECK(bad.error.has_value());
  CHECK(!bad.ok());
  RunResult names = run_with_quit(interp, "nothing_here;;", output);
  CHECK(!names.exit_code.has_value());
  CHECK(!names.diagnostics.empty());
}

TEST(a_requested_exit_stops_a_recursion) {
  Interpreter interp;
  add_quit(interp);
  std::string output;
  RunResult r = run_with_quit(interp,
                              "let f n = if n == 0 then quit 9 else 1 + f (n - 1);;\n"
                              "print \"start\";; f 40;; print \"never\";;",
                              output);
  CHECK_EQ(output, "start\n");
  CHECK_EQ(r.exit_code.value_or(-1), 9);
  CHECK(!r.error.has_value());
  // The call stack was cleaned: a later error has a short, correct stack trace.
  RunResult e = run_with_quit(interp, "let g x = 1 / x;; g 0;;", output);
  CHECK(e.error.has_value());
  CHECK_EQ(e.error ? e.error->trace.size() : size_t{99}, size_t{1});
}

TEST(a_requested_exit_stops_built_in_functions_that_call_back) {
  Interpreter interp;
  add_quit(interp);
  std::string output;
  RunResult r =
      run_with_quit(interp,
                    "List.iter (fn x -> (print x; if x == 2 then quit 5 else ())) [1, 2, 3, 4];;\n"
                    "print \"never\";;",
                    output);
  CHECK_EQ(output, "1\n2\n");  // 3 and 4 were not printed
  CHECK_EQ(r.exit_code.value_or(-1), 5);
  output.clear();
  RunResult m =
      run_with_quit(interp, "List.map (fn x -> if x == 1 then quit 6 else x) [1, 2];;", output);
  CHECK_EQ(m.exit_code.value_or(-1), 6);
  RunResult f = run_with_quit(interp, "List.fold (fn a x -> quit 7) 0 [1, 2];;", output);
  CHECK_EQ(f.exit_code.value_or(-1), 7);
}

TEST(a_requested_exit_stops_a_lazy_value) {
  Interpreter interp;
  add_quit(interp);
  std::string output;
  RunResult r = run_with_quit(
      interp, "let l = lazy (quit 4);; print \"made\";; force l;; print \"never\";;", output);
  CHECK_EQ(output, "made\n");
  CHECK_EQ(r.exit_code.value_or(-1), 4);
}

TEST(the_first_stop_counts) {
  Interpreter interp;
  interp.define_function("fail_then_exit", 1, [](Interpreter& in, std::vector<Value>&) {
    in.fail("first");
    in.request_exit(2);  // does nothing: an error came first
    return Value();
  });
  interp.define_function("exit_then_fail", 1, [](Interpreter& in, std::vector<Value>&) {
    in.request_exit(3);
    in.fail("second");  // does nothing: the exit came first
    return Value();
  });
  interp.define_function("exit_twice", 1, [](Interpreter& in, std::vector<Value>&) {
    in.request_exit(4);
    in.request_exit(5);
    return Value();
  });
  RunResult a = interp.run("fail_then_exit 1;;");
  CHECK(a.error.has_value());
  CHECK_EQ(a.error ? a.error->message : "", "first");
  CHECK(!a.exit_code.has_value());
  RunResult b = interp.run("exit_then_fail 1;;");
  CHECK(!b.error.has_value());
  CHECK_EQ(b.exit_code.value_or(-1), 3);
  RunResult c = interp.run("exit_twice 1;;");
  CHECK_EQ(c.exit_code.value_or(-1), 4);
}

TEST(the_interpreter_can_run_again_after_a_requested_exit) {
  Interpreter interp;
  add_quit(interp);
  std::string output;
  RunResult first = run_with_quit(interp, "let kept = 41;; quit 8;; let lost = 1;;", output);
  CHECK_EQ(first.exit_code.value_or(-1), 8);
  RunResult second = run_with_quit(interp, "kept + 1;;", output);
  CHECK(!second.exit_code.has_value());  // the old request does not stay
  CHECK(second.ok());
  CHECK_EQ(show_value(second.value), "42");  // what ran before the exit is kept
  RunResult third = run_with_quit(interp, "lost;;", output);
  CHECK(!third.diagnostics.empty());  // what came after the exit never ran
}

TEST(c_plus_plus_cleanup_runs_when_the_exit_unwinds) {
  Interpreter interp;
  add_quit(interp);
  int destroyed = 0;
  // A host function that keeps a guard and calls back into the script.
  interp.define_function("guarded", 1, [&destroyed](Interpreter& in, std::vector<Value>& a) {
    Guard guard(destroyed);
    Value result = in.call(a[0], {Value()});
    return result;
  });
  std::string output;
  RunResult r = run_with_quit(
      interp, "guarded (fn _ -> guarded (fn _ -> (print \"inner\"; quit 6)));; print \"never\";;",
      output);
  CHECK_EQ(output, "inner\n");
  CHECK_EQ(r.exit_code.value_or(-1), 6);
  CHECK_EQ(destroyed, 2);  // both guards were destroyed
  // The same without an exit: also two.
  destroyed = 0;
  RunResult n = run_with_quit(interp, "guarded (fn _ -> guarded (fn _ -> 1));;", output);
  CHECK(!n.exit_code.has_value());
  CHECK_EQ(destroyed, 2);
}

TEST(a_host_can_read_an_exit_from_call_and_take_error) {
  Interpreter interp;
  add_quit(interp);
  std::string output;
  RunResult r = run_with_quit(interp, "let stop = fn n -> quit n;;", output);
  CHECK(r.ok());
  std::optional<Value> stop = interp.global("stop");
  CHECK(stop.has_value());
  Value result = interp.call(*stop, {Value::integer(12)});
  CHECK(interp.failed());
  CHECK_EQ(interp.exit_code().value_or(-1), 12);
  CHECK_EQ(show_value(result), "()");
  std::optional<RuntimeError> e = interp.take_error();
  CHECK(e.has_value());
  CHECK_EQ(e ? e->message : "", "the script asked to exit with code 12");
  CHECK(!interp.failed());
  CHECK(!interp.exit_code().has_value());  // take_error cleared the request
  // The next call starts clean.
  Value again = interp.call(*stop, {Value::integer(13)});
  CHECK_EQ(interp.exit_code().value_or(-1), 13);
  (void)again;
  (void)interp.take_error();
}

TEST(a_host_that_calls_through_without_reading_the_exit_keeps_it_for_the_run) {
  // A host function calls back, sees `failed()`, and returns. The exit goes on to the end.
  Interpreter interp;
  add_quit(interp);
  interp.define_function("relay", 1, [](Interpreter& in, std::vector<Value>& a) {
    Value v = in.call(a[0], {Value()});
    if (in.failed()) return Value();
    return v;
  });
  std::string output;
  RunResult r = run_with_quit(interp, "relay (fn _ -> quit 10);; print \"never\";;", output);
  CHECK_EQ(r.exit_code.value_or(-1), 10);
  CHECK_EQ(output, "");
}

int main() { return harness::run_all(); }
