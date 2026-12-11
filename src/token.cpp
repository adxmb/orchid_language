#include "orchid/token.hpp"

namespace orchid {

std::string_view to_string(TokenKind kind) {
  switch (kind) {
    case TokenKind::Int: return "INT";
    case TokenKind::Float: return "FLOAT";
    case TokenKind::String: return "STRING";
    case TokenKind::InterpStart: return "INTERP_START";
    case TokenKind::InterpMid: return "INTERP_MID";
    case TokenKind::InterpEnd: return "INTERP_END";
    case TokenKind::Ident: return "IDENT";
    case TokenKind::Constructor: return "CONSTRUCTOR";
    case TokenKind::TyVar: return "TYVAR";
    case TokenKind::Underscore: return "'_'";
    case TokenKind::KwLet: return "'let'";
    case TokenKind::KwMut: return "'mut'";
    case TokenKind::KwIn: return "'in'";
    case TokenKind::KwFn: return "'fn'";
    case TokenKind::KwIf: return "'if'";
    case TokenKind::KwThen: return "'then'";
    case TokenKind::KwElse: return "'else'";
    case TokenKind::KwMatch: return "'match'";
    case TokenKind::KwWith: return "'with'";
    case TokenKind::KwWhen: return "'when'";
    case TokenKind::KwType: return "'type'";
    case TokenKind::KwOf: return "'of'";
    case TokenKind::KwImport: return "'import'";
    case TokenKind::KwLazy: return "'lazy'";
    case TokenKind::KwTrue: return "'true'";
    case TokenKind::KwFalse: return "'false'";
    case TokenKind::KwNot: return "'not'";
    case TokenKind::KwMod: return "'mod'";
    case TokenKind::LParen: return "'('";
    case TokenKind::RParen: return "')'";
    case TokenKind::LBracket: return "'['";
    case TokenKind::RBracket: return "']'";
    case TokenKind::LBrace: return "'{'";
    case TokenKind::RBrace: return "'}'";
    case TokenKind::Comma: return "','";
    case TokenKind::Dot: return "'.'";
    case TokenKind::Colon: return "':'";
    case TokenKind::Semi: return "';'";
    case TokenKind::SemiSemi: return "';;'";
    case TokenKind::Question: return "'?'";
    case TokenKind::Bar: return "'|'";
    case TokenKind::Arrow: return "'->'";
    case TokenKind::Equal: return "'='";
    case TokenKind::EqEq: return "'=='";
    case TokenKind::NotEq: return "'<>'";
    case TokenKind::Less: return "'<'";
    case TokenKind::Greater: return "'>'";
    case TokenKind::LessEq: return "'<='";
    case TokenKind::GreaterEq: return "'>='";
    case TokenKind::ColonEq: return "':='";
    case TokenKind::ColonColon: return "'::'";
    case TokenKind::PipeRight: return "'|>'";
    case TokenKind::Compose: return "'>>'";
    case TokenKind::OrOr: return "'||'";
    case TokenKind::AndAnd: return "'&&'";
    case TokenKind::At: return "'@'";
    case TokenKind::Caret: return "'^'";
    case TokenKind::Plus: return "'+'";
    case TokenKind::Minus: return "'-'";
    case TokenKind::Star: return "'*'";
    case TokenKind::Slash: return "'/'";
    case TokenKind::Bang: return "'!'";
    case TokenKind::Error: return "ERROR";
    case TokenKind::Eof: return "EOF";
  }
  return "?";
}

}  // namespace orchid
