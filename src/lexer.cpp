#include "orchid/lexer.hpp"

#include <algorithm>
#include <charconv>
#include <string>
#include <system_error>
#include <version>

// std::from_chars for double is missing in some standard libraries (for example
// older Apple libc++). The feature macro is only set when the full feature exists.
// Define ORCHID_NO_FLOAT_FROM_CHARS to force the fallback (used by CI to test it).
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L && \
    !defined(ORCHID_NO_FLOAT_FROM_CHARS)
#define ORCHID_FLOAT_FROM_CHARS 1
#else
#define ORCHID_FLOAT_FROM_CHARS 0
#include <cmath>
#include <locale>
#include <sstream>
#endif

namespace orchid {
namespace {

// Parses a float literal that the lexer has already checked for valid syntax.
// Returns false if the value is out of range.
bool parse_double(const std::string& text, double& out) {
#if ORCHID_FLOAT_FROM_CHARS
  const char* end = text.data() + text.size();
  auto [ptr, ec] = std::from_chars(text.data(), end, out);
  return ec == std::errc{} && ptr == end;
#else
  std::istringstream in(text);
  in.imbue(std::locale::classic());  // always use '.' as the decimal point
  in >> out;
  return !in.fail() && std::isfinite(out);
#endif
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_hex_digit(char c) {
  return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
bool is_ident_start(char c) { return is_lower(c) || is_upper(c) || c == '_'; }
bool is_ident_char(char c) { return is_ident_start(c) || is_digit(c) || c == '\''; }
bool is_continuation_byte(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

int hex_value(char c) {
  if (is_digit(c)) return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return c - 'A' + 10;
}

struct Keyword {
  std::string_view text;
  TokenKind kind;
};

constexpr Keyword kKeywords[] = {
    {"let", TokenKind::KwLet},       {"mut", TokenKind::KwMut},     {"in", TokenKind::KwIn},
    {"fn", TokenKind::KwFn},         {"if", TokenKind::KwIf},       {"then", TokenKind::KwThen},
    {"else", TokenKind::KwElse},     {"match", TokenKind::KwMatch}, {"with", TokenKind::KwWith},
    {"when", TokenKind::KwWhen},     {"type", TokenKind::KwType},   {"of", TokenKind::KwOf},
    {"import", TokenKind::KwImport}, {"lazy", TokenKind::KwLazy},   {"true", TokenKind::KwTrue},
    {"false", TokenKind::KwFalse},   {"not", TokenKind::KwNot},     {"mod", TokenKind::KwMod},
};

void append_utf8(std::string& out, uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

class Lexer {
 public:
  explicit Lexer(std::string_view source) : src_(source) {}

  LexResult run() {
    if (src_.substr(0, 3) == "\xEF\xBB\xBF") pos_ = 3;  // skip a UTF-8 byte order mark
    for (;;) {
      skip_trivia();
      begin();
      if (at_end()) break;
      lex_token();
    }
    for (const Interp& open : interps_)
      error(open.open, "unterminated string interpolation: '${' has no matching '}'");
    std::stable_sort(diags_.begin(), diags_.end(), [](const Diagnostic& a, const Diagnostic& b) {
      return a.span.offset < b.span.offset;
    });
    begin();
    emit(TokenKind::Eof);
    return {std::move(tokens_), std::move(diags_)};
  }

 private:
  // One entry for each "${" that is open. brace_depth counts '{' inside the
  // interpolation (for example a record), so that only the matching '}' ends it.
  struct Interp {
    int brace_depth;
    Span open;
  };

  std::string_view src_;
  size_t pos_ = 0;
  uint32_t line_ = 1;
  uint32_t col_ = 1;

  size_t start_ = 0;  // start of the current token
  uint32_t start_line_ = 1;
  uint32_t start_col_ = 1;

  std::vector<Token> tokens_;
  std::vector<Diagnostic> diags_;
  std::vector<Interp> interps_;

  // ---------- Low-level helpers ----------

  bool at_end() const { return pos_ >= src_.size(); }

  char peek(size_t ahead = 0) const {
    return pos_ + ahead < src_.size() ? src_[pos_ + ahead] : '\0';
  }

  char advance() {
    char c = src_[pos_++];
    if (c == '\n') {
      ++line_;
      col_ = 1;
    } else if (!is_continuation_byte(c)) {
      ++col_;  // count code points, not bytes
    }
    return c;
  }

  bool match(char expected) {
    if (at_end() || peek() != expected) return false;
    advance();
    return true;
  }

  void begin() {
    start_ = pos_;
    start_line_ = line_;
    start_col_ = col_;
  }

  Span span_from(size_t start, uint32_t line, uint32_t col) const {
    return {static_cast<uint32_t>(start), static_cast<uint32_t>(pos_ - start), line, col};
  }
  Span span() const { return span_from(start_, start_line_, start_col_); }
  std::string_view lexeme() const { return src_.substr(start_, pos_ - start_); }

  void emit(TokenKind kind, TokenValue value = {}) {
    tokens_.push_back(Token{kind, span(), lexeme(), std::move(value)});
  }

  void error(Span where, std::string message) {
    diags_.push_back({Severity::Error, where, std::move(message)});
  }

  // Report an error for the current token and emit an Error token.
  void fail(std::string message) {
    error(span(), std::move(message));
    emit(TokenKind::Error);
  }

  // ---------- Whitespace and comments ----------

  void skip_trivia() {
    while (!at_end()) {
      char c = peek();
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        advance();
      } else if (c == '/' && peek(1) == '/') {
        while (!at_end() && peek() != '\n') advance();
      } else if (c == '/' && peek(1) == '*') {
        skip_block_comment();
      } else {
        return;
      }
    }
  }

  // Block comments nest: /* a /* b */ c */ is one comment.
  void skip_block_comment() {
    begin();
    advance();
    advance();
    int depth = 1;
    while (depth > 0) {
      if (at_end()) {
        error(Span{static_cast<uint32_t>(start_), 2, start_line_, start_col_},
              "unterminated block comment: '/*' has no matching '*/'");
        return;
      }
      if (peek() == '/' && peek(1) == '*') {
        advance();
        advance();
        ++depth;
      } else if (peek() == '*' && peek(1) == '/') {
        advance();
        advance();
        --depth;
      } else {
        advance();
      }
    }
  }

  // ---------- Tokens ----------

  void lex_token() {
    using K = TokenKind;
    char c = advance();
    switch (c) {
      case '(': return emit(K::LParen);
      case ')': return emit(K::RParen);
      case '[': return emit(K::LBracket);
      case ']': return emit(K::RBracket);
      case ',': return emit(K::Comma);
      case '.': return emit(K::Dot);
      case '?': return emit(K::Question);
      case '@': return emit(K::At);
      case '^': return emit(K::Caret);
      case '+': return emit(K::Plus);
      case '*': return emit(K::Star);
      case '/': return emit(K::Slash);

      case '{':
        if (!interps_.empty()) ++interps_.back().brace_depth;
        return emit(K::LBrace);
      case '}':
        if (!interps_.empty()) {
          if (interps_.back().brace_depth == 0) {
            // This '}' closes a "${". Continue the string after it.
            interps_.pop_back();
            return lex_string_part(/*continuation=*/true);
          }
          --interps_.back().brace_depth;
        }
        return emit(K::RBrace);

      case ';': return emit(match(';') ? K::SemiSemi : K::Semi);
      case ':':
        if (match('=')) return emit(K::ColonEq);
        if (match(':')) return emit(K::ColonColon);
        return emit(K::Colon);
      case '|':
        if (match('>')) return emit(K::PipeRight);
        if (match('|')) return emit(K::OrOr);
        return emit(K::Bar);
      case '&':
        if (match('&')) return emit(K::AndAnd);
        return fail("unexpected '&'; did you mean '&&'?");
      case '=': return emit(match('=') ? K::EqEq : K::Equal);
      case '<':
        if (match('>')) return emit(K::NotEq);
        if (match('=')) return emit(K::LessEq);
        return emit(K::Less);
      case '>':
        if (match('>')) return emit(K::Compose);
        if (match('=')) return emit(K::GreaterEq);
        return emit(K::Greater);
      case '-': return emit(match('>') ? K::Arrow : K::Minus);
      case '!':
        if (match('=')) return fail("'!=' is not an operator; use '<>' for not-equal");
        return emit(K::Bang);

      case '"': return lex_string_part(/*continuation=*/false);
      case '\'': return lex_type_variable();
      default: break;
    }

    if (is_digit(c)) return lex_number(c);
    if (is_ident_start(c)) return lex_name(c);

    // Unknown character. Consume all bytes of a multi-byte UTF-8 character,
    // so that one character gives one error.
    while (!at_end() && is_continuation_byte(peek())) advance();
    fail("unexpected character '" + std::string(lexeme()) + "'");
  }

  void lex_name(char first) {
    while (is_ident_char(peek())) advance();
    std::string_view text = lexeme();
    if (text == "_") return emit(TokenKind::Underscore);
    for (const Keyword& kw : kKeywords)
      if (kw.text == text) return emit(kw.kind);
    emit(is_upper(first) ? TokenKind::Constructor : TokenKind::Ident);
  }

  void lex_type_variable() {
    if (!is_lower(peek()) && peek() != '_')
      return fail("expected a type variable name after ' (for example 'a)");
    while (is_ident_char(peek())) advance();
    emit(TokenKind::TyVar, std::string(lexeme().substr(1)));
  }

  // ---------- Numbers ----------

  void lex_number(char first) {
    int base = 10;
    if (first == '0' && (peek() == 'x' || peek() == 'X')) {
      base = 16;
      advance();
    } else if (first == '0' && (peek() == 'b' || peek() == 'B')) {
      base = 2;
      advance();
    }

    auto is_base_digit = [base](char ch) {
      if (base == 16) return is_hex_digit(ch);
      if (base == 2) return ch == '0' || ch == '1';
      return is_digit(ch);
    };

    std::string digits;  // the number without '_' separators and without a 0x/0b prefix
    if (base == 10) digits += first;
    auto read_digits = [&](auto is_valid) {
      while (is_valid(peek()) || peek() == '_') {
        char ch = advance();
        if (ch != '_') digits += ch;
      }
    };
    read_digits(is_base_digit);

    bool is_float = false;
    if (base == 10) {
      // A fraction needs a digit after the '.', so "1.foo" is INT DOT IDENT.
      if (peek() == '.' && is_digit(peek(1))) {
        is_float = true;
        digits += advance();
        read_digits(is_digit);
      }
      char e1 = peek(1), e2 = peek(2);
      if ((peek() == 'e' || peek() == 'E') &&
          (is_digit(e1) || ((e1 == '+' || e1 == '-') && is_digit(e2)))) {
        is_float = true;
        digits += advance();
        if (peek() == '+' || peek() == '-') digits += advance();
        read_digits(is_digit);
      }
    }

    // A letter or digit directly after a number is an error: 12abc, 0b102, 0xFG, 1e.
    if (is_ident_char(peek())) {
      while (is_ident_char(peek())) advance();
      return fail("invalid numeric literal '" + std::string(lexeme()) + "'");
    }
    if (digits.empty()) return fail("expected digits after '" + std::string(lexeme()) + "'");

    if (is_float) {
      double value = 0;
      if (!parse_double(digits, value)) return fail("float literal is out of range");
      return emit(TokenKind::Float, value);
    }
    const char* first_char = digits.data();
    const char* last_char = digits.data() + digits.size();
    int64_t value = 0;
    auto [ptr, ec] = std::from_chars(first_char, last_char, value, base);
    if (ec == std::errc::result_out_of_range)
      return fail("integer literal is too large (the maximum is 9223372036854775807)");
    if (ec != std::errc{} || ptr != last_char) return fail("invalid integer literal");
    emit(TokenKind::Int, value);
  }

  // ---------- Strings ----------

  // Reads string text up to the closing '"' or up to the next "${".
  // continuation is false after an opening '"', and true after the '}' that
  // closes an interpolation.
  void lex_string_part(bool continuation) {
    using K = TokenKind;
    std::string text;
    for (;;) {
      if (at_end()) return fail("unterminated string: missing closing '\"'");
      char c = peek();
      if (c == '"') {
        advance();
        return emit(continuation ? K::InterpEnd : K::String, std::move(text));
      }
      if (c == '\n')
        return fail("unterminated string: a string cannot contain a line break (use \\n)");
      if (c == '$' && peek(1) == '{') {
        size_t open_pos = pos_;
        uint32_t open_line = line_, open_col = col_;
        advance();
        advance();
        emit(continuation ? K::InterpMid : K::InterpStart, std::move(text));
        interps_.push_back({0, span_from(open_pos, open_line, open_col)});
        return;
      }
      if (c == '\\') {
        lex_escape(text);
        continue;
      }
      text += advance();
    }
  }

  void lex_escape(std::string& text) {
    size_t esc_pos = pos_;
    uint32_t esc_line = line_, esc_col = col_;
    auto bad = [&](std::string message) {
      error(span_from(esc_pos, esc_line, esc_col), std::move(message));
    };

    advance();             // the backslash
    if (at_end()) return;  // the caller reports the unterminated string
    if (peek() == '\n') return bad("a backslash at the end of a line is not a valid escape");

    char e = advance();
    switch (e) {
      case 'n': text += '\n'; return;
      case 't': text += '\t'; return;
      case 'r': text += '\r'; return;
      case '0': text += '\0'; return;
      case '\\': text += '\\'; return;
      case '"': text += '"'; return;
      case '$': text += '$'; return;
      case 'u': {
        // \u{XXXX}: 1 to 6 hex digits
        if (!match('{')) return bad("invalid unicode escape: expected \\u{XXXX}");
        uint32_t cp = 0;
        int count = 0;
        while (is_hex_digit(peek()) && count < 6) {
          cp = cp * 16 + static_cast<uint32_t>(hex_value(advance()));
          ++count;
        }
        if (count == 0 || !match('}')) return bad("invalid unicode escape: expected \\u{XXXX}");
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
          return bad("invalid unicode code point in escape");
        append_utf8(text, cp);
        return;
      }
      default:
        while (!at_end() && is_continuation_byte(peek())) advance();
        bad("unknown escape sequence '" + std::string(src_.substr(esc_pos, pos_ - esc_pos)) + "'");
        text += src_.substr(esc_pos + 1, pos_ - esc_pos - 1);
        return;
    }
  }
};

}  // namespace

LexResult lex(std::string_view source) { return Lexer(source).run(); }

}  // namespace orchid
