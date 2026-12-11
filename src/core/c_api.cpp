// openui_lang — c_api.cpp
// The C99 ABI: parser lifetime, streaming, evaluation, state and edit merge.
#include "openui_lang/c_api.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <optional>
#include <string>
#include <vector>

#include "openui_lang/evaluator.hpp"
#include "openui_lang/parser.hpp"
#include "openui_lang/schema.hpp"
#include "openui_lang/value.hpp"

struct openui_parser {
  openui::LibrarySpec spec;
  openui::ParamMap cat;
  std::optional<openui::StreamingParser> stream;
  openui::ParseResult result;
  openui::Store store;
  std::string error;
  bool haveResult = false;
};

namespace {

char* dupString(const std::string& text) {
  char* out = (char*)std::malloc(text.size() + 1);
  if (!out) return nullptr;
  std::memcpy(out, text.data(), text.size());
  out[text.size()] = '\0';
  return out;
}

// The canonical result JSON: { root, errors, unresolved, orphans, incomplete, state }.
std::string resultJson(openui_parser* parser) {
  using namespace openui;
  EvaluationContext ctx;
  ctx.getState = [parser](const std::string& name) { return parser->store.get(name); };
  ctx.cat = &parser->cat;
  ctx.resolveRef = [parser](const std::string& name) -> Value {
    for (const auto& q : parser->result.queryStatements) {
      if (q.statementId != name) continue;
      if (!q.defaultsAST) return Value::null();
      EvaluationContext inner;
      inner.getState = [parser](const std::string& n) { return parser->store.get(n); };
      inner.cat = &parser->cat;
      return evaluate(q.defaultsAST, inner);
    }
    for (const auto& m : parser->result.mutationStatements) {
      if (m.statementId != name)
        continue;
      return Value::object({{"status", Value::string("idle")},
                            {"data", Value::null()},
                            {"error", Value::null()}});
    }
    return Value::null();
  };

  EvalTreeContext tree;
  tree.ctx = ctx;
  tree.cat = &parser->cat;
  tree.store = &parser->store;
  std::vector<ValidationError> runtimeErrors;
  tree.errors = &runtimeErrors;
  const Value root = evaluateRoot(parser->result, tree);

  SummarizeOptions opts;
  opts.eval = [&ctx](const ASTPtr& ast) { return evaluate(ast, ctx); };
  opts.actionParams = [parser](const std::string& name) {
    std::vector<std::string> keys;
    auto it = parser->cat.callDefs.find(name);
    if (it != parser->cat.callDefs.end())
      for (const auto& p : it->second.params) keys.push_back(p.name);
    return keys;
  };

  Value errors = Value::array({});
  std::vector<Value> errorList;
  auto pushError = [&errorList](const ValidationError& e) {
    std::vector<std::pair<std::string, Value>> fields;
    fields.emplace_back("source", Value::string(e.source));
    fields.emplace_back("code", Value::string(e.code));
    if (e.hasStatementId) fields.emplace_back("statementId", Value::string(e.statementId));
    if (!e.component.empty()) fields.emplace_back("component", Value::string(e.component));
    if (!e.path.empty()) fields.emplace_back("path", Value::string(e.path));
    fields.emplace_back("message", Value::string(e.message));
    if (!e.hint.empty()) fields.emplace_back("hint", Value::string(e.hint));
    if (!e.toolName.empty()) fields.emplace_back("toolName", Value::string(e.toolName));
    if (!e.severity.empty()) fields.emplace_back("severity", Value::string(e.severity));
    errorList.push_back(Value::object(std::move(fields)));
  };
  for (const auto& e : parser->result.meta.errors) pushError(e);
  for (const auto& e : runtimeErrors) pushError(e);
  errors = Value::array(errorList);

  std::vector<Value> unresolved;
  for (const auto& name : parser->result.meta.unresolved) unresolved.push_back(Value::string(name));
  std::vector<Value> orphans;
  for (const auto& name : parser->result.meta.orphaned) orphans.push_back(Value::string(name));

  const Value out = Value::object({
      {"root", summarizeTree(root, opts)},
      {"errors", errors},
      {"unresolved", Value::array(std::move(unresolved))},
      {"orphans", Value::array(std::move(orphans))},
      {"incomplete", Value::boolean(parser->result.meta.incomplete)},
      {"state", parser->store.getSnapshot()},
  });
  return jsonSerialize(out, 2);
}

std::string evaluateJson(openui_parser* parser) {
  using namespace openui;
  EvaluationContext ctx;
  ctx.getState = [parser](const std::string& name) { return parser->store.get(name); };
  ctx.cat = &parser->cat;
  ctx.resolveRef = [parser](const std::string& name) -> Value {
    for (const auto& q : parser->result.queryStatements) {
      if (q.statementId != name) continue;
      if (!q.defaultsAST) return Value::null();
      EvaluationContext inner;
      inner.getState = [parser](const std::string& n) { return parser->store.get(n); };
      inner.cat = &parser->cat;
      return evaluate(q.defaultsAST, inner);
    }
    return Value::null();
  };
  EvalTreeContext tree;
  tree.ctx = ctx;
  tree.cat = &parser->cat;
  tree.store = &parser->store;
  const Value root = evaluateRoot(parser->result, tree);
  SummarizeOptions opts;
  opts.eval = [&ctx](const ASTPtr& ast) { return evaluate(ast, ctx); };
  return jsonSerialize(summarizeTree(root, opts), 2);
}

} // namespace

extern "C" {

openui_parser* openui_parser_create(const char* library_json, const char* root_name) {
  if (!library_json) return nullptr;
  auto* parser = new openui_parser();
  try {
    parser->spec = openui::LibrarySpec::load(library_json);
    parser->cat = parser->spec.compile();
    const std::string root = root_name && *root_name ? std::string(root_name) : parser->spec.root;
    parser->stream.emplace(&parser->cat, root);
    parser->result = openui::ParseResult{};
    parser->result.root = openui::Value::null();
    parser->result.stateDeclarations = openui::Value::object({});
  } catch (const std::exception& e) {
    delete parser;
    return nullptr;
  }
  return parser;
}

int openui_parser_push(openui_parser* parser, const char* chunk, int complete) {
  if (!parser || !chunk) return 0;
  try {
    parser->result = parser->stream->push(chunk, complete != 0);
    parser->store.initialize(parser->result.stateDeclarations, openui::Value::object({}));
    parser->haveResult = true;
    parser->error.clear();
    return 1;
  } catch (const std::exception& e) {
    parser->error = e.what();
    return 0;
  }
}

char* openui_parser_finish(openui_parser* parser) {
  if (!parser) return nullptr;
  try {
    parser->result = parser->stream->finish();
    parser->store.initialize(parser->result.stateDeclarations, openui::Value::object({}));
    parser->haveResult = true;
    parser->error.clear();
    return dupString(resultJson(parser));
  } catch (const std::exception& e) {
    parser->error = e.what();
    return nullptr;
  }
}

char* openui_parser_eval_json(openui_parser* parser) {
  if (!parser) return nullptr;
  try {
    parser->error.clear();
    return dupString(evaluateJson(parser));
  } catch (const std::exception& e) {
    parser->error = e.what();
    return nullptr;
  }
}

char* openui_parser_result_json(openui_parser* parser) {
  if (!parser) return nullptr;
  try {
    parser->result = parser->stream->getResult(false);
    parser->error.clear();
    return dupString(resultJson(parser));
  } catch (const std::exception& e) {
    parser->error = e.what();
    return nullptr;
  }
}

int openui_state_set_json(openui_parser* parser, const char* json) {
  if (!parser || !json) return 0;
  try {
    const openui::Value values = openui::jsonParse(json);
    if (values.tag() != openui::Value::Tag::Object) {
      parser->error = "state must be a JSON object";
      return 0;
    }
    for (const auto& kv : values.asObject()) parser->store.set(kv.first, kv.second);
    parser->error.clear();
    return 1;
  } catch (const std::exception& e) {
    parser->error = e.what();
    return 0;
  }
}

char* openui_state_get_json(openui_parser* parser) {
  if (!parser) return nullptr;
  return dupString(openui::jsonSerialize(parser->store.getSnapshot(), 2));
}

char* openui_parser_merge_patch(openui_parser* parser, const char* patch) {
  if (!parser || !patch) return nullptr;
  try {
    parser->error.clear();
    return dupString(parser->stream->mergePatch(patch));
  } catch (const std::exception& e) {
    parser->error = e.what();
    return nullptr;
  }
}

const char* openui_last_error(openui_parser* parser) {
  if (!parser || parser->error.empty()) return nullptr;
  return parser->error.c_str();
}

void openui_free_string(char* text) { std::free(text); }

void openui_parser_destroy(openui_parser* parser) { delete parser; }

} // extern "C"
