// openui_lang — internal.hpp
// Declarations shared by the parser's schema-aware materialization and validation passes.
// Not part of the public API.
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "openui_lang/parser.hpp"
#include "openui_lang/schema.hpp"
#include "openui_lang/value.hpp"

namespace openui {
namespace detail {

// A structured validation issue; the message template lives in pushValidationIssue
// so every error of a kind reads identically (language.md §8.3).
struct ValidationIssue {
  std::string code;
  std::string expected;
  std::string actual;
  std::string signature;
  std::vector<std::string> available;
  int declared = 0;
  int got = 0;
  std::vector<std::string> cycle;
  std::string reason; // no-root: "missing" | "not-component" | "fallback"
};

struct MaterializeCtx {
  std::map<std::string, ASTPtr> syms;
  const ParamMap* cat = nullptr;
  std::vector<ValidationError> errors;
  std::vector<std::string> unres;
  std::set<std::string> visited;
  bool partial = false;
  std::string currentStatementId;
  bool hasCurrentStatementId = false;
  std::set<std::string> unreached;
  std::map<std::string, Value> memo;
};

// The result of checking a value against a schema fragment.
struct Checked {
  enum class Kind { Value, Invalid, Omit };
  Kind kind = Kind::Value;
  Value value;
};

void pushValidationIssue(MaterializeCtx& ctx, const std::string& component,
                         const std::string& path, const ValidationIssue& issue);

bool schemaDefaultValue(const Value& property, Value& out);
std::string getTypeFromSchema(const Value& property);
std::string buildParamsSignature(const std::string& component, const std::vector<ParamDef>& params);

Checked validateSchemaValue(const Value& value, const Value& schema, const std::string& component,
                            const std::string& path, MaterializeCtx& ctx);
Checked resolveInvalidValue(bool required, const Value& defaultValue, bool hasDefault);

Value materializeValue(const ASTPtr& node, MaterializeCtx& ctx);
ASTPtr materializeExpr(const ASTPtr& node, MaterializeCtx& ctx);
bool containsDynamicValue(const Value& v);

// A component call: not an `@` function, built-in, Query or Mutation.
bool isComponentCall(const ASTNode* node);

} // namespace detail
} // namespace openui
