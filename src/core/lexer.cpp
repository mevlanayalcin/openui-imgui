// openui_lang — lexer.cpp
// Tokenizer for OpenUI Lang 1.0. Mirrors language.md §1.3 exactly:
// strings close implicitly when unterminated, a `-` after a value is subtraction,
// `.` is part of a number only before a digit, and unmatched characters are skipped.
#include "openui_lang/lexer.hpp"

#include <cstdlib>

namespace openui {
namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isAlphaStart(char c) { return isAlpha(c) || c == '_'; }
bool isIdentChar(char c) { return isAlpha(c) || isDigit(c) || c == '_'; }

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

void appendUtf8(std::string& out, unsigned cp) {
  if (cp < 0x80) {
    out += (char)cp;
  } else if (cp < 0x800) {
    out += (char)(0xC0 | (cp >> 6));
    out += (char)(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += (char)(0xE0 | (cp >> 12));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  } else {
    out += (char)(0xF0 | (cp >> 18));
    out += (char)(0x80 | ((cp >> 12) & 0x3F));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  }
}

// Decode a double-quoted literal the way JSON.parse does, including its rejection of
// raw control characters, so an escape the client cannot read falls back to raw text.
// `raw` holds the opening quote and, when `closed`, the closing quote.
bool decodeDoubleQuoted(const std::string& raw, bool closed, std::string& out) {
  out.clear();
  const size_t end = raw.size();
  size_t i = 1;
  while (i < end) {
    char c = raw[i];
    if (c == '"') {
      i++;
      return closed && i == end;
    }
    if ((unsigned char)c < 0x20) return false; // JSON.parse rejects raw control characters
    if (c != '\\') {
      out += c;
      i++;
      continue;
    }
    if (i + 1 >= end) return false; // dangling backslash
    char e = raw[i + 1];
    switch (e) {
      case '"': out += '"'; i += 2; break;
      case '\\': out += '\\'; i += 2; break;
      case '/': out += '/'; i += 2; break;
      case 'b': out += '\b'; i += 2; break;
      case 'f': out += '\f'; i += 2; break;
      case 'n': out += '\n'; i += 2; break;
      case 'r': out += '\r'; i += 2; break;
      case 't': out += '\t'; i += 2; break;
      case 'u': {
        if (i + 6 > end) return false;
        unsigned cp = 0;
        for (int k = 0; k < 4; k++) {
          int d = hexDigit(raw[i + 2 + k]);
          if (d < 0) return false;
          cp = cp * 16 + (unsigned)d;
        }
        i += 6;
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= end && raw[i] == '\\' && raw[i + 1] == 'u') {
          unsigned lo = 0;
          bool ok = true;
          for (int k = 0; k < 4; k++) {
            int d = hexDigit(raw[i + 2 + k]);
            if (d < 0) { ok = false; break; }
            lo = lo * 16 + (unsigned)d;
          }
          if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
            i += 6;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          }
        }
        appendUtf8(out, cp);
        break;
      }
      default: return false;
    }
  }
  return false; // still open
}

// Strip one leading and one trailing quote from a raw literal (the fallback path).
std::string stripQuotes(const std::string& raw) {
  size_t b = (raw.size() > 0 && raw[0] == '"') ? 1 : 0;
  size_t e = raw.size();
  if (e > b && raw[e - 1] == '"') e--;
  return raw.substr(b, e - b);
}

} // namespace

bool endsValue(const Token& tok) {
  switch (tok.t) {
    case TokenType::Num:
    case TokenType::Str:
    case TokenType::Ident:
    case TokenType::Type:
    case TokenType::RParen:
    case TokenType::RBrack:
    case TokenType::True:
    case TokenType::False:
    case TokenType::Null:
    case TokenType::StateVar:
    case TokenType::BuiltinCall:
      return true;
    default:
      return false;
  }
}

std::vector<Token> tokenize(const std::string& src) {
  std::vector<Token> tokens;
  size_t i = 0;
  const size_t n = src.size();

  auto push = [&](TokenType t, size_t at) {
    Token tok;
    tok.t = t;
    tok.start = at;
    tokens.push_back(std::move(tok));
  };
  auto pushVal = [&](TokenType t, std::string v, size_t at) {
    Token tok;
    tok.t = t;
    tok.sv = std::move(v);
    tok.start = at;
    tokens.push_back(std::move(tok));
  };

  while (i < n) {
    // Horizontal whitespace is not significant; newlines are.
    while (i < n && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r')) i++;
    if (i >= n) break;

    const char c = src[i];

    if (c == '\n') { push(TokenType::Newline, i); i++; continue; }
    if (c == '(') { push(TokenType::LParen, i); i++; continue; }
    if (c == ')') { push(TokenType::RParen, i); i++; continue; }
    if (c == '[') { push(TokenType::LBrack, i); i++; continue; }
    if (c == ']') { push(TokenType::RBrack, i); i++; continue; }
    if (c == '{') { push(TokenType::LBrace, i); i++; continue; }
    if (c == '}') { push(TokenType::RBrace, i); i++; continue; }
    if (c == ',') { push(TokenType::Comma, i); i++; continue; }
    if (c == ':') { push(TokenType::Colon, i); i++; continue; }

    if (c == '=') {
      if (i + 1 < n && src[i + 1] == '=') { push(TokenType::EqEq, i); i += 2; }
      else { push(TokenType::Equals, i); i++; }
      continue;
    }
    if (c == '!') {
      if (i + 1 < n && src[i + 1] == '=') { push(TokenType::NotEq, i); i += 2; }
      else { push(TokenType::Not, i); i++; }
      continue;
    }
    if (c == '>') {
      if (i + 1 < n && src[i + 1] == '=') { push(TokenType::GreaterEq, i); i += 2; }
      else { push(TokenType::Greater, i); i++; }
      continue;
    }
    if (c == '<') {
      if (i + 1 < n && src[i + 1] == '=') { push(TokenType::LessEq, i); i += 2; }
      else { push(TokenType::Less, i); i++; }
      continue;
    }
    if (c == '&') {
      push(TokenType::And, i);
      i += (i + 1 < n && src[i + 1] == '&') ? 2 : 1;
      continue;
    }
    if (c == '|') {
      push(TokenType::Or, i);
      i += (i + 1 < n && src[i + 1] == '|') ? 2 : 1;
      continue;
    }
    if (c == '.') { push(TokenType::Dot, i); i++; continue; }
    if (c == '?') { push(TokenType::Question, i); i++; continue; }
    if (c == '+') { push(TokenType::Plus, i); i++; continue; }
    if (c == '*') { push(TokenType::Star, i); i++; continue; }

    // Line comments: `//` or `#` to the end of the line.
    if (c == '#' || (c == '/' && i + 1 < n && src[i + 1] == '/')) {
      while (i < n && src[i] != '\n') i++;
      continue;
    }
    if (c == '/') { push(TokenType::Slash, i); i++; continue; }
    if (c == '%') { push(TokenType::Percent, i); i++; continue; }

    // Double-quoted string (§1.3): JSON escapes; unterminated at end of buffer is closed.
    if (c == '"') {
      const size_t start = i;
      i++;
      bool closed = false;
      while (i < n) {
        if (src[i] == '\\') {
          i += 2;
        } else if (src[i] == '"') {
          i++;
          closed = true;
          break;
        } else {
          i++;
        }
      }
      if (i > n) i = n;
      const std::string raw = src.substr(start, i - start);
      std::string decoded;
      if (decodeDoubleQuoted(raw, closed, decoded)) {
        pushVal(TokenType::Str, decoded, start);
      } else {
        pushVal(TokenType::Str, stripQuotes(raw), start);
      }
      continue;
    }

    // Single-quoted string: only \' \\ \n \t are escapes; anything else is kept as is.
    if (c == '\'') {
      const size_t start = i;
      i++;
      std::string result;
      while (i < n) {
        if (src[i] == '\\') {
          i++;
          if (i < n) {
            char esc = src[i];
            if (esc == '\'') result += '\'';
            else if (esc == '\\') result += '\\';
            else if (esc == 'n') result += '\n';
            else if (esc == 't') result += '\t';
            else result += esc;
            i++;
          }
        } else if (src[i] == '\'') {
          i++;
          break;
        } else {
          result += src[i];
          i++;
        }
      }
      pushVal(TokenType::Str, result, start);
      continue;
    }

    // `-`: a negative literal only when no value precedes it and a digit follows.
    if (c == '-') {
      const bool afterValue = !tokens.empty() && endsValue(tokens.back());
      if (afterValue || i + 1 >= n || !isDigit(src[i + 1])) {
        push(TokenType::Minus, i);
        i++;
        continue;
      }
    }

    if (isDigit(c) || (c == '-' && i + 1 < n && isDigit(src[i + 1]))) {
      const size_t start = i;
      if (src[i] == '-') i++;
      while (i < n && isDigit(src[i])) i++;
      if (i + 1 < n && src[i] == '.' && isDigit(src[i + 1])) {
        i++;
        while (i < n && isDigit(src[i])) i++;
      }
      if (i < n && (src[i] == 'e' || src[i] == 'E')) {
        i++;
        if (i < n && (src[i] == '+' || src[i] == '-')) i++;
        while (i < n && isDigit(src[i])) i++;
      }
      Token tok;
      tok.t = TokenType::Num;
      tok.start = start;
      tok.sv = src.substr(start, i - start);
      // A dangling exponent is not a usable number (implementation-defined in 1.0): 0.
      char* endp = nullptr;
      tok.num = std::strtod(tok.sv.c_str(), &endp);
      if (endp == nullptr || *endp != '\0') tok.num = 0;
      tokens.push_back(std::move(tok));
      continue;
    }

    if (c == '$' && i + 1 < n && isAlphaStart(src[i + 1])) {
      const size_t start = i;
      i++;
      while (i < n && isIdentChar(src[i])) i++;
      pushVal(TokenType::StateVar, src.substr(start, i - start), start);
      continue;
    }

    if (isAlphaStart(c)) {
      const size_t start = i;
      while (i < n && isIdentChar(src[i])) i++;
      const std::string word = src.substr(start, i - start);
      if (word == "true") { pushVal(TokenType::True, word, start); continue; }
      if (word == "false") { pushVal(TokenType::False, word, start); continue; }
      if (word == "null") { pushVal(TokenType::Null, word, start); continue; }
      pushVal(isAlpha(c) && c >= 'A' && c <= 'Z' ? TokenType::Type : TokenType::Ident, word, start);
      continue;
    }

    if (c == '@' && i + 1 < n && isAlphaStart(src[i + 1])) {
      i++;
      const size_t start = i;
      while (i < n && isIdentChar(src[i])) i++;
      pushVal(TokenType::BuiltinCall, src.substr(start, i - start), start);
      continue;
    }

    i++; // any other character is skipped: lexing never fails
  }

  Token eof;
  eof.t = TokenType::Eof;
  eof.start = n;
  tokens.push_back(std::move(eof));
  return tokens;
}

} // namespace openui
