// openui_lang — ast.cpp: AST factories, traversal and literal helpers.
#include <functional>

#include "openui_lang/parser.hpp"

namespace openui {

ASTPtr mkNull() {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Null;
  return n;
}
ASTPtr mkNum(double v) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Num;
  n->num = v;
  return n;
}
ASTPtr mkStr(std::string v) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Str;
  n->str = std::move(v);
  return n;
}
ASTPtr mkBool(bool v) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Bool;
  n->boolean = v;
  return n;
}
ASTPtr mkRef(std::string n) {
  auto node = std::make_shared<ASTNode>();
  node->k = NodeKind::Ref;
  node->name = std::move(n);
  return node;
}
ASTPtr mkArr(std::vector<ASTPtr> els) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Arr;
  n->args = std::move(els);
  return n;
}
ASTPtr mkObj(std::vector<std::pair<std::string, ASTPtr>> entries) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Obj;
  n->entries = std::move(entries);
  return n;
}
ASTPtr mkComp(std::string name, std::vector<ASTPtr> args, bool fn) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Comp;
  n->name = std::move(name);
  n->args = std::move(args);
  n->fn = fn;
  return n;
}
ASTPtr mkBinOp(std::string op, ASTPtr left, ASTPtr right) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::BinOp;
  n->op = std::move(op);
  n->a = std::move(left);
  n->b = std::move(right);
  return n;
}
ASTPtr mkUnary(std::string op, ASTPtr operand) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::UnaryOp;
  n->op = std::move(op);
  n->a = std::move(operand);
  return n;
}
ASTPtr mkTernary(ASTPtr cond, ASTPtr thenV, ASTPtr elseV) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Ternary;
  n->a = std::move(cond);
  n->b = std::move(thenV);
  n->c = std::move(elseV);
  return n;
}
ASTPtr mkMember(ASTPtr obj, std::string field) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Member;
  n->a = std::move(obj);
  n->name = std::move(field);
  return n;
}
ASTPtr mkIndex(ASTPtr obj, ASTPtr index) {
  auto n = std::make_shared<ASTNode>();
  n->k = NodeKind::Index;
  n->a = std::move(obj);
  n->b = std::move(index);
  return n;
}

bool isASTNode(const Value& v) { return v.tag() == Value::Tag::AST && v.asAST() != nullptr; }

bool isRuntimeExpr(const ASTNode& n) {
  switch (n.k) {
    case NodeKind::StateRef:
    case NodeKind::RuntimeRef:
    case NodeKind::BinOp:
    case NodeKind::UnaryOp:
    case NodeKind::Ternary:
    case NodeKind::Member:
    case NodeKind::Index:
    case NodeKind::Assign:
      return true;
    default:
      return false;
  }
}

ASTPtr toLiteralAST(const Value& v) {
  switch (v.tag()) {
    case Value::Tag::String: return mkStr(v.asString());
    case Value::Tag::Number: return mkNum(v.asNumber());
    case Value::Tag::Bool: return mkBool(v.asBool());
    case Value::Tag::Array: {
      std::vector<ASTPtr> els;
      els.reserve(v.asArray().size());
      for (const auto& e : v.asArray()) els.push_back(toLiteralAST(e));
      return mkArr(std::move(els));
    }
    case Value::Tag::Object: {
      std::vector<std::pair<std::string, ASTPtr>> entries;
      entries.reserve(v.asObject().size());
      for (const auto& kv : v.asObject()) entries.emplace_back(kv.first, toLiteralAST(kv.second));
      return mkObj(std::move(entries));
    }
    default: return mkNull();
  }
}

bool literalValue(const ASTNode& node, Value& out) {
  switch (node.k) {
    case NodeKind::Str: out = Value::string(node.str); return true;
    case NodeKind::Num: out = Value::number(node.num); return true;
    case NodeKind::Bool: out = Value::boolean(node.boolean); return true;
    case NodeKind::Null: out = Value::null(); return true;
    case NodeKind::Arr: {
      std::vector<Value> items;
      items.reserve(node.args.size());
      for (const auto& e : node.args) {
        Value v;
        if (!e || !literalValue(*e, v)) return false;
        items.push_back(std::move(v));
      }
      out = Value::array(std::move(items));
      return true;
    }
    case NodeKind::Obj: {
      std::vector<std::pair<std::string, Value>> entries;
      entries.reserve(node.entries.size());
      for (const auto& kv : node.entries) {
        Value v;
        if (!kv.second || !literalValue(*kv.second, v)) return false;
        entries.emplace_back(kv.first, std::move(v));
      }
      out = Value::object(std::move(entries));
      return true;
    }
    default: return false;
  }
}

void walkAST(const ASTNode& node, const std::function<void(const ASTNode&)>& visit) {
  visit(node);
  switch (node.k) {
    case NodeKind::Comp:
      for (const auto& a : node.args)
        if (a) walkAST(*a, visit);
      for (const auto& kv : node.mappedProps)
        if (kv.second) walkAST(*kv.second, visit);
      break;
    case NodeKind::Arr:
      for (const auto& a : node.args)
        if (a) walkAST(*a, visit);
      break;
    case NodeKind::Obj:
      for (const auto& kv : node.entries)
        if (kv.second) walkAST(*kv.second, visit);
      break;
    case NodeKind::BinOp:
      if (node.a) walkAST(*node.a, visit);
      if (node.b) walkAST(*node.b, visit);
      break;
    case NodeKind::UnaryOp:
      if (node.a) walkAST(*node.a, visit);
      break;
    case NodeKind::Ternary:
      if (node.a) walkAST(*node.a, visit);
      if (node.b) walkAST(*node.b, visit);
      if (node.c) walkAST(*node.c, visit);
      break;
    case NodeKind::Member:
      if (node.a) walkAST(*node.a, visit);
      break;
    case NodeKind::Index:
      if (node.a) walkAST(*node.a, visit);
      if (node.b) walkAST(*node.b, visit);
      break;
    case NodeKind::Assign:
      if (node.a) walkAST(*node.a, visit);
      break;
    default:
      break;
  }
}

} // namespace openui
