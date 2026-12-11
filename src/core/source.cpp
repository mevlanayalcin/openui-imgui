// openui_lang — source.cpp
// Source preparation (language.md §1.2), implicit closing (§4 rule 2), and the
// statement splitter (§1.4). The batch parser, the streaming parser and the edit
// merge all share these functions so their statement boundaries agree byte for byte.
#include <algorithm>
#include <cctype>

#include "openui_lang/parser.hpp"

namespace openui {
namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }
bool isIdentChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
bool isAlphaStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

// `^\s*\$?[A-Za-z_]\w*\s*=(?!=)` — text that starts an OpenUI Lang statement.
bool statementStart(const std::string& line) {
  size_t i = 0;
  while (i < line.size() && isSpace(line[i])) i++;
  if (i < line.size() && line[i] == '$') i++;
  if (i >= line.size() || !isAlphaStart(line[i])) return false;
  i++;
  while (i < line.size() && isIdentChar(line[i])) i++;
  while (i < line.size() && isSpace(line[i])) i++;
  if (i >= line.size() || line[i] != '=') return false;
  if (i + 1 < line.size() && line[i + 1] == '=') return false;
  return true;
}

// `^[ \t]*```[ \t]*([\w.+-]*)[ \t]*(.*?)[ \t]*\r?$`
struct FenceLine {
  bool matched = false;
  std::string tag;
  std::string rest;
};

FenceLine matchFenceLine(const std::string& line) {
  FenceLine out;
  size_t i = 0;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
  if (i + 2 >= line.size() || line[i] != '`' || line[i + 1] != '`' || line[i + 2] != '`')
    return out;
  i += 3;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
  size_t tagStart = i;
  while (i < line.size()) {
    char c = line[i];
    if (isIdentChar(c) || c == '.' || c == '+' || c == '-') i++;
    else break;
  }
  out.tag = line.substr(tagStart, i - tagStart);
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
  std::string rest = line.substr(i);
  while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t')) rest.pop_back();
  if (!rest.empty() && rest.back() == '\r') rest.pop_back();
  out.rest = rest;
  out.matched = true;
  return out;
}

// String and bracket state after a line of code.
struct ScanState {
  bool open = false;
  int depth = 0;
};

void scanCode(const std::string& line, ScanState& state) {
  for (size_t i = 0; i < line.size(); i++) {
    const char c = line[i];
    if (state.open) {
      if (c == '\\') i++;
      else if (c == '"') state.open = false;
    } else if (c == '"') {
      state.open = true;
    } else if (c == '(' || c == '[' || c == '{') {
      state.depth++;
    } else if ((c == ')' || c == ']' || c == '}') && state.depth > 0) {
      state.depth--;
    }
  }
}

std::vector<std::string> splitLines(const std::string& text) {
  std::vector<std::string> lines;
  std::string cur;
  for (char c : text) {
    if (c == '\n') {
      lines.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  lines.push_back(cur);
  return lines;
}

std::string joinLines(const std::vector<std::string>& lines) {
  std::string out;
  for (size_t i = 0; i < lines.size(); i++) {
    if (i) out += '\n';
    out += lines[i];
  }
  return out;
}

std::string trimCopy(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e && isSpace(s[b])) b++;
  while (e > b && isSpace(s[e - 1])) e--;
  return s.substr(b, e - b);
}

bool isBlank(const std::string& s) { return trimCopy(s).empty(); }

// Code on a fence opener's line (```openui root = ... or ```root = ...), or none.
bool openerCode(const std::string& tag, const std::string& rest, std::string& out) {
  if (statementStart(rest)) {
    out = rest;
    return true;
  }
  if (!tag.empty() && rest.size() >= 1 && rest[0] == '=' &&
      !(rest.size() >= 2 && rest[1] == '=')) {
    out = tag + " " + rest;
    return true;
  }
  return false;
}

// Whether a block's first code line (after blank and comment lines) starts a statement.
bool startsProgram(const std::string& block) {
  std::vector<std::string> lines = splitLines(block);
  size_t i = 0;
  while (i < lines.size()) {
    const std::string& l = lines[i];
    size_t k = 0;
    while (k < l.size() && isSpace(l[k])) k++;
    const bool comment = k < l.size() && (l.compare(k, 2, "//") == 0 || l[k] == '#');
    if (!comment) break;
    i++;
  }
  std::string rest;
  for (; i < lines.size(); i++) {
    if (!rest.empty()) rest += '\n';
    rest += lines[i];
  }
  return statementStart(rest);
}

} // namespace

std::string stripFences(const std::string& input) {
  if (input.find("```") == std::string::npos) return input;
  std::vector<std::string> blocks;
  std::vector<std::string> outside;
  std::vector<std::string>* body = nullptr;
  std::vector<std::string> scriptBody; // storage while `body` points here
  std::vector<std::string> fenceBody;
  bool script = false;
  ScanState scan;

  for (const std::string& line : splitLines(input)) {
    FenceLine fence;
    if (!scan.open) fence = matchFenceLine(line);
    if (!fence.matched) {
      if (script) continue;
      (body != nullptr ? *body : outside).push_back(line);
      if (scan.open || scan.depth > 0 || body != nullptr || statementStart(line)) {
        scanCode(line, scan);
      }
      continue;
    }
    scan.depth = 0; // a fence line ends any statement
    if (body != nullptr) {
      if (!script) blocks.push_back(joinLines(*body));
      body = nullptr;
      script = false;
      continue;
    }
    if (fence.rest.find("```") != std::string::npos) continue; // inline code in prose
    std::string code;
    const bool hasCode = openerCode(fence.tag, fence.rest, code);
    std::string lowTag = fence.tag;
    std::transform(lowTag.begin(), lowTag.end(), lowTag.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    script = lowTag == "openui-js";
    if (hasCode) {
      fenceBody.clear();
      fenceBody.push_back(code);
      body = &fenceBody;
    } else {
      scriptBody.clear();
      body = &scriptBody;
    }
  }
  if (body != nullptr && !script) blocks.push_back(joinLines(*body));

  bool anyStarts = false;
  for (const auto& b : blocks)
    if (startsProgram(b)) { anyStarts = true; break; }
  if (anyStarts) return joinLines(blocks);

  bool unfenced = false;
  for (const auto& l : outside)
    if (statementStart(l)) { unfenced = true; break; }
  bool allBlank = true;
  for (const auto& b : blocks)
    if (!isBlank(b)) { allBlank = false; break; }
  return (unfenced || allBlank) ? joinLines(outside) : joinLines(blocks);
}

std::string stripComments(const std::string& input) {
  char inStr = 0; // '"' or '\'' while inside a string
  std::vector<std::string> out;
  for (const std::string& line : splitLines(input)) {
    bool cut = false;
    for (size_t i = 0; i < line.size(); i++) {
      const char c = line[i];
      if (inStr) {
        if (c == '\\' && i + 1 < line.size()) {
          i++;
          continue;
        }
        if (c == inStr) inStr = 0;
        continue;
      }
      if (c == '"' || c == '\'') {
        inStr = c;
        continue;
      }
      if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') {
        std::string head = line.substr(0, i);
        while (!head.empty() && isSpace(head.back())) head.pop_back();
        out.push_back(head);
        cut = true;
        break;
      }
      if (c == '#') {
        std::string head = line.substr(0, i);
        while (!head.empty() && isSpace(head.back())) head.pop_back();
        out.push_back(head);
        cut = true;
        break;
      }
    }
    if (!cut) out.push_back(line);
  }
  return joinLines(out);
}

std::string trimText(const std::string& s) { return trimCopy(s); }

std::string trimEndText(const std::string& s) {
  size_t e = s.size();
  while (e > 0 && isSpace(s[e - 1])) e--;
  return s.substr(0, e);
}

std::string trailingStateRef(const std::string& text) {
  size_t end = text.size();
  size_t start = end;
  while (start > 0 && isIdentChar(text[start - 1])) start--;
  if (start == end) return std::string();
  if (start == 0 || text[start - 1] != '$') return std::string();
  return text.substr(start - 1);
}

bool containsCompleteRef(const std::string& text, const std::string& ref) {
  if (ref.empty()) return false;
  size_t pos = 0;
  while ((pos = text.find(ref, pos)) != std::string::npos) {
    const size_t after = pos + ref.size();
    if (after >= text.size() || !isIdentChar(text[after])) return true;
    pos = after;
  }
  return false;
}

std::string preprocess(const std::string& input) {
  return trimCopy(stripComments(stripFences(trimCopy(input))));
}

AutoCloseResult autoClose(const std::string& input) {
  std::vector<char> stack;
  char inStr = 0;
  bool esc = false;
  for (size_t i = 0; i < input.size(); i++) {
    const char c = input[i];
    if (esc) {
      esc = false;
      continue;
    }
    if (c == '\\' && inStr) {
      esc = true;
      continue;
    }
    if (inStr) {
      if (c == inStr) inStr = 0;
      continue;
    }
    if (c == '"' || c == '\'') {
      inStr = c;
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      stack.push_back(c);
    } else if (c == ')' && !stack.empty() && stack.back() == '(') {
      stack.pop_back();
    } else if (c == ']' && !stack.empty() && stack.back() == '[') {
      stack.pop_back();
    } else if (c == '}' && !stack.empty() && stack.back() == '{') {
      stack.pop_back();
    }
  }

  AutoCloseResult result;
  if (inStr == 0 && stack.empty()) {
    result.text = input;
    result.wasIncomplete = false;
    return result;
  }
  result.text = input;
  if (inStr) {
    if (esc) result.text += '\\';
    result.text += inStr;
  }
  for (size_t j = stack.size(); j > 0; j--) {
    result.text += stack[j - 1] == '(' ? ')' : stack[j - 1] == '[' ? ']' : '}';
  }
  result.wasIncomplete = true;
  return result;
}

std::vector<RawStmt> splitStatements(const std::vector<Token>& tokens) {
  std::vector<RawStmt> stmts;
  size_t pos = 0;
  const size_t n = tokens.size();

  while (pos < n) {
    while (pos < n && tokens[pos].t == TokenType::Newline) pos++;
    if (pos >= n || tokens[pos].t == TokenType::Eof) break;

    const Token tok = tokens[pos];
    if (tok.t != TokenType::Ident && tok.t != TokenType::Type && tok.t != TokenType::StateVar) {
      while (pos < n && tokens[pos].t != TokenType::Newline && tokens[pos].t != TokenType::Eof) pos++;
      continue;
    }
    const std::string id = tok.sv;
    const TokenType idType = tok.t;
    pos++;

    if (pos >= n || tokens[pos].t != TokenType::Equals) {
      while (pos < n && tokens[pos].t != TokenType::Newline && tokens[pos].t != TokenType::Eof) pos++;
      continue;
    }
    pos++;

    std::vector<Token> expr;
    int depth = 0;
    int ternaryDepth = 0;
    while (pos < n && tokens[pos].t != TokenType::Eof) {
      const TokenType tt = tokens[pos].t;
      if (tt == TokenType::Newline && depth <= 0 && ternaryDepth <= 0) {
        size_t peek = pos + 1;
        while (peek < n && tokens[peek].t == TokenType::Newline) peek++;
        const TokenType nextT = peek < n ? tokens[peek].t : TokenType::Eof;
        if (nextT == TokenType::Question ||
            (nextT == TokenType::Colon && ternaryDepth > 0)) {
          pos++; // ternary continuation: the statement runs past this newline
          continue;
        }
        break;
      }
      if (tt == TokenType::Newline) {
        pos++;
        continue;
      }
      if (tt == TokenType::LParen || tt == TokenType::LBrack || tt == TokenType::LBrace) depth++;
      else if ((tt == TokenType::RParen || tt == TokenType::RBrack || tt == TokenType::RBrace) &&
               depth > 0)
        depth--;
      else if (tt == TokenType::Question && depth == 0) ternaryDepth++;
      else if (tt == TokenType::Colon && depth == 0 && ternaryDepth > 0) ternaryDepth--;
      expr.push_back(tokens[pos]);
      pos++;
    }

    if (!expr.empty()) {
      RawStmt stmt;
      stmt.id = id;
      stmt.idType = idType;
      stmt.tokens = std::move(expr);
      stmt.start = tok.start;
      if (pos < n) {
        stmt.end = tokens[pos].start;
        stmt.hasEnd = true;
      }
      stmts.push_back(std::move(stmt));
    }
  }
  return stmts;
}

} // namespace openui
