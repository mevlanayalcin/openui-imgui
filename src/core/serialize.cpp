// openui_lang — serialize.cpp
// A rendered tree back to source text (language.md §9.2). The `*-roundtrip-*` conformance
// cases serialize the rendered tree, parse it again, and expect the same root.
#include <set>
#include <string>

#include "openui_lang/parser.hpp"
#include "openui_lang/schema.hpp"
#include "openui_lang/value.hpp"

namespace openui {
namespace {

int precedenceOf(const std::string& op) {
  if (op == "||") return 2;
  if (op == "&&") return 3;
  if (op == "==" || op == "!=") return 4;
  if (op == ">" || op == "<" || op == ">=" || op == "<=") return 5;
  if (op == "+" || op == "-") return 6;
  if (op == "*" || op == "/" || op == "%") return 7;
  return 0;
}

bool isPlainKey(const std::string& key) {
  if (key.empty()) return false;
  const char first = key[0];
  const bool alpha = (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z') ||
                     first == '_' || first == '$';
  if (!alpha) return false;
  for (char c : key) {
    const bool ident = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '_' || c == '$';
    if (!ident) return false;
  }
  return true;
}

class StatementCollector {
public:
  bool has(const std::string& id) const { return registered_.count(id) != 0; }
  void registerStatement(const std::string& id, const std::string& text) {
    if (registered_.count(id)) return;
    registered_.insert(id);
    statements_.emplace_back(id, text);
  }
  const std::vector<std::pair<std::string, std::string>>& statements() const { return statements_; }

private:
  std::vector<std::pair<std::string, std::string>> statements_;
  std::set<std::string> registered_;
};

std::string serializeValue(const Value& value, const ParamMap& cat, StatementCollector& collector);

std::string serializeElementExpr(const Value& value, const ParamMap& cat,
                                 StatementCollector& collector) {
  auto el = value.asElement();
  if (!el) return "null";
  const ComponentDef* def = cat.components.find(el->typeName);
  if (def) {
    std::vector<std::string> args;
    std::vector<bool> required;
    for (const auto& param : def->params) {
      const Value* prop = nullptr;
      for (const auto& kv : el->props)
        if (kv.first == param.name) prop = &kv.second;
      args.push_back(prop ? serializeValue(*prop, cat, collector) : std::string("null"));
      required.push_back(param.required);
    }
    while (!args.empty() && args.back() == "null" && !required.back()) {
      args.pop_back();
      required.pop_back();
    }
    std::string out = el->typeName + "(";
    for (size_t i = 0; i < args.size(); i++) {
      if (i) out += ", ";
      out += args[i];
    }
    out += ")";
    return out;
  }
  std::vector<std::string> args;
  for (const auto& kv : el->props) args.push_back(serializeValue(kv.second, cat, collector));
  std::string out = el->typeName + "(";
  for (size_t i = 0; i < args.size(); i++) {
    if (i) out += ", ";
    out += args[i];
  }
  out += ")";
  return out;
}

std::string serializeElementValue(const Value& value, const ParamMap& cat,
                                  StatementCollector& collector) {
  auto el = value.asElement();
  if (!el) return "null";
  if (el->statementId && !el->statementId->empty()) {
    const std::string& id = *el->statementId;
    if (!collector.has(id)) {
      const std::string expr = serializeElementExpr(value, cat, collector);
      collector.registerStatement(id, id + " = " + expr);
    }
    return id;
  }
  return serializeElementExpr(value, cat, collector);
}

std::string serializeAST(const ASTNode& node, const ParamMap& cat);

std::string operandOf(const ASTNode& node, int min, const ParamMap& cat) {
  const std::string inner = serializeAST(node, cat);
  int prec = 10;
  if (node.k == NodeKind::Ternary) prec = 1;
  else if (node.k == NodeKind::BinOp) prec = precedenceOf(node.op);
  else if (node.k == NodeKind::UnaryOp) prec = 8;
  return prec < min ? "(" + inner + ")" : inner;
}

std::string serializeAST(const ASTNode& node, const ParamMap& cat) {
  switch (node.k) {
    case NodeKind::Str: return jsonSerialize(Value::string(node.str));
    case NodeKind::Num: return jsNumberToString(node.num);
    case NodeKind::Bool: return node.boolean ? "true" : "false";
    case NodeKind::Null: return "null";
    case NodeKind::Ph: return node.name;
    case NodeKind::StateRef: return node.name;
    case NodeKind::RuntimeRef: return node.name;
    case NodeKind::Ref: return node.name;
    case NodeKind::Arr: {
      std::string out = "[";
      for (size_t i = 0; i < node.args.size(); i++) {
        if (i) out += ", ";
        if (node.args[i]) out += serializeAST(*node.args[i], cat);
      }
      out += "]";
      return out;
    }
    case NodeKind::Obj: {
      std::string out = "{";
      for (size_t i = 0; i < node.entries.size(); i++) {
        if (i) out += ", ";
        const std::string& key = node.entries[i].first;
        out += isPlainKey(key) ? key : jsonSerialize(Value::string(key));
        out += ": ";
        if (node.entries[i].second) out += serializeAST(*node.entries[i].second, cat);
      }
      out += "}";
      return out;
    }
    case NodeKind::BinOp: {
      const int prec = precedenceOf(node.op);
      std::string out;
      if (node.a) out += operandOf(*node.a, prec, cat);
      out += " " + node.op + " ";
      if (node.b) out += operandOf(*node.b, prec + 1, cat);
      return out;
    }
    case NodeKind::UnaryOp: {
      std::string out = node.op;
      if (node.a) out += operandOf(*node.a, 8, cat);
      return out;
    }
    case NodeKind::Ternary: {
      std::string out;
      if (node.a) out += operandOf(*node.a, 2, cat);
      out += " ? ";
      if (node.b) out += operandOf(*node.b, 2, cat);
      out += " : ";
      if (node.c) out += operandOf(*node.c, 2, cat);
      return out;
    }
    case NodeKind::Member: {
      std::string out;
      if (node.a) out += operandOf(*node.a, 9, cat);
      out += "." + node.name;
      return out;
    }
    case NodeKind::Index: {
      std::string out;
      if (node.a) out += operandOf(*node.a, 9, cat);
      out += "[";
      if (node.b) out += serializeAST(*node.b, cat);
      out += "]";
      return out;
    }
    case NodeKind::Assign: {
      std::string out = node.name + " = ";
      if (node.a) out += serializeAST(*node.a, cat);
      return out;
    }
    case NodeKind::Comp: {
      std::vector<std::string> args;
      for (const auto& arg : node.args) args.push_back(arg ? serializeAST(*arg, cat) : "null");
      const bool atPrefixed =
          (cat.callDefs.count(node.name) != 0) && node.name != "Action";
      std::string out = (atPrefixed ? "@" : "") + node.name + "(";
      for (size_t i = 0; i < args.size(); i++) {
        if (i) out += ", ";
        out += args[i];
      }
      out += ")";
      return out;
    }
  }
  return "null";
}

std::string serializeValue(const Value& value, const ParamMap& cat, StatementCollector& collector) {
  switch (value.tag()) {
    case Value::Tag::Null:
    case Value::Tag::Invalid: return "null";
    case Value::Tag::Bool: return value.asBool() ? "true" : "false";
    case Value::Tag::Number: return jsNumberToString(value.asNumber());
    case Value::Tag::String: return jsonSerialize(value);
    case Value::Tag::Element: return serializeElementValue(value, cat, collector);
    case Value::Tag::AST: return value.asAST() ? serializeAST(*value.asAST(), cat) : "null";
    case Value::Tag::Array: {
      std::string out = "[";
      for (size_t i = 0; i < value.asArray().size(); i++) {
        if (i) out += ", ";
        out += serializeValue(value.asArray()[i], cat, collector);
      }
      out += "]";
      return out;
    }
    case Value::Tag::Object: {
      std::string out = "{";
      for (size_t i = 0; i < value.asObject().size(); i++) {
        if (i) out += ", ";
        out += value.asObject()[i].first + ": ";
        out += serializeValue(value.asObject()[i].second, cat, collector);
      }
      out += "}";
      return out;
    }
    case Value::Tag::Binding: {
      auto binding = value.asBinding();
      return binding ? binding->target : "null";
    }
    case Value::Tag::ActionPlan: return "null";
  }
  return "null";
}

} // namespace

std::string serializeASTNode(const ASTNode& node, const ParamMap& cat) {
  return serializeAST(node, cat);
}

std::string jsonToOpenUI(const Value& tree, const ParamMap& cat, const Value* stateDeclarations) {
  StatementCollector collector;
  std::string rootId = "root";
  if (tree.tag() == Value::Tag::Element && tree.asElement() && tree.asElement()->statementId &&
      !tree.asElement()->statementId->empty())
    rootId = *tree.asElement()->statementId;

  const std::string rootExpr = serializeElementExpr(tree, cat, collector);

  std::vector<std::string> lines;
  lines.push_back(rootId + " = " + rootExpr);
  for (const auto& stmt : collector.statements()) {
    if (stmt.first == rootId) continue;
    lines.push_back(stmt.second);
  }
  if (stateDeclarations && stateDeclarations->tag() == Value::Tag::Object) {
    for (const auto& kv : stateDeclarations->asObject()) {
      if (kv.second.isNull()) continue; // auto-declared null defaults are omitted
      lines.push_back(kv.first + " = " + serializeValue(kv.second, cat, collector));
    }
  }

  std::string out;
  for (size_t i = 0; i < lines.size(); i++) {
    if (i) out += "\n";
    out += lines[i];
  }
  return out;
}

} // namespace openui
