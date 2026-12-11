// openui_lang — lexer.hpp
// Token model and tokenizer for OpenUI Lang 1.0 (language.md §1.3).
// Lexing never fails: a character that matches no rule is skipped.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace openui {

// Token kinds mirror the grammar's terminals. `Type` is a PascalCase identifier and
// `Ident` a lowercase/underscore one; both may be references (language.md §1.3).
enum class TokenType {
  Newline,
  LParen,
  RParen,
  LBrack,
  RBrack,
  LBrace,
  RBrace,
  Comma,
  Colon,
  Equals,
  True,
  False,
  Null,
  Eof,
  Str,
  Num,
  Ident,
  Type,
  StateVar,    // $identifier — the value keeps the `$`
  Dot,
  Plus,
  Minus,
  Star,
  Slash,
  Percent,
  EqEq,
  NotEq,
  Greater,
  Less,
  GreaterEq,
  LessEq,
  And,
  Or,
  Not,
  Question,
  BuiltinCall, // @identifier — the value is the name without `@`
};

struct Token {
  TokenType t = TokenType::Eof;
  std::string sv;      // Str / Num source text / Ident / Type / StateVar / BuiltinCall
  double num = 0;      // Num value
  size_t start = 0;    // source offset, used for statement boundaries (§1.4)
};

// Tokenize an OpenUI Lang source string. Never throws.
std::vector<Token> tokenize(const std::string& src);

// True for a token that ends a value, which makes a following `-` a subtraction.
bool endsValue(const Token& tok);

} // namespace openui
