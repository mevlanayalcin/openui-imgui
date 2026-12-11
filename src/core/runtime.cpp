// openui_lang — runtime.cpp
// The reactive runtime around the evaluator: form-scoped and page-level field state,
// two-way bindings, action plans and host events, Query/Mutation resolution with a
// re-run when an input changes, and the validation rules of language.md §5.4.
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "internal.hpp"
#include "openui_lang/evaluator.hpp"
#include "regex.hpp"

namespace openui {
namespace {

const Value* childOf(const Value& obj, const std::string& key) {
  if (obj.tag() != Value::Tag::Object) return nullptr;
  for (const auto& kv : obj.asObject())
    if (kv.first == key) return &kv.second;
  return nullptr;
}

const Value* propOf(const std::vector<std::pair<std::string, Value>>& props,
                    const std::string& key) {
  for (const auto& kv : props)
    if (kv.first == key) return &kv.second;
  return nullptr;
}

std::string stringProp(const std::vector<std::pair<std::string, Value>>& props,
                       const std::string& key) {
  const Value* v = propOf(props, key);
  if (!v || v->isNull()) return std::string();
  return jsToString(*v);
}

// Unwrap { value, componentType } from a form field entry.
Value unwrapFieldValue(const Value& v) {
  if (v.tag() == Value::Tag::Object) {
    const Value* inner = childOf(v, "value");
    if (inner) return *inner;
  }
  return v;
}

const char* kRuleSeparator = ":";

} // namespace

// ─── Validation rules ───────────────────────────────────────────────────────

namespace {

bool isEmptyValue(const Value& v) {
  if (v.isNull()) return true;
  switch (v.tag()) {
    case Value::Tag::String: return v.asString().empty();
    case Value::Tag::Array: return v.asArray().empty();
    case Value::Tag::Object: {
      const Value* inner = childOf(v, "value");
      if (inner) return isEmptyValue(*inner);
      return v.asObject().empty();
    }
    default: return false;
  }
}

bool isAbsoluteUrl(const std::string& value) {
  size_t schemeEnd = value.find("://");
  if (schemeEnd == std::string::npos || schemeEnd == 0) return false;
  for (size_t i = 0; i < schemeEnd; i++) {
    const char c = value[i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (i > 0 && ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.'));
    if (!ok) return false;
  }
  size_t hostStart = schemeEnd + 3;
  if (hostStart >= value.size()) return false;
  size_t hostEnd = value.find_first_of("/?#", hostStart);
  if (hostEnd == std::string::npos) hostEnd = value.size();
  return hostEnd > hostStart;
}

bool emailOk(const std::string& s) {
  size_t at = s.find('@');
  if (at == std::string::npos || at == 0) return false;
  for (char c : s)
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') return false;
  const std::string domain = s.substr(at + 1);
  if (domain.empty()) return false;
  size_t dot = domain.rfind('.');
  if (dot == std::string::npos || dot == 0 || dot + 1 >= domain.size()) return false;
  for (size_t i = 0; i < domain.size(); i++)
    if (domain[i] == '@') return false;
  return true;
}

// The first failing rule's message, or empty when the value passes.
std::string runRules(const Value& value, const std::vector<ParsedRule>& rules) {
  for (const auto& rule : rules) {
    const std::string& type = rule.type;
    if (type == "required") {
      if (isEmptyValue(value)) return "This field is required";
      if (value.tag() == Value::Tag::Object && !value.hasKey("value")) {
        bool allBool = !value.asObject().empty();
        bool anyTrue = false;
        for (const auto& kv : value.asObject()) {
          if (kv.second.tag() != Value::Tag::Bool) allBool = false;
          else if (kv.second.asBool()) anyTrue = true;
        }
        if (allBool && !anyTrue) return "At least one option is required";
      }
      continue;
    }
    if (type == "email") {
      if (isEmptyValue(value)) continue;
      if (value.tag() != Value::Tag::String) return "Please enter a valid email";
      if (!emailOk(value.asString())) return "Please enter a valid email";
      continue;
    }
    if (type == "url") {
      if (isEmptyValue(value)) continue;
      if (value.tag() != Value::Tag::String) return "Please enter a valid URL";
      if (!isAbsoluteUrl(value.asString())) return "Please enter a valid URL";
      continue;
    }
    if (type == "numeric") {
      if (isEmptyValue(value)) continue;
      if (value.tag() == Value::Tag::Number && !std::isnan(value.asNumber())) continue;
      if (value.tag() == Value::Tag::String) {
        bool ok = false;
        jsParseFloat(value.asString(), ok);
        bool blank = true;
        for (char c : value.asString())
          if (c != ' ' && c != '\t' && c != '\n' && c != '\r') blank = false;
        if (ok && !blank) continue;
      }
      return "Must be a number";
    }
    if (type == "min" || type == "max") {
      if (isEmptyValue(value)) continue;
      double n = 0;
      if (value.tag() == Value::Tag::Number) {
        n = value.asNumber();
      } else {
        bool ok = false;
        n = jsParseFloat(jsToString(value), ok);
        if (!ok) continue;
      }
      const double bound = rule.hasArg ? toNumber(rule.arg) : 0;
      if (type == "min" && n < bound)
        return "Must be at least " + jsNumberToString(bound);
      if (type == "max" && n > bound)
        return "Must be no more than " + jsNumberToString(bound);
      continue;
    }
    if (type == "minLength" || type == "maxLength") {
      if (isEmptyValue(value)) continue;
      if (value.tag() != Value::Tag::String) continue;
      const long length = (long)value.asString().size();
      const double bound = rule.hasArg ? toNumber(rule.arg) : 0;
      if (type == "minLength" && (double)length < bound)
        return "Must be at least " + jsNumberToString(bound) + " characters";
      if (type == "maxLength" && (double)length > bound)
        return "Must be no more than " + jsNumberToString(bound) + " characters";
      continue;
    }
    if (type == "pattern") {
      if (isEmptyValue(value)) continue;
      if (value.tag() != Value::Tag::String || !rule.hasArg ||
          rule.arg.tag() != Value::Tag::String)
        continue;
      Regex regex(rule.arg.asString());
      if (!regex.ok()) continue;
      if (!regex.test(value.asString())) return "Invalid format";
      continue;
    }
    // Unknown rule types are ignored, as the reference does.
  }
  return std::string();
}

} // namespace

std::vector<ParsedRule> parseStructuredRules(const Value& rules) {
  std::vector<ParsedRule> out;
  if (rules.tag() != Value::Tag::Object) return out;
  for (const auto& kv : rules.asObject()) {
    const Value& val = kv.second;
    if (val.isNull()) continue;
    if (val.tag() == Value::Tag::Bool && !val.asBool()) continue;
    ParsedRule rule;
    rule.type = kv.first;
    if (val.tag() == Value::Tag::Bool) {
      rule.hasArg = false;
    } else {
      rule.hasArg = true;
      rule.arg = val;
    }
    out.push_back(std::move(rule));
  }
  return out;
}

std::vector<ParsedRule> parseRules(const Value& rules) {
  std::vector<ParsedRule> out;
  if (rules.tag() != Value::Tag::Array) return out;
  for (const auto& item : rules.asArray()) {
    if (item.tag() != Value::Tag::String) continue;
    const std::string& text = item.asString();
    ParsedRule rule;
    const size_t colon = text.find(kRuleSeparator);
    if (colon == std::string::npos) {
      rule.type = text;
    } else {
      rule.type = text.substr(0, colon);
      const std::string rawArg = text.substr(colon + 1);
      rule.hasArg = true;
      const bool numericRule = rule.type == "min" || rule.type == "max" ||
                               rule.type == "minLength" || rule.type == "maxLength";
      auto number = jsToNumberOpt(rawArg);
      if (numericRule && number.has_value()) rule.arg = Value::number(*number);
      else rule.arg = Value::string(rawArg);
    }
    out.push_back(std::move(rule));
  }
  return out;
}

std::string validate(const Value& value, const std::vector<ParsedRule>& rules) {
  return runRules(value, rules);
}

// ─── Runtime ────────────────────────────────────────────────────────────────

Runtime::Runtime(const ParamMap& cat, std::string rootName)
    : cat_(cat), rootName_(std::move(rootName)) {}

void Runtime::mount(const std::string& program) {
  result_ = parseProgram(program, cat_, rootName_);
  queries_.clear();
  mutations_.clear();
  store_.clear();
  store_.initialize(result_.stateDeclarations, initialState_);
  runtimeErrors_.clear();
  streaming_ = false;
  mounted_ = true;
  render();
  evaluateQueries();
  render();
}

void Runtime::update(const std::string& program, bool streaming) {
  result_ = parseProgram(program, cat_, rootName_);
  // Defaults apply only when the variable has no value yet: a value the user produced
  // survives, and keys are never deleted (§5.1).
  store_.initialize(result_.stateDeclarations, initialState_);
  streaming_ = streaming;
  mounted_ = true;
  render();
  if (!streaming) {
    evaluateQueries();
    render();
  }
}

EvaluationContext Runtime::evaluationContext() {
  EvaluationContext ctx;
  ctx.getState = [this](const std::string& name) { return store_.get(name); };
  ctx.resolveRef = [this](const std::string& name) { return resolveName(name); };
  ctx.cat = &cat_;
  ctx.functions = functions_;
  ctx.reportError = [this](const std::string& message) {
    ValidationError error;
    error.source = "runtime";
    error.code = "runtime-error";
    error.message = message;
    runtimeErrors_.push_back(std::move(error));
  };
  return ctx;
}

Value Runtime::resolveName(const std::string& name) {
  for (const auto& q : result_.queryStatements) {
    if (q.statementId != name) continue;
    auto entry = queries_.find(name);
    if (entry != queries_.end() && entry->second.fetched) return entry->second.data;
    if (!q.defaultsAST) return Value::null();
    EvaluationContext ctx = evaluationContext();
    return evaluate(q.defaultsAST, ctx);
  }
  for (const auto& m : result_.mutationStatements) {
    if (m.statementId != name) continue;
    return getMutationResult(name);
  }
  return Value::null();
}

Value Runtime::getMutationResult(const std::string& statementId) const {
  Value out = Value::object({{"status", Value::string("idle")},
                             {"data", Value::null()},
                             {"error", Value::null()}});
  auto it = mutations_.find(statementId);
  if (it == mutations_.end()) return out;
  out.set("status", Value::string(it->second.status));
  out.set("data", it->second.data);
  out.set("error", it->second.hasError ? Value::string(it->second.error) : Value::null());
  return out;
}

Value Runtime::getQueryResult(const std::string& statementId) const {
  auto it = queries_.find(statementId);
  if (it == queries_.end() || !it->second.fetched) return Value::null();
  return it->second.data;
}

void Runtime::invalidate(const std::vector<std::string>& statementIds) {
  for (const auto& id : statementIds) {
    auto it = queries_.find(id);
    if (it != queries_.end()) it->second.cacheKey.clear();
  }
}

void Runtime::render() {
  runtimeErrors_.clear();
  EvalTreeContext tree;
  tree.ctx = evaluationContext();
  tree.cat = &cat_;
  tree.store = &store_;
  tree.errors = &runtimeErrors_;
  tree_ = evaluateRoot(result_, tree);
}

void Runtime::settle() {
  if (!mounted_) return;
  for (int i = 0; i < 8; i++) {
    const bool fired = evaluateQueries();
    render();
    if (!fired) break;
  }
}

bool Runtime::evaluateQueries() {
  // Queries and mutations wait for the stream to end (§4 rule 6).
  if (streaming_) return false;
  bool fired = false;
  for (const auto& q : result_.queryStatements) {
    if (!q.complete) continue;
    // A query whose tool name or args read another query's result waits until that query
    // has one; queries that read each other's results therefore never run (§6.1).
    bool waiting = false;
    for (const auto& dep : q.waitFor) {
      auto resolved = queries_.find(dep);
      if (resolved == queries_.end() || !resolved->second.fetched) waiting = true;
    }
    if (waiting) continue;
    EvaluationContext ctx = evaluationContext();
    const Value toolValue = q.toolAST ? evaluate(q.toolAST, ctx) : Value::null();
    const std::string toolName = jsToString(toolValue);
    Value args = q.argsAST ? evaluate(q.argsAST, ctx) : Value::object({});
    const std::string cacheKey = toolName + "|" + jsonSerialize(args);
    auto existing = queries_.find(q.statementId);
    if (existing != queries_.end() && existing->second.cacheKey == cacheKey) continue;

    QueryEntry& entry = queries_[q.statementId];
    entry.toolName = toolName;
    entry.args = args;
    entry.cacheKey = cacheKey;
    auto tool = tools_.find(toolName);
    if (tool == tools_.end()) {
      ValidationError error;
      error.source = "query";
      error.code = "tool-not-found";
      error.component = "Query";
      error.statementId = q.statementId;
      error.hasStatementId = true;
      error.message = "Tool \"" + toolName + "\" is not available";
      std::string hint = "Available tools:";
      for (const auto& kv : tools_) hint += " " + kv.first;
      error.hint = hint;
      runtimeErrors_.push_back(std::move(error));
      entry.hasError = true;
      entry.cacheKey.clear(); // retry once a tool appears
      continue;
    }
    toolCalls_.push_back(ToolCallRecord{toolName, args});
    entry.loading = true;
    try {
      entry.data = tool->second(args, toolName);
      entry.fetched = true;
      entry.hasError = false;
    } catch (const std::exception& e) {
      entry.hasError = true;
      runtimeErrors_.push_back([&] {
        ValidationError error;
        error.source = "query";
        error.code = "tool-error";
        error.component = "Query";
        error.statementId = q.statementId;
        error.hasStatementId = true;
        error.toolName = toolName;
        error.message = e.what();
        return error;
      }());
      entry.cacheKey.clear();
    }
    entry.loading = false;
    fired = true;
  }
  return fired;
}

bool Runtime::runActionPlan(const Value& plan, const std::string& label,
                            const std::string& formName, bool hasFormName) {
  if (!isActionPlan(plan)) {
    // A Button without an action sends its label; a plain list of actions is data.
    ActionEvent event;
    event.type = "continue_conversation";
    event.humanFriendlyMessage = label;
    event.formState = getFormPayload(formName);
    event.formName = formName;
    event.hasFormName = hasFormName;
    emitEvent(event);
    return true;
  }
  for (const auto& step : plan.asPlan()->steps) {
    if (step.type == "run") {
      if (step.refType == "mutation") {
        const MutationInfo* info = nullptr;
        for (const auto& m : result_.mutationStatements)
          if (m.statementId == step.statementId) info = &m;
        if (!info) continue;
        auto existing = mutations_.find(step.statementId);
        if (existing != mutations_.end() && existing->second.status == "loading")
          return true; // a second run while loading is rejected
        EvaluationContext ctx = evaluationContext();
        const Value toolValue = info->toolAST ? evaluate(info->toolAST, ctx) : Value::null();
        const std::string toolName = jsToString(toolValue);
        Value args = info->argsAST ? evaluate(info->argsAST, ctx) : Value::object({});
        MutationEntry& entry = mutations_[step.statementId];
        auto tool = tools_.find(toolName);
        if (tool == tools_.end()) {
          entry.status = "error";
          entry.hasError = true;
          entry.error = "tool-not-found";
          ValidationError error;
          error.source = "mutation";
          error.code = "tool-not-found";
          error.component = "Mutation";
          error.statementId = step.statementId;
          error.hasStatementId = true;
          error.toolName = toolName;
          error.message = "Tool \"" + toolName + "\" is not available";
          error.hint = "Available tools:";
          for (const auto& kv : tools_) error.hint += " " + kv.first;
          runtimeErrors_.push_back(std::move(error));
          return true; // halt the plan; the remaining steps do not run
        }
        toolCalls_.push_back(ToolCallRecord{toolName, args});
        entry.status = "loading";
        entry.hasError = false;
        try {
          entry.data = tool->second(args, toolName);
          entry.status = "success";
        } catch (const std::exception& e) {
          entry.status = "error";
          entry.hasError = true;
          entry.error = e.what();
          return true; // halt the plan on failure
        }
      } else {
        // @Run on a query re-fetches it (fire-and-forget, cannot fail).
        auto it = queries_.find(step.statementId);
        if (it != queries_.end()) it->second.cacheKey.clear();
      }
      continue;
    }
    if (step.type == "continue_conversation") {
      ActionEvent event;
      event.type = "continue_conversation";
      event.humanFriendlyMessage = step.message;
      if (step.context) event.params.set("context", *step.context);
      event.formState = getFormPayload(formName);
      event.formName = formName;
      event.hasFormName = hasFormName;
      emitEvent(event);
      continue;
    }
    if (step.type == "open_url") {
      ActionEvent event;
      event.type = "open_url";
      event.humanFriendlyMessage = "";
      event.params.set("url", Value::string(step.url));
      event.formState = getFormPayload(formName);
      event.formName = formName;
      event.hasFormName = hasFormName;
      emitEvent(event);
      continue;
    }
    if (step.type == "custom_action") {
      ActionEvent event;
      event.type = step.name;
      event.humanFriendlyMessage = "";
      event.params = step.params;
      event.formState = getFormPayload(formName);
      event.formName = formName;
      event.hasFormName = hasFormName;
      emitEvent(event);
      continue;
    }
    if (step.type == "set") {
      if (!step.valueAST) continue;
      EvaluationContext ctx = evaluationContext();
      store_.set(step.target, evaluate(step.valueAST, ctx));
      continue;
    }
    if (step.type == "reset") {
      for (const auto& target : step.targets) {
        const Value* dflt = childOf(result_.stateDeclarations, target);
        store_.set(target, dflt ? *dflt : Value::null(), /*pristine=*/true);
      }
      continue;
    }
  }
  return true;
}

void Runtime::emitEvent(const ActionEvent& event) {
  events_.push_back(event);
  if (onAction_) onAction_(events_.back());
}

void Runtime::collectHandlers(const Value& value, const std::string& formName, bool hasFormName,
                              std::vector<Handler>& out) const {
  if (value.tag() == Value::Tag::Array) {
    for (const auto& item : value.asArray()) collectHandlers(item, formName, hasFormName, out);
    return;
  }
  if (value.tag() != Value::Tag::Element) return;
  auto el = value.asElement();
  if (!el) return;
  const std::string id = el->statementId ? *el->statementId : std::string();
  if (el->typeName == "Form") {
    const Value* children = propOf(el->props, "children");
    const std::string name = stringProp(el->props, "name");
    if (children) collectHandlers(*children, name, !name.empty(), out);
    return;
  }
  if (el->typeName == "Input") {
    Handler handler;
    handler.kind = Handler::Kind::Input;
    handler.statementId = id;
    handler.formName = formName;
    handler.hasFormName = hasFormName;
    handler.fieldName = stringProp(el->props, "name");
    const Value* binding = propOf(el->props, "value");
    handler.bindingValue = binding ? *binding : Value::null();
    out.push_back(std::move(handler));
    return;
  }
  if (el->typeName == "Button") {
    Handler handler;
    handler.kind = Handler::Kind::Button;
    handler.statementId = id;
    handler.formName = formName;
    handler.hasFormName = hasFormName;
    handler.label = stringProp(el->props, "label");
    const Value* action = propOf(el->props, "action");
    handler.action = action ? *action : Value::null();
    out.push_back(std::move(handler));
    return;
  }
  for (const auto& kv : el->props) collectHandlers(kv.second, formName, hasFormName, out);
}

bool Runtime::click(const std::string& statementId) {
  std::vector<Handler> handlers;
  collectHandlers(tree_, std::string(), false, handlers);
  for (const auto& handler : handlers) {
    if (handler.kind != Handler::Kind::Button || handler.statementId != statementId) continue;
    return runActionPlan(handler.action, handler.label, handler.formName, handler.hasFormName);
  }
  return false;
}

bool Runtime::trigger(const Value& plan, const std::string& label,
                      const std::string& formName) {
  return runActionPlan(plan, label, formName, !formName.empty());
}

bool Runtime::typeText(const std::string& statementId, const std::string& text) {
  std::vector<Handler> handlers;
  collectHandlers(tree_, std::string(), false, handlers);
  for (const auto& handler : handlers) {
    if (handler.kind != Handler::Kind::Input || handler.statementId != statementId) continue;
    if (handler.bindingValue.tag() == Value::Tag::Binding) {
      auto binding = handler.bindingValue.asBinding();
      EvaluationContext ctx = evaluationContext();
      std::map<std::string, Value> scope;
      scope["$value"] = Value::string(text);
      ctx.extraScope = &scope;
      store_.set(binding->target, evaluate(binding->expr, ctx));
    } else {
      setFieldValue(handler.formName, "input", handler.fieldName, Value::string(text));
    }
    return true;
  }
  return false;
}

bool Runtime::hasClick(const std::string& statementId) {
  std::vector<Handler> handlers;
  collectHandlers(tree_, std::string(), false, handlers);
  for (const auto& handler : handlers)
    if (handler.kind == Handler::Kind::Button && handler.statementId == statementId) return true;
  return false;
}

bool Runtime::hasInput(const std::string& statementId) {
  std::vector<Handler> handlers;
  collectHandlers(tree_, std::string(), false, handlers);
  for (const auto& handler : handlers)
    if (handler.kind == Handler::Kind::Input && handler.statementId == statementId) return true;
  return false;
}

Value Runtime::getFieldValue(const std::string& formName, const std::string& name) const {
  if (formName.empty()) return unwrapFieldValue(store_.get(name));
  const Value formData = store_.get(formName);
  const Value* field = childOf(formData, name);
  return field ? unwrapFieldValue(*field) : Value::null();
}

void Runtime::setFieldValue(const std::string& formName, const std::string& componentType,
                            const std::string& name, Value value) {
  std::vector<std::pair<std::string, Value>> wrapped;
  wrapped.emplace_back("value", std::move(value));
  if (!componentType.empty()) wrapped.emplace_back("componentType", Value::string(componentType));
  if (formName.empty()) {
    store_.set(name, Value::object(std::move(wrapped)));
    return;
  }
  Value formData = store_.get(formName);
  if (formData.tag() != Value::Tag::Object) formData = Value::object({});
  formData.set(name, Value::object(std::move(wrapped)));
  store_.set(formName, formData);
}

Value Runtime::getFormPayload(const std::string& formName) const {
  if (!formName.empty()) {
    const Value raw = store_.get(formName);
    if (raw.tag() == Value::Tag::Object)
      return Value::object({{formName, raw}});
  }
  return store_.getSnapshot();
}

void Runtime::setTool(const std::string& name, ToolFunction fn) { tools_[name] = std::move(fn); }

} // namespace openui

namespace openui {

namespace {

Value summarizeAction(const ActionStep& step, const SummarizeOptions& opts) {
  std::vector<Value> args;
  std::string action;
  if (step.type == "continue_conversation") {
    action = "ToAssistant";
    args.push_back(Value::string(step.message));
    if (step.context) args.push_back(*step.context);
  } else if (step.type == "open_url") {
    action = "OpenUrl";
    args.push_back(Value::string(step.url));
  } else if (step.type == "set") {
    action = "Set";
    args.push_back(Value::string(step.target));
    args.push_back(opts.eval && step.valueAST ? opts.eval(step.valueAST) : Value::null());
  } else if (step.type == "reset") {
    action = "Reset";
    for (const auto& target : step.targets) args.push_back(Value::string(target));
  } else if (step.type == "run") {
    action = "Run";
    args.push_back(Value::string(step.statementId));
  } else if (step.type == "custom_action") {
    action = step.name;
    std::vector<std::string> keys;
    if (opts.actionParams) keys = opts.actionParams(step.name);
    if (keys.empty() && step.params.tag() == Value::Tag::Object)
      for (const auto& kv : step.params.asObject()) keys.push_back(kv.first);
    for (const auto& key : keys) args.push_back(summarizeTree(step.params.get(key), opts));
  }
  return Value::object({{"action", Value::string(action)}, {"args", Value::array(std::move(args))}});
}

} // namespace

Value summarizeTree(const Value& tree, const SummarizeOptions& opts) {
  switch (tree.tag()) {
    case Value::Tag::Null:
    case Value::Tag::Invalid: return Value::null();
    case Value::Tag::Bool:
    case Value::Tag::Number:
    case Value::Tag::String: return tree;
    case Value::Tag::Array: {
      std::vector<Value> items;
      for (const auto& item : tree.asArray()) items.push_back(summarizeTree(item, opts));
      return Value::array(std::move(items));
    }
    case Value::Tag::Element: {
      auto el = tree.asElement();
      if (!el) return Value::null();
      std::vector<std::pair<std::string, Value>> props;
      for (const auto& kv : el->props) {
        Value summarized = summarizeTree(kv.second, opts);
        if (summarized.isNull()) continue; // a null prop is left out
        props.emplace_back(kv.first, std::move(summarized));
      }
      return Value::object({{"type", Value::string(el->typeName)},
                            {"props", Value::object(std::move(props))}});
    }
    case Value::Tag::ActionPlan: {
      std::vector<Value> actions;
      if (tree.asPlan())
        for (const auto& step : tree.asPlan()->steps) actions.push_back(summarizeAction(step, opts));
      return Value::object({{"actions", Value::array(std::move(actions))}});
    }
    case Value::Tag::Binding: {
      auto binding = tree.asBinding();
      return Value::object({{"$binding", Value::string(binding ? binding->target : std::string())}});
    }
    case Value::Tag::Object: {
      std::vector<std::pair<std::string, Value>> entries;
      for (const auto& kv : tree.asObject())
        entries.emplace_back(kv.first, summarizeTree(kv.second, opts));
      return Value::object(std::move(entries));
    }
    default: return Value::null();
  }
}

} // namespace openui
