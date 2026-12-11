// openui_lang — evaluator.hpp
// The evaluator and the reactive runtime: $state store, two-way $binding, built-in
// functions, actions (built-in and custom), Query/Mutation resolution with re-run on
// state change, form-scoped field state, and validation rules
// (language.md §3, §5, §6).
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "openui_lang/parser.hpp"
#include "openui_lang/schema.hpp"
#include "openui_lang/value.hpp"

namespace openui {

// ─── Reactive state store ───────────────────────────────────────────────────

// A flat map from `$name` to value, scoped to one rendered program (language.md §5.1).
class Store {
public:
  Value get(const std::string& name) const; // Null when unset
  bool has(const std::string& name) const;
  void set(const std::string& name, Value value, bool pristine = false);
  // Declared defaults replace a pristine value; user and persisted values are never
  // overwritten, and keys are never deleted.
  void initialize(const Value& defaults, const Value& persisted);
  void remove(const std::string& name);
  void clear();
  Value getSnapshot() const; // ordered object of every key
  const std::vector<std::pair<std::string, Value>>& entries() const { return entries_; }
  void subscribe(std::function<void()> listener);

private:
  void notify();
  std::vector<std::pair<std::string, Value>> entries_;
  std::set<std::string> pristine_;
  std::vector<std::function<void()>> listeners_;
};

// ─── Evaluation ─────────────────────────────────────────────────────────────

struct EvaluationContext {
  std::function<Value(const std::string& name)> getState;    // $variable (Null when unset)
  std::function<Value(const std::string& name)> resolveRef;  // plain statement name
  const std::map<std::string, Value>* extraScope = nullptr;  // e.g. { "$value": v }
  const ParamMap* cat = nullptr;                             // components, bindable props, calls
  const std::map<std::string, RuntimeFunction>* functions = nullptr;
  std::function<void(const std::string&)> reportError;
};

Value evaluate(const ASTPtr& node, const EvaluationContext& ctx);
bool isActionPlan(const Value& v);
// A ReactiveAssign in a non-reactive position reads the current state value.
Value stripReactiveAssign(const Value& v, const EvaluationContext& ctx);

// ─── Tree evaluation ────────────────────────────────────────────────────────

struct EvalTreeContext {
  EvaluationContext ctx;
  const ParamMap* cat = nullptr;
  Store* store = nullptr;
  std::vector<ValidationError>* errors = nullptr;
};

Value evaluateElementProps(const Value& element, const EvalTreeContext& tree);
Value evaluateRoot(const ParseResult& result, const EvalTreeContext& tree);

// ─── Host events ────────────────────────────────────────────────────────────

struct ActionEvent {
  std::string type; // "continue_conversation" | "open_url" | a custom action name
  Value params = Value::object({});
  std::string humanFriendlyMessage;
  Value formState;
  std::string formName;
  bool hasFormName = false;
};

struct ToolCallRecord {
  std::string tool;
  Value args;
};

// A tool the host supplies. Returning a Value; throw to report a tool error.
using ToolFunction = std::function<Value(const Value& args, const std::string& toolName)>;

// ─── Runtime: state, forms, actions, queries ────────────────────────────────

class Runtime {
public:
  Runtime(const ParamMap& cat, std::string rootName);

  // Parses and mounts a program: state defaults are applied, the tree renders, queries run.
  void mount(const std::string& program);
  // Re-parses the whole text and re-renders. While `streaming` is true, queries and
  // mutations do not run and a value the user produced is never overwritten (§4 rule 6).
  void update(const std::string& program, bool streaming);
  bool streaming() const { return streaming_; }
  void setProgram(const Value& program) { program_ = program; }
  const ParseResult& parseResult() const { return result_; }
  const Value& tree() const { return tree_; }
  Store& store() { return store_; }
  const Store& store() const { return store_; }

  // Re-renders, runs queries whose inputs changed, and settles.
  void settle();
  // Re-render only (no query work).
  void render();

  // Tools and host callbacks.
  void setTool(const std::string& name, ToolFunction fn);
  void clearTools() { tools_.clear(); }
  void setFunctions(const std::map<std::string, RuntimeFunction>* functions) { functions_ = functions; }
  void onAction(std::function<void(const ActionEvent&)> handler) { onAction_ = std::move(handler); }
  const std::vector<ActionEvent>& events() const { return events_; }
  const std::vector<ToolCallRecord>& toolCalls() const { return toolCalls_; }
  const std::vector<ValidationError>& runtimeErrors() const { return runtimeErrors_; }
  // Host state persisted over the declared defaults (applied at initialize).
  void setInitialState(const Value& persisted) { initialState_ = persisted; }

  // Interactions. `statementId` is the statement name of the Button / Input.
  bool click(const std::string& statementId);
  // Host-triggered action plan for interactive surfaces that are not Buttons (a tappable
  // card block or icon button). Behaves exactly like clicking a Button with that plan.
  bool trigger(const Value& plan, const std::string& label,
               const std::string& formName = std::string());
  bool typeText(const std::string& statementId, const std::string& text);
  bool hasClick(const std::string& statementId);
  bool hasInput(const std::string& statementId);

  // Field access (language.md §5.3): form-scoped by name, else page-level state.
  Value getFieldValue(const std::string& formName, const std::string& name) const;
  void setFieldValue(const std::string& formName, const std::string& componentType,
                     const std::string& name, Value value);
  Value getFormPayload(const std::string& formName) const;

  // Evaluation context used for the current render (live state + query results).
  EvaluationContext evaluationContext();

  // Query results for the host: reset the query cache, or re-run a specific query.
  void invalidate(const std::vector<std::string>& statementIds);
  Value getQueryResult(const std::string& statementId) const;
  Value getMutationResult(const std::string& statementId) const;

private:
  struct Handler {
    enum class Kind { Button, Input } kind = Kind::Button;
    std::string statementId;
    std::string formName;
    bool hasFormName = false;
    std::string label;
    std::string fieldName;
    Value action;
    Value bindingValue;
  };

  struct QueryEntry {
    std::string toolName;
    Value args;
    Value defaults;
    std::string cacheKey;
    bool loading = false;
    bool fetched = false;
    Value data;
    bool hasError = false;
  };

  struct MutationEntry {
    std::string status = "idle";
    Value data;
    bool hasError = false;
    std::string error;
  };

  void collectHandlers(const Value& value, const std::string& formName, bool hasFormName,
                       std::vector<Handler>& out) const;
  bool runActionPlan(const Value& plan, const std::string& label, const std::string& formName,
                     bool hasFormName);
  void emitEvent(const ActionEvent& event);
  bool evaluateQueries();
  Value resolveName(const std::string& name);

  ParamMap cat_;
  std::string rootName_;
  Value program_;
  ParseResult result_;
  Store store_;
  Value tree_;
  std::map<std::string, ToolFunction> tools_;
  const std::map<std::string, RuntimeFunction>* functions_ = nullptr;
  std::function<void(const ActionEvent&)> onAction_;
  Value initialState_ = Value::object({});
  std::vector<ActionEvent> events_;
  std::vector<ToolCallRecord> toolCalls_;
  std::vector<ValidationError> runtimeErrors_;
  std::map<std::string, QueryEntry> queries_;
  std::map<std::string, MutationEntry> mutations_;
  bool streaming_ = false;
  bool mounted_ = false;
};

// ─── Canonical tree summary (fixtures README, "How the tree is summarized") ─

struct SummarizeOptions {
  // Evaluates a deferred expression, used for a @Set action's value.
  std::function<Value(const ASTPtr&)> eval;
  // The param key order of a custom action, for its args.
  std::function<std::vector<std::string>(const std::string&)> actionParams;
};

// A component is { type, props } with null props left out; an action plan is
// { actions: [ { action, args } ] }; a binding is { $binding: target }.
Value summarizeTree(const Value& tree, const SummarizeOptions& opts = {});

// ─── Validation rules (language.md §5.4) ────────────────────────────────────

struct ParsedRule {
  std::string type;
  bool hasArg = false;
  Value arg; // number or string
};

std::vector<ParsedRule> parseStructuredRules(const Value& rules);
std::vector<ParsedRule> parseRules(const Value& rules); // ["required", "min:3"]
// The first failing rule's message, or empty when the value passes.
std::string validate(const Value& value, const std::vector<ParsedRule>& rules);

} // namespace openui
