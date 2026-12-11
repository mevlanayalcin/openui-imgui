// openui_lang — validation.cpp
// Schema-aware value validation with the spec's recovery rules (language.md §8.2, §8.4).
// Every violation is reported, then the same edge rule applies at each recursion edge:
// schema default -> substitute; required edge -> parent invalid; optional edge -> prune.
#include <string>

#include "internal.hpp"
#include "openui_lang/value.hpp"

namespace openui {
namespace detail {
namespace {

const char* jsType(const Value& v) {
  switch (v.tag()) {
    case Value::Tag::Array: return "array";
    case Value::Tag::Object: return "object";
    case Value::Tag::Number: return "number";
    case Value::Tag::String: return "string";
    case Value::Tag::Bool: return "boolean";
    case Value::Tag::Element: return "object";
    default: return "object";
  }
}

bool isCompositeSchema(const Value& s) {
  return s.hasKey("$ref") || s.hasKey("anyOf") || s.hasKey("oneOf") || s.hasKey("allOf");
}

struct ScalarTypeInfo {
  std::string expectedType;
  std::vector<Value> enumValues;
  bool hasEnum = false;
};

bool isScalarTypeName(const std::string& t) {
  return t == "string" || t == "number" || t == "boolean";
}

ScalarTypeInfo scalarTypeInfo(const Value& s) {
  ScalarTypeInfo info;
  const Value* enumValue = nullptr;
  const Value* constValue = nullptr;
  const Value* typeValue = nullptr;
  for (const auto& kv : s.asObject()) {
    if (kv.first == "enum") enumValue = &kv.second;
    else if (kv.first == "const") constValue = &kv.second;
    else if (kv.first == "type") typeValue = &kv.second;
  }
  if (enumValue && enumValue->tag() == Value::Tag::Array) {
    info.hasEnum = true;
    info.enumValues = enumValue->asArray();
    return info;
  }
  if (constValue) {
    info.hasEnum = true;
    info.enumValues.push_back(*constValue);
    return info;
  }
  if (typeValue && typeValue->tag() == Value::Tag::String) {
    const std::string& t = typeValue->asString();
    if (t == "string") info.expectedType = "string";
    else if (t == "number" || t == "integer") info.expectedType = "number";
    else if (t == "boolean") info.expectedType = "boolean";
  }
  return info;
}

// The `$ref` names a slot allows: one for `$ref`, several for anyOf/oneOf.
std::vector<std::string> slotRefNames(const Value& s) {
  std::vector<std::string> names;
  auto nameOf = [](const Value& o) -> std::string {
    for (const auto& kv : o.asObject())
      if (kv.first == "$ref" && kv.second.tag() == Value::Tag::String) {
        const std::string& r = kv.second.asString();
        size_t slash = r.rfind('/');
        return slash == std::string::npos ? r : r.substr(slash + 1);
      }
    return std::string();
  };
  const Value* list = s.find("anyOf");
  if (!list) list = s.find("oneOf");
  if (list && list->tag() == Value::Tag::Array) {
    for (const auto& o : list->asArray())
      if (o.tag() == Value::Tag::Object) names.push_back(nameOf(o));
  } else {
    names.push_back(nameOf(s));
  }
  return names;
}

// True when every option of the slot is a `$ref` to a component.
bool isOnlyComponentSlot(const Value& s, const MaterializeCtx& ctx) {
  std::vector<std::string> names = slotRefNames(s);
  if (names.empty()) return false;
  for (const auto& n : names) {
    if (n.empty() || !ctx.cat || !ctx.cat->components.has(n)) return false;
  }
  return true;
}

bool checkTypeMismatch(const Value& value, const ScalarTypeInfo& info, std::string& expected,
                       std::string& actual) {
  const std::string actualType = jsType(value);
  if (info.hasEnum) {
    if (!isScalarTypeName(actualType)) return false;
    for (const auto& e : info.enumValues)
      if (deepEqual(e, value)) return false;
    std::string list;
    bool first = true;
    for (const auto& e : info.enumValues) {
      if (!first) list += ", ";
      first = false;
      list += jsonSerialize(e);
    }
    expected = "one of [" + list + "]";
    actual = jsonSerialize(value);
    return true;
  }
  if (!info.expectedType.empty() && info.expectedType != actualType) {
    expected = info.expectedType;
    actual = jsType(value);
    return true;
  }
  return false;
}

// A component element in a data slot: slots that admit components stay unchecked, a slot
// declaring a plain-data shape can never be satisfied by a component.
bool validateElementPosition(const ElementNode& element, const Value& s,
                             const std::string& component, const std::string& path,
                             MaterializeCtx& ctx) {
  if (isCompositeSchema(s)) return false;
  if (s.hasKey("type") || s.hasKey("enum") || s.hasKey("const")) {
    ValidationIssue issue;
    issue.code = "type-mismatch";
    const Value* type = s.find("type");
    issue.expected = (type && type->tag() == Value::Tag::String) ? type->asString() : "a literal value";
    issue.actual = "component \"" + element.typeName + "\"";
    pushValidationIssue(ctx, component, path, issue);
    return true;
  }
  return false;
}

bool validateLeafValue(const Value& value, const Value& s, const std::string& component,
                       const std::string& path, MaterializeCtx& ctx) {
  const ScalarTypeInfo leaf = scalarTypeInfo(s);
  if (leaf.expectedType.empty() && !leaf.hasEnum) return false;
  if (leaf.hasEnum && ctx.partial) return false;
  std::string expected, actual;
  if (checkTypeMismatch(value, leaf, expected, actual)) {
    ValidationIssue issue;
    issue.code = "type-mismatch";
    issue.expected = expected;
    issue.actual = actual;
    pushValidationIssue(ctx, component, path, issue);
    return true;
  }
  return false;
}

Checked validateObjectValue(const Value& value, const Value& s, const std::string& component,
                            const std::string& path, MaterializeCtx& ctx);

Checked validateArrayValue(const Value& value, const Value& s, const std::string& component,
                           const std::string& path, MaterializeCtx& ctx) {
  if (value.tag() != Value::Tag::Array) {
    ValidationIssue issue;
    issue.code = "type-mismatch";
    issue.expected = "array";
    issue.actual = jsType(value);
    pushValidationIssue(ctx, component, path, issue);
    return {Checked::Kind::Invalid, Value::null()};
  }
  const Value* items = s.find("items");
  if (!items || items->tag() != Value::Tag::Object) return {Checked::Kind::Value, value};

  std::vector<Value> out;
  bool copying = false;
  for (size_t i = 0; i < value.asArray().size(); i++) {
    Checked next =
        validateSchemaValue(value.asArray()[i], *items, component, path + "/" + std::to_string(i), ctx);
    const bool unchanged = next.kind == Checked::Kind::Value &&
                           deepEqual(next.value, value.asArray()[i]);
    if (!unchanged && !copying) {
      copying = true;
      out.assign(value.asArray().begin(), value.asArray().begin() + (long)i);
    }
    if (copying && next.kind != Checked::Kind::Invalid) out.push_back(next.value);
  }
  if (!copying) return {Checked::Kind::Value, value};
  return {Checked::Kind::Value, Value::array(std::move(out))};
}

Checked validateObjectValue(const Value& value, const Value& s, const std::string& component,
                            const std::string& path, MaterializeCtx& ctx) {
  if (value.tag() != Value::Tag::Object) {
    ValidationIssue issue;
    issue.code = "type-mismatch";
    issue.expected = "object";
    issue.actual = jsType(value);
    pushValidationIssue(ctx, component, path, issue);
    return {Checked::Kind::Invalid, Value::null()};
  }
  const Value* props = s.find("properties");
  if (props && props->tag() != Value::Tag::Object) props = nullptr;
  std::vector<std::string> required;
  if (const Value* req = s.find("required"); req && req->tag() == Value::Tag::Array)
    for (const auto& r : req->asArray())
      if (r.tag() == Value::Tag::String) required.push_back(r.asString());

  Value out = value;
  bool copying = false;
  bool invalid = false;

  // Structural checks are streaming-sensitive: only run on complete input.
  if (!ctx.partial) {
    for (const auto& key : required) {
      const bool present = value.hasKey(key);
      const Value* child = present ? value.find(key) : nullptr;
      if (!present || (child && child->isNull())) {
        Value fallback;
        const Value* propSchema = props ? props->find(key) : nullptr;
        if (propSchema && schemaDefaultValue(*propSchema, fallback)) {
          if (!copying) {
            copying = true;
            out = value;
          }
          out.set(key, fallback);
          continue;
        }
        ValidationIssue issue;
        issue.code = present ? "null-required" : "missing-required";
        pushValidationIssue(ctx, component, path + "/" + key, issue);
        invalid = true;
      }
    }
  }

  if (props) {
    for (const auto& kv : props->asObject()) {
      const std::string& key = kv.first;
      if (!value.hasKey(key)) continue;
      const Value& sub = kv.second;
      Checked next = validateSchemaValue(value.get(key), sub, component, path + "/" + key, ctx);
      bool isRequired = false;
      for (const auto& r : required)
        if (r == key) isRequired = true;
      if (next.kind == Checked::Kind::Invalid) {
        Value dflt;
        const bool hasDefault = schemaDefaultValue(sub, dflt);
        next = resolveInvalidValue(isRequired, dflt, hasDefault);
        if (next.kind == Checked::Kind::Invalid) {
          invalid = true;
          continue;
        }
      }
      if (next.kind == Checked::Kind::Value && deepEqual(next.value, value.get(key))) continue;
      if (!copying) {
        copying = true;
        out = value;
      }
      if (next.kind == Checked::Kind::Omit) {
        auto& entries = out.asObject();
        for (size_t i = 0; i < entries.size(); i++) {
          if (entries[i].first == key) {
            entries.erase(entries.begin() + (long)i);
            break;
          }
        }
      } else {
        out.set(key, next.value);
      }
    }
  }

  if (invalid) return {Checked::Kind::Invalid, Value::null()};
  return {Checked::Kind::Value, out};
}

} // namespace

bool schemaDefaultValue(const Value& property, Value& out) {
  if (property.tag() != Value::Tag::Object) return false;
  for (const auto& kv : property.asObject()) {
    if (kv.first == "default") {
      out = kv.second;
      return true;
    }
  }
  return false;
}

std::string getTypeFromSchema(const Value& property) {
  if (property.tag() != Value::Tag::Object) return std::string();
  for (const auto& kv : property.asObject()) {
    if (kv.first == "$ref" && kv.second.tag() == Value::Tag::String) {
      const std::string& r = kv.second.asString();
      size_t slash = r.rfind('/');
      return slash == std::string::npos ? r : r.substr(slash + 1);
    }
  }
  const ScalarTypeInfo leaf = scalarTypeInfo(property);
  if (leaf.hasEnum) {
    std::string out;
    bool first = true;
    for (const auto& v : leaf.enumValues) {
      if (!first) out += "|";
      first = false;
      out += jsonSerialize(v);
    }
    return out;
  }
  if (!leaf.expectedType.empty()) return leaf.expectedType;
  for (const auto& kv : property.asObject())
    if (kv.first == "type" && kv.second.tag() == Value::Tag::String) return kv.second.asString();
  return std::string();
}

std::string buildParamsSignature(const std::string& component,
                                 const std::vector<ParamDef>& params) {
  std::string out = component + "(";
  bool first = true;
  for (const auto& p : params) {
    if (!first) out += ", ";
    first = false;
    const std::string type = getTypeFromSchema(p.schema);
    const std::string marked = p.required ? p.name + "*" : p.name;
    out += type.empty() ? marked : marked + ": " + type;
  }
  out += ")";
  return out;
}

void pushValidationIssue(MaterializeCtx& ctx, const std::string& component,
                         const std::string& path, const ValidationIssue& issue) {
  ValidationError error;
  error.code = issue.code;
  error.component = component;
  error.path = path;
  if (issue.code == "type-mismatch") {
    error.message = "field \"" + path + "\" expects " + issue.expected + " but got " + issue.actual;
  } else if (issue.code == "missing-required") {
    error.message = "missing required field \"" + path + "\"" +
                    (issue.signature.empty() ? "" : " — signature: " + issue.signature);
  } else if (issue.code == "null-required") {
    error.message = "required field \"" + path + "\" cannot be null" +
                    (issue.signature.empty() ? "" : " — signature: " + issue.signature);
  } else if (issue.code == "unknown-component") {
    std::string available;
    for (size_t i = 0; i < issue.available.size(); i++) {
      if (i) available += ", ";
      available += issue.available[i];
    }
    error.message = "Unknown component \"" + component + "\" — not found in catalog or builtins" +
                    (available.empty() ? std::string() : ". Available components: " + available);
  } else if (issue.code == "inline-reserved") {
    error.message = component +
                    "() must be declared as a top-level statement, not used inline as a value";
  } else if (issue.code == "excess-args") {
    error.message = component + " takes " + std::to_string(issue.declared) + " arg(s), got " +
                    std::to_string(issue.got) + " (" + std::to_string(issue.got - issue.declared) +
                    " excess dropped)";
  } else if (issue.code == "unknown-function") {
    error.message = "Unknown function \"@" + component +
                    "\": not a built-in or action step. The call evaluates to null";
  } else if (issue.code == "query-cycle") {
    std::string cycle;
    for (size_t i = 0; i < issue.cycle.size(); i++) {
      if (i) cycle += ", ";
      cycle += issue.cycle[i];
    }
    error.message = "Queries " + cycle +
                    " read each other's results, so none of them can run first. They do not run";
  } else if (issue.code == "no-root") {
    if (issue.reason == "not-component") error.message = "root does not evaluate to a component";
    else if (issue.reason == "fallback")
      error.message = "No root statement. Rendering the first statement that calls the root "
                      "component " + component;
    else if (!component.empty())
      error.message = "No root statement, and no statement calls the root component " + component;
    else error.message = "No root statement";
  }
  error.statementId = ctx.currentStatementId;
  error.hasStatementId = ctx.hasCurrentStatementId;
  if (issue.code == "no-root" && issue.reason == "fallback") error.severity = "warning";
  ctx.errors.push_back(std::move(error));
}

Checked resolveInvalidValue(bool required, const Value& defaultValue, bool hasDefault) {
  if (hasDefault) return {Checked::Kind::Value, defaultValue};
  return {required ? Checked::Kind::Invalid : Checked::Kind::Omit, Value::null()};
}

Checked validateSchemaValue(const Value& value, const Value& schema, const std::string& component,
                            const std::string& path, MaterializeCtx& ctx) {
  if (schema.tag() != Value::Tag::Object) return {Checked::Kind::Value, value};
  if (value.isNull()) return {Checked::Kind::Value, value};
  if (isASTNode(value)) return {Checked::Kind::Value, value};
  if (value.tag() == Value::Tag::Element) {
    const bool bad = validateElementPosition(*value.asElement(), schema, component, path, ctx);
    return {bad ? Checked::Kind::Invalid : Checked::Kind::Value, value};
  }
  if (isCompositeSchema(schema)) {
    if (!isOnlyComponentSlot(schema, ctx)) return {Checked::Kind::Value, value};
    ValidationIssue issue;
    issue.code = "type-mismatch";
    std::vector<std::string> names = slotRefNames(schema);
    for (size_t i = 0; i < names.size(); i++) {
      if (i) issue.expected += " | ";
      issue.expected += names[i];
    }
    if (value.tag() == Value::Tag::Array) issue.actual = "array";
    else if (value.tag() == Value::Tag::Object) issue.actual = "plain object";
    else issue.actual = jsType(value);
    pushValidationIssue(ctx, component, path, issue);
    return {Checked::Kind::Invalid, Value::null()};
  }
  const Value* type = nullptr;
  for (const auto& kv : schema.asObject())
    if (kv.first == "type") type = &kv.second;
  const std::string typeName =
      (type && type->tag() == Value::Tag::String) ? type->asString() : std::string();
  if (typeName == "object")
    return validateObjectValue(value, schema, component, path, ctx);
  if (typeName == "array") return validateArrayValue(value, schema, component, path, ctx);
  if (validateLeafValue(value, schema, component, path, ctx))
    return {Checked::Kind::Invalid, Value::null()};
  return {Checked::Kind::Value, value};
}

} // namespace detail
} // namespace openui
