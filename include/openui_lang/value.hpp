// openui_lang — value.hpp
// Ordered JSON-compatible tagged Value plus the runtime node types
// (component ElementNode, two-way Binding, ActionExpr plan).
// Zero external dependencies: the JSON parser/serializer lives here too.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openui {

struct ASTNode;
using ASTPtr = std::shared_ptr<ASTNode>;
struct ElementNode;
struct Binding;
struct ActionPlan;

// ─── Value ────────────────────────────────────────────────────────────────────

class Value {
public:
  enum class Tag {
    Null,
    Bool,
    Number,
    String,
    Array,
    Object,     // insertion-ordered key/value pairs
    Element,    // component instance (ElementNode)
    AST,        // unevaluated AST node (dynamic prop / deferred expr)
    Binding,    // two-way binding marker { $binding: target }
    ActionPlan, // { steps: [...] }
    Invalid     // internal sentinel for failed validation (never serialized)
  };

  Value();
  ~Value();
  Value(const Value&);
  Value(Value&&) noexcept;
  Value& operator=(const Value&);
  Value& operator=(Value&&) noexcept;

  static Value null();
  static Value boolean(bool b);
  static Value number(double n);
  static Value string(std::string s);
  static Value array(std::vector<Value> a);
  static Value object(std::vector<std::pair<std::string, Value>> o);
  static Value element(std::shared_ptr<ElementNode> e);
  static Value ast(ASTPtr a);
  static Value binding(std::shared_ptr<Binding> b);
  static Value plan(std::shared_ptr<ActionPlan> p);
  static Value invalid();

  Tag tag() const { return tag_; }
  bool isNull() const { return tag_ == Tag::Null; }
  bool isInvalid() const { return tag_ == Tag::Invalid; }
  bool asBool() const { return b_; }
  double asNumber() const { return num_; }
  const std::string& asString() const { return str_; }
  std::vector<Value>& asArray() { return arr_; }
  const std::vector<Value>& asArray() const { return arr_; }
  std::vector<std::pair<std::string, Value>>& asObject() { return obj_; }
  const std::vector<std::pair<std::string, Value>>& asObject() const { return obj_; }
  std::shared_ptr<ElementNode> asElement() const { return elem_; }
  ASTPtr asAST() const { return ast_; }
  std::shared_ptr<Binding> asBinding() const { return binding_; }
  std::shared_ptr<ActionPlan> asPlan() const { return plan_; }

  bool hasKey(const std::string& key) const;
  Value get(const std::string& key) const;              // Null when absent
  const Value* find(const std::string& key) const;      // nullptr when absent
  Value* find(const std::string& key);
  void set(const std::string& key, Value v);            // insert or replace, keep position
  void erase(const std::string& key);

private:
  Tag tag_ = Tag::Null;
  bool b_ = false;
  double num_ = 0;
  std::string str_;
  std::vector<Value> arr_;
  std::vector<std::pair<std::string, Value>> obj_;
  std::shared_ptr<ElementNode> elem_;
  ASTPtr ast_;
  std::shared_ptr<Binding> binding_;
  std::shared_ptr<ActionPlan> plan_;
};

// Semantic deep equality mirroring the reference harness (isDeepStrictEqual after a
// JSON round-trip): objects compare as unordered key sets, numbers by value.
bool deepEqual(const Value& a, const Value& b);

// ─── Runtime node types ──────────────────────────────────────────────────────

// A component instance produced by the parser/evaluator.
struct ElementNode {
  std::string typeName;
  std::vector<std::pair<std::string, Value>> props; // insertion order
  std::optional<std::string> statementId;
  std::optional<std::string> componentId;
  bool partial = false;
  bool hasDynamicProps = true;
};

// Two-way binding marker: { __reactive: "assign", target: "$var", expr: $value }
struct Binding {
  std::string target;
  ASTPtr expr;
};

struct ActionStep {
  std::string type; // "run" | "continue_conversation" | "open_url" | "set" | "reset" | "custom_action"
  // run
  std::string statementId;
  std::string refType; // "query" | "mutation"
  // continue_conversation
  std::string message;
  std::optional<Value> context;
  // open_url
  std::string url;
  // set
  std::string target;
  ASTPtr valueAST;
  // reset
  std::vector<std::string> targets;
  // custom_action
  std::string name;
  Value params = Value::null(); // object
  bool own = false; // made by a real call (vs. read from data)
};

struct ActionPlan {
  std::vector<ActionStep> steps;
};

// ─── ECMAScript-compatible coercions (language.md §3.1) ────────────────────

// ECMA-262 ToNumber; nullopt means NaN (the DSL maps it to 0).
std::optional<double> jsToNumberOpt(const std::string& s);
double jsToNumber(const std::string& s); // NaN -> 0 per the spec ("NaN never appears")
double toNumber(const Value& v);
bool toBoolean(const Value& v);
std::string jsNumberToString(double v); // ECMA Number::toString
std::string jsToString(const Value& v);  // ECMA ToString
bool isLooselyEqual(const Value& a, const Value& b); // ECMA IsLooselyEqual
double jsParseFloat(const std::string& s, bool& ok);

// ─── Self-contained JSON parser / serializer ───────────────────────────────

Value jsonParse(const std::string& text); // throws std::runtime_error on bad input
std::string jsonSerialize(const Value& v, int indent = -1); // insertion order kept

} // namespace openui
