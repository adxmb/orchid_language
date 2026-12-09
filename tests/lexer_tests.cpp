// Lexer tests. A small test harness is included here so that the project has
// no external dependencies. You can move to Catch2 or GoogleTest later.

#include <cmath>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <string>
#include <type_traits>
#include <vector>

#include "orchid/lexer.hpp"

using namespace orchid;
using K = TokenKind;

// ---------- Minimal test harness ----------

namespace {

int g_checks = 0;
int g_failures = 0;

struct TestCase {
  const char* name;
  void (*fn)();
};
std::vector<TestCase>& all_tests() {
  static std::vector<TestCase> tests;
  return tests;
}
struct Register {
  Register(const char* name, void (*fn)()) { all_tests().push_back({name, fn}); }
};

std::string show(TokenKind k) { return std::string(to_string(k)); }
std::string show(const std::string& s) { return "\"" + s + "\""; }
std::string show(std::string_view s) { return "\"" + std::string(s) + "\""; }
std::string show(const char* s) { return "\"" + std::string(s) + "\""; }
std::string show(const std::vector<TokenKind>& ks) {
  std::string out = "[";
  for (size_t i = 0; i < ks.size(); ++i) out += (i ? " " : "") + show(ks[i]);
  return out + "]";
}
template <class T>
std::string show(const T& v) {
  if constexpr (std::is_arithmetic_v<T>)
    return std::to_string(v);
  else
    return "<value>";
}

}  // namespace

#define TEST(name)                              \
  static void name();                           \
  static Register register_##name(#name, name); \
  static void name()

#define CHECK(cond)                                                              \
  do {                                                                           \
    ++g_checks;                                                                  \
    if (!(cond)) {                                                               \
      ++g_failures;                                                              \
      std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond "\n"; \
    }                                                                            \
  } while (0)

#define CHECK_EQ(a, b)                                                                   \
  do {                                                                                   \
    ++g_checks;                                                                          \
    const auto va_ = (a); /* copies: (a) can refer into a temporary */                   \
    const auto vb_ = (b);                                                                \
    if (!(va_ == vb_)) {                                                                 \
      ++g_failures;                                                                      \
      std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK_EQ failed: " #a " == " #b     \
                << "\n    left:  " << show(va_) << "\n    right: " << show(vb_) << '\n'; \
    }                                                                                    \
  } while (0)

// ---------- Helpers ----------

namespace {

// Token kinds without the final Eof.
std::vector<TokenKind> kinds(std::string_view src) {
  std::vector<TokenKind> out;
  for (const Token& t : lex(src).tokens)
    if (t.kind != K::Eof) out.push_back(t.kind);
  return out;
}

bool has_error(const LexResult& r, std::string_view text) {
  for (const Diagnostic& d : r.diagnostics)
    if (d.message.find(text) != std::string::npos) return true;
  return false;
}

}  // namespace

// ---------- Basics ----------

TEST(empty_input_gives_only_eof) {
  LexResult r = lex("");
  CHECK_EQ(r.tokens.size(), size_t{1});
  CHECK_EQ(r.tokens[0].kind, K::Eof);
  CHECK(r.diagnostics.empty());
  CHECK_EQ(kinds("   \n\t  // only a comment\n /* and another */ ").size(), size_t{0});
}

TEST(keywords) {
  CHECK_EQ(
      kinds("let mut in fn if then else match with when type of import lazy true false not mod"),
      (std::vector<K>{K::KwLet, K::KwMut, K::KwIn, K::KwFn, K::KwIf, K::KwThen, K::KwElse,
                      K::KwMatch, K::KwWith, K::KwWhen, K::KwType, K::KwOf, K::KwImport, K::KwLazy,
                      K::KwTrue, K::KwFalse, K::KwNot, K::KwMod}));
  // Keywords are whole words only.
  CHECK_EQ(kinds("letter fnord iff"), (std::vector<K>{K::Ident, K::Ident, K::Ident}));
}

TEST(names) {
  LexResult r = lex("foo Some 'a _ _tmp x' x1 snake_case");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(kinds("foo Some 'a _ _tmp x' x1 snake_case"),
           (std::vector<K>{K::Ident, K::Constructor, K::TyVar, K::Underscore, K::Ident, K::Ident,
                           K::Ident, K::Ident}));
  CHECK_EQ(r.tokens[2].as_string(), "a");
  CHECK_EQ(r.tokens[5].lexeme, "x'");
}

TEST(type_variable_error) {
  LexResult r = lex("' 1");
  CHECK(has_error(r, "type variable"));
}

TEST(module_access_and_record_field) {
  CHECK_EQ(kinds("Math.square p.name"),
           (std::vector<K>{K::Constructor, K::Dot, K::Ident, K::Ident, K::Dot, K::Ident}));
}

// ---------- Numbers ----------

TEST(integers) {
  LexResult r = lex("0 42 1_000_000 0xFF 0b1010 9223372036854775807");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(r.tokens[0].as_int(), 0);
  CHECK_EQ(r.tokens[1].as_int(), 42);
  CHECK_EQ(r.tokens[2].as_int(), 1000000);
  CHECK_EQ(r.tokens[3].as_int(), 255);
  CHECK_EQ(r.tokens[4].as_int(), 10);
  CHECK_EQ(r.tokens[5].as_int(), INT64_C(9223372036854775807));
}

TEST(floats) {
  LexResult r = lex("1.0 3.14 1e10 2.5e-3 6E+2 1_000.5");
  CHECK(r.diagnostics.empty());
  for (size_t i = 0; i < 6; ++i) CHECK_EQ(r.tokens[i].kind, K::Float);
  CHECK_EQ(r.tokens[0].as_float(), 1.0);
  CHECK_EQ(r.tokens[1].as_float(), 3.14);
  CHECK_EQ(r.tokens[2].as_float(), 1e10);
  CHECK_EQ(r.tokens[3].as_float(), 2.5e-3);
  CHECK_EQ(r.tokens[4].as_float(), 600.0);
  CHECK_EQ(r.tokens[5].as_float(), 1000.5);
}

TEST(dot_after_integer_is_not_a_float) {
  CHECK_EQ(kinds("1.x"), (std::vector<K>{K::Int, K::Dot, K::Ident}));
}

TEST(minus_is_a_separate_token) {
  // The parser decides if '-' is unary or binary.
  CHECK_EQ(kinds("f -1"), (std::vector<K>{K::Ident, K::Minus, K::Int}));
}

TEST(number_errors) {
  CHECK(has_error(lex("123abc"), "invalid numeric literal '123abc'"));
  CHECK(has_error(lex("0b102"), "invalid numeric literal"));
  CHECK(has_error(lex("0xFG"), "invalid numeric literal"));
  CHECK(has_error(lex("1e"), "invalid numeric literal"));
  CHECK(has_error(lex("0x"), "expected digits"));
  CHECK(has_error(lex("9223372036854775808"), "too large"));
  CHECK(has_error(lex("1e999"), "out of range"));
  // After an error, lexing continues.
  CHECK_EQ(kinds("123abc + 1"), (std::vector<K>{K::Error, K::Plus, K::Int}));
}

// ---------- Operators ----------

TEST(operators_use_longest_match) {
  CHECK_EQ(
      kinds(";; ; := :: : |> || | -> - >> >= > <= <> < == = && ^ @ + * / ! ? , ."),
      (std::vector<K>{K::SemiSemi, K::Semi,     K::ColonEq, K::ColonColon, K::Colon,   K::PipeRight,
                      K::OrOr,     K::Bar,      K::Arrow,   K::Minus,      K::Compose, K::GreaterEq,
                      K::Greater,  K::LessEq,   K::NotEq,   K::Less,       K::EqEq,    K::Equal,
                      K::AndAnd,   K::Caret,    K::At,      K::Plus,       K::Star,    K::Slash,
                      K::Bang,     K::Question, K::Comma,   K::Dot}));
  CHECK_EQ(kinds("( ) [ ] { }"),
           (std::vector<K>{K::LParen, K::RParen, K::LBracket, K::RBracket, K::LBrace, K::RBrace}));
}

TEST(operators_without_spaces) {
  CHECK_EQ(kinds("x::xs"), (std::vector<K>{K::Ident, K::ColonColon, K::Ident}));
  CHECK_EQ(kinds("a:=!a+1;;"),
           (std::vector<K>{K::Ident, K::ColonEq, K::Bang, K::Ident, K::Plus, K::Int, K::SemiSemi}));
  CHECK_EQ(kinds("()"), (std::vector<K>{K::LParen, K::RParen}));
  CHECK_EQ(kinds("int?"), (std::vector<K>{K::Ident, K::Question}));
}

TEST(not_equal_hint) {
  LexResult r = lex("a != b");
  CHECK(has_error(r, "use '<>'"));
  CHECK_EQ(kinds("a != b"), (std::vector<K>{K::Ident, K::Error, K::Ident}));
}

TEST(single_ampersand_hint) { CHECK(has_error(lex("a & b"), "did you mean '&&'")); }

TEST(lexer_diagnostics_are_errors) {
  LexResult r = lex("a & b");
  CHECK_EQ(r.diagnostics.size(), size_t{1});
  CHECK(r.diagnostics[0].severity == Severity::Error);
}

TEST(unexpected_characters) {
  LexResult r = lex("a # b ` é");
  CHECK_EQ(r.diagnostics.size(), size_t{3});
  CHECK(has_error(r, "unexpected character '#'"));
  CHECK(has_error(r, "unexpected character 'é'"));  // one error for a multi-byte character
}

// ---------- Comments ----------

TEST(line_comments) {
  CHECK_EQ(kinds("a // comment ;; let\nb"), (std::vector<K>{K::Ident, K::Ident}));
}

TEST(nested_block_comments) {
  CHECK_EQ(kinds("a /* one /* two */ still a comment */ b"), (std::vector<K>{K::Ident, K::Ident}));
  CHECK_EQ(kinds("a/**/b"), (std::vector<K>{K::Ident, K::Ident}));
  CHECK_EQ(kinds("a / b"), (std::vector<K>{K::Ident, K::Slash, K::Ident}));
}

TEST(unterminated_block_comment) {
  LexResult r = lex("a /* one /* two */ b");
  CHECK(has_error(r, "unterminated block comment"));
  CHECK_EQ(r.diagnostics[0].span.col, 3u);  // points to the first '/*'
}

// ---------- Strings ----------

TEST(simple_string) {
  LexResult r = lex(R"("hello, world")");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(r.tokens[0].kind, K::String);
  CHECK_EQ(r.tokens[0].as_string(), "hello, world");
  CHECK_EQ(lex(R"("")").tokens[0].as_string(), "");
}

TEST(string_escapes) {
  LexResult r = lex(R"("a\nb\tc\"d\\e\$f\0g\rh")");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(r.tokens[0].as_string(), std::string("a\nb\tc\"d\\e$f\0g\rh", 15));
}

TEST(unicode_escapes) {
  LexResult r = lex(R"("\u{48}\u{e9}\u{1F600}")");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(r.tokens[0].as_string(), "H\xC3\xA9\xF0\x9F\x98\x80");
  CHECK(has_error(lex(R"("\u{}")"), "unicode escape"));
  CHECK(has_error(lex(R"("\u41")"), "unicode escape"));
  CHECK(has_error(lex(R"("\u{D800}")"), "code point"));
  CHECK(has_error(lex(R"("\u{110000}")"), "code point"));
}

TEST(string_errors) {
  LexResult bad_escape = lex(R"("a\qb")");
  CHECK(has_error(bad_escape, "unknown escape sequence '\\q'"));
  CHECK_EQ(bad_escape.tokens[0].kind, K::String);  // the string itself is still read

  LexResult no_end = lex("\"abc");
  CHECK(has_error(no_end, "unterminated string"));

  LexResult line_break = lex("\"abc\nlet x");
  CHECK(has_error(line_break, "line break"));
  // Lexing continues on the next line.
  CHECK_EQ(kinds("\"abc\nlet x"), (std::vector<K>{K::Error, K::KwLet, K::Ident}));
}

// ---------- String interpolation ----------

TEST(interpolation_simple) {
  LexResult r = lex(R"("Ana is ${age} years old")");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(kinds(R"("Ana is ${age} years old")"),
           (std::vector<K>{K::InterpStart, K::Ident, K::InterpEnd}));
  CHECK_EQ(r.tokens[0].as_string(), "Ana is ");
  CHECK_EQ(r.tokens[1].lexeme, "age");
  CHECK_EQ(r.tokens[2].as_string(), " years old");
}

TEST(interpolation_multiple_parts) {
  LexResult r = lex(R"("${a} and ${b + 1}")");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(kinds(R"("${a} and ${b + 1}")"),
           (std::vector<K>{K::InterpStart, K::Ident, K::InterpMid, K::Ident, K::Plus, K::Int,
                           K::InterpEnd}));
  CHECK_EQ(r.tokens[0].as_string(), "");
  CHECK_EQ(r.tokens[2].as_string(), " and ");
  CHECK_EQ(r.tokens[6].as_string(), "");
}

TEST(interpolation_nested_string) {
  LexResult r = lex(R"("x ${f "y ${z}"} w")");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(kinds(R"("x ${f "y ${z}"} w")"),
           (std::vector<K>{K::InterpStart, K::Ident, K::InterpStart, K::Ident, K::InterpEnd,
                           K::InterpEnd}));
  CHECK_EQ(r.tokens[2].as_string(), "y ");
  CHECK_EQ(r.tokens[5].as_string(), " w");
}

TEST(interpolation_with_record_braces) {
  // The '}' of the record must not end the interpolation.
  CHECK_EQ(kinds(R"("${ {a = 1}.a }!")"),
           (std::vector<K>{K::InterpStart, K::LBrace, K::Ident, K::Equal, K::Int, K::RBrace, K::Dot,
                           K::Ident, K::InterpEnd}));
}

TEST(escaped_dollar_is_not_interpolation) {
  LexResult r = lex(R"("cost \${x} and $5")");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(r.tokens[0].kind, K::String);
  CHECK_EQ(r.tokens[0].as_string(), "cost ${x} and $5");
}

TEST(unterminated_interpolation) {
  LexResult r = lex(R"("a ${x)");
  CHECK(has_error(r, "unterminated string interpolation"));
  CHECK_EQ(r.diagnostics[0].span.col, 4u);  // points to the '${'
}

TEST(right_brace_outside_interpolation) {
  CHECK_EQ(kinds("{ x }"), (std::vector<K>{K::LBrace, K::Ident, K::RBrace}));
}

// ---------- Positions ----------

TEST(token_positions) {
  // "é" is two bytes but one column.
  LexResult r = lex("let x = 1;;\n  print \"é\" x");
  CHECK(r.diagnostics.empty());
  struct Expected {
    uint32_t line, col;
  };
  Expected expected[] = {{1, 1}, {1, 5}, {1, 7}, {1, 9}, {1, 10}, {2, 3}, {2, 9}, {2, 13}};
  for (size_t i = 0; i < std::size(expected); ++i) {
    CHECK_EQ(r.tokens[i].span.line, expected[i].line);
    CHECK_EQ(r.tokens[i].span.col, expected[i].col);
  }
  CHECK_EQ(r.tokens[6].span.length, 4u);  // bytes: " é(2) "
}

TEST(positions_after_multiline_comment) {
  LexResult r = lex("/* a\nb\nc */ x");
  CHECK_EQ(r.tokens[0].span.line, 3u);
  CHECK_EQ(r.tokens[0].span.col, 6u);
}

TEST(byte_order_mark_is_skipped) {
  LexResult r = lex("\xEF\xBB\xBFlet");
  CHECK(r.diagnostics.empty());
  CHECK_EQ(r.tokens[0].kind, K::KwLet);
}

// ---------- Full program ----------

TEST(example_program_has_no_errors) {
  const char* program = R"ml(
// geometry.orch
import List;;

type shape =
  | Circle of float
  | Rect of float * float;;

type person = { name : string, age : int };;

/* Area of a shape.
   /* nested comments are allowed */ */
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
  LexResult r = lex(program);
  CHECK(r.diagnostics.empty());
  CHECK(r.tokens.size() > 200);
  int semisemi = 0;
  for (const Token& t : r.tokens)
    if (t.kind == K::SemiSemi) ++semisemi;
  CHECK_EQ(semisemi, 13);  // one per top-level item
}

// ---------- Runner ----------

int main() {
  for (const TestCase& t : all_tests()) {
    int before = g_failures;
    t.fn();
    std::cout << (g_failures == before ? "  ok    " : "  FAIL  ") << t.name << '\n';
  }
  std::cout << '\n'
            << all_tests().size() << " tests, " << g_checks << " checks, " << g_failures
            << " failures\n";
  return g_failures == 0 ? 0 : 1;
}