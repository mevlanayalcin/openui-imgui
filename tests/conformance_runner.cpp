// openui_imgui — conformance runner
// Runs every official case under OPENUI_FIXTURES_DIR: the 58 program cases (input.oui or
// chunks.json, plus patch.oui for editing), the 12 interactions.json cases driven through
// the headless runtime, and state/005-validation-rules/validation.json — 71 cases total.
//
// Comparison follows spec/fixtures/1.0/README.md: `errors` as a multiset whose entries
// match on the keys they list, `unresolved`/`orphans` as sets, everything else exactly.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "openui_lang/evaluator.hpp"
#include "openui_lang/parser.hpp"
#include "openui_lang/schema.hpp"
#include "openui_lang/serialize.hpp"
#include "openui_lang/value.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace openui;

// ─── Fixture loading ────────────────────────────────────────────────────────

namespace {

std::string readFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot read " + path.string());
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

std::vector<std::string> subdirs(const fs::path& path) {
  std::vector<std::string> out;
  if (!fs::exists(path)) return out;
  for (const auto& entry : fs::directory_iterator(path))
    if (entry.is_directory()) out.push_back(entry.path().filename().string());
  std::sort(out.begin(), out.end());
  return out;
}

// ─── Value <-> JSON ─────────────────────────────────────────────────────────

json toJson(const Value& value) {
  switch (value.tag()) {
    case Value::Tag::Null:
    case Value::Tag::Invalid:
    case Value::Tag::AST:
      return nullptr;
    case Value::Tag::Bool: return value.asBool();
    case Value::Tag::Number: {
      const double n = value.asNumber();
      if (std::isfinite(n) && n == std::floor(n) && std::fabs(n) < 9007199254740992.0)
        return (long long)n;
      return n;
    }
    case Value::Tag::String: return value.asString();
    case Value::Tag::Array: {
      json out = json::array();
      for (const auto& item : value.asArray()) out.push_back(toJson(item));
      return out;
    }
    case Value::Tag::Object: {
      json out = json::object();
      for (const auto& kv : value.asObject()) out[kv.first] = toJson(kv.second);
      return out;
    }
    case Value::Tag::Element: {
      auto el = value.asElement();
      if (!el) return nullptr;
      json props = json::object();
      for (const auto& kv : el->props) props[kv.first] = toJson(kv.second);
      return json{{"type", el->typeName}, {"props", props}};
    }
    case Value::Tag::Binding: {
      auto binding = value.asBinding();
      return json{{"$binding", binding ? binding->target : std::string()}};
    }
    case Value::Tag::ActionPlan: {
      json actions = json::array();
      if (value.asPlan()) {
        for (const auto& step : value.asPlan()->steps) {
          json args = json::array();
          std::string action;
          if (step.type == "continue_conversation") {
            action = "ToAssistant";
            args.push_back(step.message);
            if (step.context) args.push_back(toJson(*step.context));
          } else if (step.type == "open_url") {
            action = "OpenUrl";
            args.push_back(step.url);
          } else if (step.type == "set") {
            action = "Set";
            args.push_back(step.target);
          } else if (step.type == "reset") {
            action = "Reset";
            for (const auto& target : step.targets) args.push_back(target);
          } else if (step.type == "run") {
            action = "Run";
            args.push_back(step.statementId);
          } else {
            action = step.name;
            for (const auto& kv : step.params.asObject()) args.push_back(toJson(kv.second));
          }
          actions.push_back(json{{"action", action}, {"args", args}});
        }
      }
      return json{{"actions", actions}};
    }
  }
  return nullptr;
}

Value fromJson(const json& value) {
  if (value.is_null()) return Value::null();
  if (value.is_boolean()) return Value::boolean(value.get<bool>());
  if (value.is_number()) return Value::number(value.get<double>());
  if (value.is_string()) return Value::string(value.get<std::string>());
  if (value.is_array()) {
    std::vector<Value> items;
    for (const auto& item : value) items.push_back(fromJson(item));
    return Value::array(std::move(items));
  }
  std::vector<std::pair<std::string, Value>> entries;
  for (auto it = value.begin(); it != value.end(); ++it) entries.emplace_back(it.key(), fromJson(it.value()));
  return Value::object(std::move(entries));
}

bool same(const json& a, const json& b) { return a == b; }

json at(const json& object, const std::string& key) {
  if (object.is_object() && object.contains(key)) return object[key];
  return nullptr;
}

json asSet(const json& value) {
  if (!value.is_array()) return value;
  std::set<std::string> unique;
  for (const auto& item : value) unique.insert(item.dump());
  json out = json::array();
  for (const auto& item : unique) out.push_back(json::parse(item));
  return out;
}

// Every expected entry claims its own actual entry, agreeing on the keys it lists.
bool claims(const json& expected, const json& actual) {
  std::vector<json> pool;
  if (actual.is_array())
    for (const auto& item : actual) pool.push_back(item);
  std::vector<json> entries;
  if (expected.is_array())
    for (const auto& item : expected) entries.push_back(item);

  std::sort(entries.begin(), entries.end(), [](const json& a, const json& b) {
    const size_t as = a.is_object() ? a.size() : 0;
    const size_t bs = b.is_object() ? b.size() : 0;
    return as > bs;
  });
  for (const auto& entry : entries) {
    bool found = false;
    for (size_t i = 0; i < pool.size(); i++) {
      bool matches = true;
      if (entry.is_object()) {
        for (auto it = entry.begin(); it != entry.end(); ++it) {
          if (!same(it.value(), at(pool[i], it.key()))) {
            matches = false;
            break;
          }
        }
      } else {
        matches = same(entry, pool[i]);
      }
      if (matches) {
        pool.erase(pool.begin() + (long)i);
        found = true;
        break;
      }
    }
    if (!found) return false;
  }
  return true;
}

// ─── The shared library and evaluation harness ──────────────────────────────

struct Harness {
  LibrarySpec spec;
  ParamMap cat;
  std::map<std::string, RuntimeFunction> functions;
  std::string rootName;

  static Harness load(const fs::path& libraryPath) {
    Harness harness;
    harness.spec = LibrarySpec::loadFile(libraryPath.string());
    harness.cat = harness.spec.compile();
    harness.rootName = harness.spec.root;
    RuntimeFunction upper;
    upper.params = Value::object({{"type", Value::string("object")},
                                  {"properties", Value::object({{"text", Value::object({{"type", Value::string("string")}})}})},
                                  {"required", Value::array({Value::string("text")})}});
    upper.returns = Value::object({{"type", Value::string("string")}});
    upper.fn = [](const Value& args) -> Value {
      const Value* text = args.find("text");
      std::string out = text ? jsToString(*text) : std::string();
      for (char& c : out)
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
      return Value::string(out);
    };
    harness.functions["Upper"] = std::move(upper);
    return harness;
  }

  std::vector<std::string> actionParamNames(const std::string& name) const {
    std::vector<std::string> keys;
    auto it = cat.callDefs.find(name);
    if (it != cat.callDefs.end())
      for (const auto& p : it->second.params) keys.push_back(p.name);
    return keys;
  }
};

struct Evaluation {
  json root;
  json errors;
  json errorObjects;
  json unresolved;
  json orphans;
  bool incomplete = false;
  json state;
  Value tree;
};

// Evaluates at stream end: no fetch has returned, so a query reads its defaults and a
// mutation is idle (fixtures README, "How the tree is summarized").
Evaluation evaluateResult(const ParseResult& result, const Harness& harness) {
  Store store;
  store.initialize(result.stateDeclarations, Value::object({}));

  EvaluationContext ctx;
  ctx.getState = [&store](const std::string& name) { return store.get(name); };
  ctx.cat = &harness.cat;
  ctx.functions = &harness.functions;
  ctx.resolveRef = [&result, &harness, &store](const std::string& name) -> Value {
    for (const auto& q : result.queryStatements) {
      if (q.statementId != name) continue;
      if (!q.defaultsAST) return Value::null();
      EvaluationContext inner;
      inner.getState = [&store](const std::string& n) { return store.get(n); };
      inner.cat = &harness.cat;
      inner.functions = &harness.functions;
      return evaluate(q.defaultsAST, inner);
    }
    for (const auto& m : result.mutationStatements)
      if (m.statementId == name)
        return Value::object({{"status", Value::string("idle")},
                              {"data", Value::null()},
                              {"error", Value::null()}});
    return Value::null();
  };

  std::vector<ValidationError> runtimeErrors;
  EvalTreeContext tree;
  tree.ctx = ctx;
  tree.cat = &harness.cat;
  tree.store = &store;
  tree.errors = &runtimeErrors;
  const Value root = evaluateRoot(result, tree);

  SummarizeOptions opts;
  opts.eval = [&ctx](const ASTPtr& ast) { return evaluate(ast, ctx); };
  opts.actionParams = [&harness](const std::string& name) {
    return harness.actionParamNames(name);
  };

  Evaluation out;
  out.tree = root;
  out.root = toJson(summarizeTree(root, opts));

  std::vector<ValidationError> allErrors = result.meta.errors;
  for (const auto& e : runtimeErrors) allErrors.push_back(e);
  json errors = json::array();
  json errorObjects = json::array();
  for (const auto& e : allErrors) {
    json entry = json{{"code", e.code}};
    if (e.hasStatementId) entry["statementId"] = e.statementId;
    errors.push_back(entry);
    json object = json{{"source", e.source}, {"code", e.code}};
    if (e.hasStatementId) object["statementId"] = e.statementId;
    if (!e.component.empty()) object["component"] = e.component;
    if (!e.path.empty()) object["path"] = e.path;
    errorObjects.push_back(object);
  }
  out.errors = errors;
  out.errorObjects = errorObjects;
  out.unresolved = json::array();
  for (const auto& name : result.meta.unresolved) out.unresolved.push_back(name);
  out.orphans = json::array();
  for (const auto& name : result.meta.orphaned) out.orphans.push_back(name);
  out.incomplete = result.meta.incomplete;
  out.state = toJson(result.stateDeclarations);
  return out;
}

// ─── Program cases ──────────────────────────────────────────────────────────

struct Comparison {
  std::vector<std::string> diffs;
};

void compareKey(const std::string& key, const json& expected, const Evaluation& actual,
                std::vector<std::string>& diffs) {
  const json got = [&]() -> json {
    if (key == "root") return actual.root;
    if (key == "errors") return actual.errors;
    if (key == "errorObjects") return actual.errorObjects;
    if (key == "unresolved") return actual.unresolved;
    if (key == "orphans") return actual.orphans;
    if (key == "incomplete") return actual.incomplete;
    if (key == "state") return actual.state;
    return nullptr;
  }();
  const json want = at(expected, key);

  bool ok = false;
  if (key == "errors")
    ok = (want.is_array() ? want.size() : 0) == (got.is_array() ? got.size() : 0) && claims(want, got);
  else if (key == "errorObjects")
    ok = claims(want, got);
  else if (key == "unresolved" || key == "orphans")
    ok = same(asSet(want), asSet(got));
  else
    ok = same(want, got);
  if (!ok) diffs.push_back(key + ": expected " + want.dump() + ", got " + got.dump());
}

std::vector<std::string> check(const std::string& id, const json& expected,
                               const ParseResult& result, const Harness& harness,
                               const std::optional<json>& statements) {
  const Evaluation actual = evaluateResult(result, harness);
  std::vector<std::string> diffs;
  const std::vector<std::string> required = {"root", "errors", "unresolved", "orphans", "incomplete"};
  for (const auto& key : required) compareKey(key, expected, actual, diffs);
  if (expected.contains("state")) compareKey("state", expected, actual, diffs);
  if (expected.contains("errorObjects")) compareKey("errorObjects", expected, actual, diffs);
  if (expected.contains("statements")) {
    if (!statements) {
      diffs.push_back("statements: expected " + at(expected, "statements").dump() + ", got none");
    } else if (!same(at(expected, "statements"), *statements)) {
      diffs.push_back("statements: expected " + at(expected, "statements").dump() + ", got " +
                      statements->dump());
    }
  }
  if (id.find("-roundtrip-") != std::string::npos && !actual.tree.isNull()) {
    const std::string text = jsonToOpenUI(actual.tree, harness.cat);
    const ParseResult again = parseProgram(text, harness.cat, harness.rootName);
    const Evaluation roundtrip = evaluateResult(again, harness);
    if (!same(roundtrip.root, at(expected, "root")))
      diffs.push_back("roundtrip: " + text + " parses to " + roundtrip.root.dump());
  }
  return diffs;
}

json statementsOf(const std::string& merged) {
  json out = json::array();
  std::istringstream stream(merged);
  std::string line;
  while (std::getline(stream, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    size_t i = 0;
    if (i < line.size() && line[i] == '$') i++;
    size_t start = i;
    while (i < line.size()) {
      const char c = line[i];
      const bool ident = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                         (c >= '0' && c <= '9') || c == '_';
      if (!ident) break;
      i++;
    }
    if (i == start) continue;
    const std::string name = line.substr(0, i);
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
    if (i >= line.size() || line[i] != '=') continue;
    if (i + 1 < line.size() && line[i + 1] == '=') continue;
    out.push_back(name);
  }
  return out;
}

std::vector<std::string> runProgramCase(const std::string& id, const fs::path& dir,
                                        const Harness& harness) {
  const json expected = json::parse(readFile(dir / "expected.json"));
  std::vector<std::string> diffs;

  if (fs::exists(dir / "chunks.json")) {
    const json chunks = json::parse(readFile(dir / "chunks.json"));
    StreamingParser parser(&harness.cat, harness.rootName);
    ParseResult streamed;
    for (size_t i = 0; i < chunks.size(); i++) {
      const bool last = i + 1 == chunks.size();
      streamed = parser.push(chunks[i].get<std::string>(), last);
    }
    streamed = parser.getResult(true);
    for (const auto& diff : check(id, expected, streamed, harness, std::nullopt))
      diffs.push_back("streamed " + diff);

    std::string joined;
    for (const auto& chunk : chunks) joined += chunk.get<std::string>();
    const ParseResult batch = parseProgram(joined, harness.cat, harness.rootName);
    for (const auto& diff : check(id, expected, batch, harness, std::nullopt))
      diffs.push_back("batch " + diff);
    return diffs;
  }

  const std::string input = readFile(dir / "input.oui");
  if (!fs::exists(dir / "patch.oui")) {
    const ParseResult result = parseProgram(input, harness.cat, harness.rootName);
    return check(id, expected, result, harness, std::nullopt);
  }
  const std::string merged = mergeStatements(input, readFile(dir / "patch.oui"));
  const ParseResult result = parseProgram(merged, harness.cat, harness.rootName);
  return check(id, expected, result, harness, statementsOf(merged));
}

// ─── Validation rules case ──────────────────────────────────────────────────

std::vector<std::string> runValidationCase(const fs::path& dir) {
  const json document = json::parse(readFile(dir / "validation.json"));
  std::vector<std::string> diffs;
  int index = 0;
  for (const auto& item : document["cases"]) {
    const Value rules = fromJson(item["rules"]);
    const Value value = fromJson(item["value"]);
    const bool wantValid = item["valid"].get<bool>();
    const std::string error = validate(value, parseStructuredRules(rules));
    if (error.empty() != wantValid) {
      diffs.push_back("case " + std::to_string(index) + " " + item["rules"].dump() + " " +
                      item["value"].dump() + ": got " +
                      (error.empty() ? std::string("valid") : "\"" + error + "\""));
    }
    index++;
  }
  return diffs;
}

// ─── Interaction cases ──────────────────────────────────────────────────────

json eventJson(const ActionEvent& event) {
  json out = json{{"type", event.type},
                  {"params", toJson(event.params)},
                  {"humanFriendlyMessage", event.humanFriendlyMessage},
                  {"formState", toJson(event.formState)}};
  if (event.hasFormName) out["formName"] = event.formName;
  return out;
}

std::vector<std::string> runInteractionsCase(const std::string& id, const fs::path& dir,
                                             const Harness& harness) {
  const std::string program = readFile(dir / "input.oui");
  const json document = json::parse(readFile(dir / "interactions.json"));
  const json steps = document["interactions"];
  const json expected = document["expected"];
  std::vector<std::string> diffs;

  Runtime runtime(harness.cat, harness.rootName);
  runtime.setFunctions(&harness.functions);
  std::vector<json> toolCalls;

  auto setTool = [&](const std::string& name, const json& result) {
    runtime.setTool(name, [&toolCalls, name, result](const Value& args, const std::string&) {
      toolCalls.push_back(json{{"tool", name}, {"args", toJson(args)}});
      return fromJson(result);
    });
  };

  size_t index = 0;
  // Tool steps before the first user step apply before the program mounts.
  for (; index < steps.size() && steps[index].contains("tool"); index++)
    setTool(steps[index]["tool"].get<std::string>(), steps[index]["result"]);

  runtime.mount(program);
  runtime.settle();

  for (; index < steps.size(); index++) {
    const json& step = steps[index];
    if (step.contains("tool")) {
      setTool(step["tool"].get<std::string>(), step["result"]);
      continue;
    }
    std::string statementId;
    std::string text;
    bool isType = false;
    if (step.contains("type")) {
      statementId = step["type"][0].get<std::string>();
      text = step["type"][1].get<std::string>();
      isType = true;
    } else {
      statementId = step["click"].get<std::string>();
    }
    const bool handled = isType ? runtime.typeText(statementId, text)
                               : runtime.click(statementId);
    if (!handled) {
      diffs.push_back("step " + std::to_string(index) + ": nothing rendered for " + statementId);
      break;
    }
    runtime.settle();
  }

  json events = json::array();
  for (const auto& event : runtime.events()) events.push_back(eventJson(event));
  const json wantEvents = at(expected, "events");
  bool eventsOk = wantEvents.is_array() && events.size() == wantEvents.size();
  if (eventsOk) {
    for (size_t i = 0; i < wantEvents.size(); i++) {
      for (auto it = wantEvents[i].begin(); it != wantEvents[i].end(); ++it) {
        if (!same(it.value(), at(events[i], it.key()))) eventsOk = false;
      }
    }
  }
  if (!eventsOk) diffs.push_back("events: expected " + wantEvents.dump() + ", got " + events.dump());

  const json wantState = at(expected, "state");
  if (wantState.is_object()) {
    for (auto it = wantState.begin(); it != wantState.end(); ++it) {
      const json got = toJson(runtime.store().get(it.key()));
      if (!same(it.value(), got))
        diffs.push_back("state " + it.key() + ": expected " + it.value().dump() + ", got " + got.dump());
    }
  }

  if (expected.contains("toolCalls")) {
    std::vector<json> calls;
    for (const auto& call : toolCalls) {
      if (!calls.empty() && calls.back() == call) continue; // consecutive identical calls count once
      calls.push_back(call);
    }
    json got = json::array();
    for (const auto& call : calls) got.push_back(call);
    if (!same(at(expected, "toolCalls"), got))
      diffs.push_back("toolCalls: expected " + at(expected, "toolCalls").dump() + ", got " + got.dump());
  }
  return diffs;
}

} // namespace

// ─── Main ───────────────────────────────────────────────────────────────────

int main(int argc, char** argv) {
  std::string fixtures = OPENUI_FIXTURES_DIR_DEFAULT;
  if (argc > 1) fixtures = argv[1];
  const fs::path root(fixtures);
  if (!fs::exists(root / "library.json")) {
    std::cerr << "FAIL cannot find library.json under " << fixtures << "\n";
    return 2;
  }

  Harness harness;
  try {
    harness = Harness::load(root / "library.json");
  } catch (const std::exception& e) {
    std::cerr << "FAIL loading library.json: " << e.what() << "\n";
    return 2;
  }

  int passed = 0;
  int failed = 0;
  int programCases = 0;
  int interactionCases = 0;
  int validationCases = 0;
  std::vector<std::string> failures;

  auto report = [&](const std::string& id, const std::vector<std::string>& diffs) {
    if (diffs.empty()) {
      std::cout << "PASS " << id << "\n";
      passed++;
      return;
    }
    failed++;
    std::cout << "FAIL " << id << "\n";
    for (const auto& diff : diffs) std::cout << "     " << diff << "\n";
    failures.push_back(id);
  };

  for (const auto& area : subdirs(root)) {
    if (area == "library.json") continue;
    for (const auto& name : subdirs(root / area)) {
      const fs::path dir = root / area / name;
      const std::string id = area + "/" + name;
      try {
        if (fs::exists(dir / "validation.json")) {
          validationCases++;
          report(id, runValidationCase(dir));
        } else if (fs::exists(dir / "expected.json")) {
          programCases++;
          report(id, runProgramCase(id, dir, harness));
        } else {
          // A case folder always holds a checkable file; anything else is a runner bug.
          report(id, {"no expected.json and no validation.json"});
        }
        if (fs::exists(dir / "interactions.json")) {
          interactionCases++;
          report(id + "#interactions", runInteractionsCase(id, dir, harness));
        }
      } catch (const std::exception& e) {
        report(id, {std::string("exception: ") + e.what()});
      }
    }
  }

  std::cout << "\ndiscovered " << programCases << " program cases, " << interactionCases
            << " interaction cases, " << validationCases << " validation cases ("
            << (programCases + interactionCases + validationCases) << " total)\n";
  std::cout << passed << " passed, " << failed << " failed\n";
  if (failed != 0) {
    std::cout << "failed cases:";
    for (const auto& id : failures) std::cout << " " << id;
    std::cout << "\n";
    return 1;
  }
  return 0;
}
