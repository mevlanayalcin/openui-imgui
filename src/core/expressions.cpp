// openui_lang — expressions.cpp
// Precedence-climbing expression parser (language.md §1.5). Calls are primary forms;
// member access and indexing are postfix; `? :` is the lowest precedence and
// right-associative.
#include <string>

#include "openui_lang/parser.hpp"
#include "openui_lang/schema.hpp"

namespace openui {
namespace {

constexpr int PREC_TERNARY = 1;
constexpr int PREC_OR = 2;
constexpr int PREC_AND = 3;
constexpr int PREC_EQ = 4;
constexpr int PREC_CMP = 5;
constexpr int PREC_ADD = 6;
constexpr int PREC_MUL = 7;
constexpr int PREC_UNARY = 8;

int infixPrec(TokenType t) {
  switch (t) {
    case TokenType::Question: return PREC_TERNARY;
    case TokenType::Or: return PREC_OR;
    case TokenType::And: return PREC_AND;
    case TokenType::EqEq:
    case TokenType::NotEq: return PREC_EQ;
    case TokenType::Greater:
    case TokenType::Less:
    case TokenType::GreaterEq:
    case TokenType::LessEq: return PREC_CMP;
    case TokenType::Plus:
    case TokenType::Minus: return PREC_ADD;
    case TokenType::Star:
    case TokenType::Slash:
    case TokenType::Percent: return PREC_MUL;
    case TokenType::Dot:
    case TokenType::LBrack: return 9;
    default: return 0;
  }
}

// The string a field or object key token spells.
std::string keyText(const Token& tok) {
  switch (tok.t) {
    case TokenType::Num: return jsNumberToString(tok.num);
    case TokenType::StateVar:
      return tok.sv.size() > 1 ? tok.sv.substr(1) : std::string();
    default: return tok.sv;
  }
}

bool isKeyToken(TokenType t) {
  return t == TokenType::Ident || t == TokenType::Str || t == TokenType::Type ||
         t == TokenType::Num || t == TokenType::StateVar;
}

} // namespace

ASTPtr parseExpression(const std::vector<Token>& tokens) {
  size_t pos = 0;
  const size_t n = tokens.size();

  auto cur = [&]() -> Token {
    if (pos < n) return tokens[pos];
    Token eof;
    eof.t = TokenType::Eof;
    return eof;
  };
  auto peekAt = [&](size_t k) -> Token {
    if (k < n) return tokens[k];
    Token eof;
    eof.t = TokenType::Eof;
    return eof;
  };
  auto adv = [&]() -> Token {
    Token t = cur();
    pos++;
    return t;
  };
  auto eat = [&](TokenType kind) {
    if (cur().t == kind) pos++;
  };

  std::function<ASTPtr()> parsePrefix;
  std::function<ASTPtr(int)> parseExpr;
  std::function<ASTPtr(ASTPtr)> parseInfix;
  std::function<ASTPtr()> parseComp;
  std::function<ASTPtr()> parseArr;
  std::function<ASTPtr()> parseObj;

  parseExpr = [&](int minPrec) -> ASTPtr {
    ASTPtr left = parsePrefix();
    while (infixPrec(cur().t) > minPrec) left = parseInfix(left);
    return left;
  };

  parseComp = [&]() -> ASTPtr {
    const Token nameTok = cur();
    const std::string name = nameTok.sv;
    const bool atPrefixed = nameTok.t == TokenType::BuiltinCall;
    adv();
    eat(TokenType::LParen);
    std::vector<ASTPtr> args;
    while (cur().t != TokenType::RParen && cur().t != TokenType::Eof) {
      args.push_back(parseExpr(0));
      if (cur().t == TokenType::Comma) adv();
    }
    eat(TokenType::RParen);
    ASTPtr call = mkComp(name, std::move(args), atPrefixed && !isBuiltinName(name));
    return call;
  };

  parseArr = [&]() -> ASTPtr {
    adv();
    std::vector<ASTPtr> els;
    while (cur().t != TokenType::RBrack && cur().t != TokenType::Eof) {
      els.push_back(parseExpr(0));
      if (cur().t == TokenType::Comma) adv();
    }
    eat(TokenType::RBrack);
    return mkArr(std::move(els));
  };

  parseObj = [&]() -> ASTPtr {
    adv();
    std::vector<std::pair<std::string, ASTPtr>> entries;
    while (cur().t != TokenType::RBrace && cur().t != TokenType::Eof) {
      const Token kt = cur();
      std::string key;
      if (isKeyToken(kt.t)) {
        key = keyText(kt);
        adv();
      } else {
        adv();
        key = "?";
      }
      eat(TokenType::Colon);
      entries.emplace_back(key, parseExpr(0));
      if (cur().t == TokenType::Comma) adv();
    }
    eat(TokenType::RBrace);
    return mkObj(std::move(entries));
  };

  parsePrefix = [&]() -> ASTPtr {
    const Token tok = cur();
    switch (tok.t) {
      case TokenType::Str:
        adv();
        return mkStr(tok.sv);
      case TokenType::Num:
        adv();
        return mkNum(tok.num);
      case TokenType::True:
        adv();
        return mkBool(true);
      case TokenType::False:
        adv();
        return mkBool(false);
      case TokenType::Null:
        adv();
        return mkNull();
      case TokenType::LBrack:
        return parseArr();
      case TokenType::LBrace:
        return parseObj();
      case TokenType::StateVar: {
        const std::string name = tok.sv;
        adv();
        if (cur().t == TokenType::Equals) {
          adv();
          ASTPtr value = parseExpr(0);
          auto assign = std::make_shared<ASTNode>();
          assign->k = NodeKind::Assign;
          assign->name = name;
          assign->a = std::move(value);
          return assign;
        }
        auto ref = std::make_shared<ASTNode>();
        ref->k = NodeKind::StateRef;
        ref->name = name;
        return ref;
      }
      case TokenType::Type: {
        const std::string name = tok.sv;
        if (peekAt(pos + 1).t == TokenType::LParen && (!isBuiltinName(name) || name == "Action"))
          return parseComp();
        adv();
        return mkRef(name);
      }
      case TokenType::BuiltinCall: {
        if (peekAt(pos + 1).t == TokenType::LParen) return parseComp();
        adv();
        return mkRef(tok.sv);
      }
      case TokenType::Ident:
        adv();
        return mkRef(tok.sv);
      case TokenType::Not:
        adv();
        return mkUnary("!", parseExpr(PREC_UNARY));
      case TokenType::Minus:
        adv();
        return mkUnary("-", parseExpr(PREC_UNARY));
      case TokenType::LParen: {
        adv();
        ASTPtr inner = parseExpr(0);
        eat(TokenType::RParen);
        return inner;
      }
      default:
        adv();
        return mkNull();
    }
  };

  parseInfix = [&](ASTPtr left) -> ASTPtr {
    const Token tok = cur();
    switch (tok.t) {
      case TokenType::Plus: adv(); return mkBinOp("+", left, parseExpr(PREC_ADD));
      case TokenType::Minus: adv(); return mkBinOp("-", left, parseExpr(PREC_ADD));
      case TokenType::Star: adv(); return mkBinOp("*", left, parseExpr(PREC_MUL));
      case TokenType::Slash: adv(); return mkBinOp("/", left, parseExpr(PREC_MUL));
      case TokenType::Percent: adv(); return mkBinOp("%", left, parseExpr(PREC_MUL));
      case TokenType::EqEq: adv(); return mkBinOp("==", left, parseExpr(PREC_EQ));
      case TokenType::NotEq: adv(); return mkBinOp("!=", left, parseExpr(PREC_EQ));
      case TokenType::Greater: adv(); return mkBinOp(">", left, parseExpr(PREC_CMP));
      case TokenType::Less: adv(); return mkBinOp("<", left, parseExpr(PREC_CMP));
      case TokenType::GreaterEq: adv(); return mkBinOp(">=", left, parseExpr(PREC_CMP));
      case TokenType::LessEq: adv(); return mkBinOp("<=", left, parseExpr(PREC_CMP));
      case TokenType::And: adv(); return mkBinOp("&&", left, parseExpr(PREC_AND));
      case TokenType::Or: adv(); return mkBinOp("||", left, parseExpr(PREC_OR));
      case TokenType::Question: {
        adv();
        ASTPtr thenV = parseExpr(0);
        eat(TokenType::Colon);
        ASTPtr elseV = parseExpr(0);
        return mkTernary(left, thenV, elseV);
      }
      case TokenType::Dot: {
        adv();
        const Token fieldTok = cur();
        std::string field;
        if (isKeyToken(fieldTok.t)) {
          field = keyText(fieldTok);
          adv();
        } else {
          adv();
          field = "?";
        }
        return mkMember(left, field);
      }
      case TokenType::LBrack: {
        adv();
        ASTPtr index = parseExpr(0);
        eat(TokenType::RBrack);
        return mkIndex(left, index);
      }
      default:
        return left;
    }
  };

  return parseExpr(0);
}

} // namespace openui
