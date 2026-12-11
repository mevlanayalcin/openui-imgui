// openui_lang — schema.hpp
// LibrarySpec: loads library.json and the standard-library JSON form, compiles the
// validation schema into positional ParamDefs, tracks bindable `$binding` props and the
// custom `@` function / action registry, extends a library, and generates the system prompt
// (prompt.md §2, §4, §5).
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "openui_lang/value.hpp"

namespace openui {

// Insertion-ordered map used wherever the spec depends on JSON key order
// (positional prop order, statement order, prompt order).
template <typename V>
class OrderedMap {
public:
  std::vector<std::pair<std::string, V>> items;
  std::map<std::string, size_t> index;

  bool has(const std::string& k) const { return index.count(k) != 0; }
  V* find(const std::string& k) {
    auto it = index.find(k);
    return it == index.end() ? nullptr : &items[it->second].second;
  }
  const V* find(const std::string& k) const {
    auto it = index.find(k);
    return it == index.end() ? nullptr : &items[it->second].second;
  }
  V& set(const std::string& k, V v) {
    auto it = index.find(k);
    if (it != index.end()) {
      items[it->second].second = std::move(v);
      return items[it->second].second;
    }
    index[k] = items.size();
    items.emplace_back(k, std::move(v));
    return items.back().second;
  }
  void erase(const std::string& k) {
    auto it = index.find(k);
    if (it == index.end()) return;
    items.erase(items.begin() + (long)it->second);
    index.clear();
    for (size_t i = 0; i < items.size(); i++) index[items[i].first] = i;
  }
  size_t size() const { return items.size(); }
  bool empty() const { return items.empty(); }
  void clear() {
    items.clear();
    index.clear();
  }
  std::vector<std::string> keys() const {
    std::vector<std::string> out;
    out.reserve(items.size());
    for (auto& kv : items) out.push_back(kv.first);
    return out;
  }
};

// One positional argument: its name, whether it is required, its schema default,
// and the JSON Schema fragment used to validate it.
struct ParamDef {
  std::string name;
  bool required = false;
  bool hasDefault = false;
  Value defaultValue;
  Value schema; // JSON Schema fragment (object), or Null
};

struct ComponentDef {
  std::vector<ParamDef> params;   // positional order = key order of `properties`
  std::set<std::string> bindable; // props whose signature prints `$binding<type>`
};

struct CallDef {
  enum class Kind { Function, Action };
  Kind kind = Kind::Function;
  std::vector<ParamDef> params;
  bool builtin = false;
  bool lazy = false; // @Each, Action, @Run, @Set, @Reset read their args unevaluated
  bool hasReturns = false;
  Value returns; // JSON Schema of the return value
};

struct ParamMap {
  OrderedMap<ComponentDef> components;
  std::map<std::string, CallDef> callDefs; // built-ins + library functions + actions
};

// Compile a `LibraryJSONSchema` document (`library.toJSONSchema()`) into positional params.
ParamMap compileSchema(const Value& schemaJson);

// The built-in call registry (BUILTIN_CALLS): functions, steps, and Action.
const std::map<std::string, CallDef>& builtinCallDefs();
bool isBuiltinName(const std::string& name);
bool isReservedCallName(const std::string& name); // Query / Mutation

// A custom function the host supplies; the LibrarySpec carries only its schema.
struct RuntimeFunction {
  Value params;  // JSON Schema object of the params
  Value returns; // JSON Schema of the return value (Null when absent)
  std::function<Value(const Value& args)> fn;
};

struct LibrarySpec {
  std::string id;
  std::string version;
  std::string root; // root component name ("" when absent)
  Value schema;     // the raw JSON Schema document
  // components[name] = { signature, description }; same for functions/actions.
  OrderedMap<std::pair<std::string, std::string>> components;
  OrderedMap<std::pair<std::string, std::string>> functions;
  OrderedMap<std::pair<std::string, std::string>> actions;
  // componentGroups: (name, component names, notes)
  std::vector<std::tuple<std::string, std::vector<std::string>, std::vector<std::string>>>
      componentGroups;

  // Loads library.json, or the standard-library form
  // ({root, components: {Name: {props: [...], bindable: [...]}}}), which is normalized
  // into a JSON Schema document so everything downstream is uniform.
  static LibrarySpec load(const std::string& jsonText);
  static LibrarySpec loadFile(const std::string& path);

  ParamMap compile() const; // schema -> ParamMap with positional params + call registry
  const std::set<std::string>& bindableOf(const std::string& component) const;
  bool hasComponent(const std::string& name) const { return components.has(name); }

  // library.extend({ components, functions, actions }): a new spec; the base is unchanged.
  struct ComponentAddition {
    std::string name;
    std::string signature;
    std::string description;
    std::vector<std::string> slots; // "Parent.prop", or "Parent" for its one content slot
    Value def;                      // JSON Schema object stored at $defs[name] (may be Null)
  };

  struct CallAddition {
    std::string name;
    std::string signature;
    std::string description;
    Value params;  // JSON Schema object of the params (may be Null)
    Value returns; // JSON Schema of the return value (may be Null)
  };

  struct Extension {
    std::vector<ComponentAddition> addComponents;
    std::vector<ComponentAddition> overrideComponents;
    std::vector<std::string> removeComponents;
    std::vector<CallAddition> addFunctions;
    std::vector<CallAddition> addActions;
  };
  // Throws std::runtime_error when a library rule is broken (prompt.md §2.8).
  LibrarySpec extend(const Extension& ext) const;

private:
  // Bindable props declared by the standard-library form, or derived from signatures.
  std::map<std::string, std::set<std::string>> declaredBindable_;
  mutable std::map<std::string, std::set<std::string>> bindableCache_;
};

// Options for generateSystemPrompt (prompt.md §4.2).
struct PromptOptions {
  bool toolCalls = false;        // default true when tools are given
  bool bindings = false;         // default true when toolCalls is on
  bool builtinFunctions = false;
  bool editMode = false;
  bool inlineMode = false;
  bool hasTools = false;
  std::vector<std::string> tools; // tool names, or JSON tool descriptors
  std::string preamble, examples, toolExamples;
  std::vector<std::string> additionalRules;
};

std::string generateSystemPrompt(const LibrarySpec& spec, const PromptOptions& opts = {});

} // namespace openui
