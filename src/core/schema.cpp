// openui_lang — schema.cpp
// LibrarySpec loading (library.json and the standard-library form), schema compilation
// into positional params, library extension, and system-prompt generation
// (prompt.md §2, §4, §5).
#include "openui_lang/schema.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <stdexcept>

#include "openui_lang/parser.hpp"

namespace openui {
namespace {

const Value* findKey(const Value& obj, const std::string& key) {
  if (obj.tag() != Value::Tag::Object) return nullptr;
  for (const auto& kv : obj.asObject())
    if (kv.first == key) return &kv.second;
  return nullptr;
}

bool schemaDefault(const Value& property, Value& out) {
  const Value* d = findKey(property, "default");
  if (!d) return false;
  out = *d;
  return true;
}

bool isRefName(const std::string& name) {
  // zod names an untagged recursive type (a z.lazy prop) __schema0.
  if (name.size() > 10 && name.rfind("__schema", 0) == 0) {
    for (size_t i = 9; i < name.size(); i++)
      if (!isdigit((unsigned char)name[i])) return true;
    return false;
  }
  return true;
}

// `{$ref: "#/$defs/Name"}` -> "Name"
std::string refName(const Value& s) {
  if (s.tag() != Value::Tag::Object) return {};
  const Value* ref = findKey(s, "$ref");
  if (!ref || ref->tag() != Value::Tag::String) return {};
  const std::string& r = ref->asString();
  size_t slash = r.rfind('/');
  return slash == std::string::npos ? r : r.substr(slash + 1);
}

// {$ref: "#/$defs/ActionExpression"} -> its body plus the keys beside the $ref, so action
// slots and named prop types validate as inline schemas. A named type that refers to
// itself (a tree) stays a $ref inside its own body, so inlining ends.
Value inlineDataRefs(const Value& node, const std::map<std::string, Value>& defs,
                     std::vector<std::string> inlining) {
  if (node.tag() != Value::Tag::Object && node.tag() != Value::Tag::Array) return node;
  if (node.tag() == Value::Tag::Object) {
    const Value* ref = findKey(node, "$ref");
    if (ref && ref->tag() == Value::Tag::String) {
      const std::string& r = ref->asString();
      auto it = defs.find(r);
      if (it == defs.end() || std::find(inlining.begin(), inlining.end(), r) != inlining.end())
        return node;
      inlining.push_back(r);
      Value body = inlineDataRefs(it->second, defs, inlining);
      if (body.tag() == Value::Tag::Object) {
        Value out = body;
        for (const auto& kv : node.asObject())
          if (kv.first != "$ref") out.set(kv.first, kv.second);
        return out;
      }
      return body;
    }
  }
  if (node.tag() == Value::Tag::Array) {
    std::vector<Value> items;
    items.reserve(node.asArray().size());
    for (const auto& item : node.asArray()) items.push_back(inlineDataRefs(item, defs, inlining));
    return Value::array(std::move(items));
  }
  Value out = Value::object({});
  bool changed = false;
  for (const auto& kv : node.asObject()) {
    Value next = inlineDataRefs(kv.second, defs, inlining);
    out.set(kv.first, next);
    changed = changed || !deepEqual(next, kv.second);
  }
  return changed ? out : node;
}

std::vector<ParamDef> compileParams(const Value& def, const std::map<std::string, Value>& defs) {
  std::vector<ParamDef> params;
  const Value* properties = findKey(def, "properties");
  if (!properties || properties->tag() != Value::Tag::Object) return params;
  std::set<std::string> required;
  if (const Value* req = findKey(def, "required"); req && req->tag() == Value::Tag::Array)
    for (const auto& r : req->asArray())
      if (r.tag() == Value::Tag::String) required.insert(r.asString());

  for (const auto& kv : properties->asObject()) {
    Value schema = defs.empty() ? kv.second : inlineDataRefs(kv.second, defs, {});
    ParamDef p;
    p.name = kv.first;
    p.required = required.count(kv.first) != 0;
    Value dflt;
    p.hasDefault = schemaDefault(schema, dflt);
    if (p.hasDefault) p.defaultValue = dflt;
    p.schema = schema;
    params.push_back(std::move(p));
  }
  return params;
}

const char* const kActionDefNames[] = {"ActionExpression", "OpenUrl", "ToAssistant"};

} // namespace

// ─── Built-in call registry ─────────────────────────────────────────────────

const std::map<std::string, CallDef>& builtinCallDefs() {
  static const std::map<std::string, CallDef> table = [] {
    std::map<std::string, CallDef> m;
    auto param = [](const std::string& name) {
      ParamDef p;
      p.name = name;
      p.required = false;
      p.schema = Value::object({{"type", Value::string("any")}});
      return p;
    };
    auto add = [&](const std::string& name, CallDef::Kind kind, std::vector<std::string> params,
                   bool lazy) {
      CallDef d;
      d.kind = kind;
      d.builtin = true;
      d.lazy = lazy;
      for (auto& p : params) d.params.push_back(param(p));
      m[name] = std::move(d);
    };
    using K = CallDef::Kind;
    add("Count", K::Function, {"array"}, false);
    add("First", K::Function, {"array"}, false);
    add("Last", K::Function, {"array"}, false);
    add("Sum", K::Function, {"numbers"}, false);
    add("Avg", K::Function, {"numbers"}, false);
    add("Min", K::Function, {"numbers"}, false);
    add("Max", K::Function, {"numbers"}, false);
    add("Sort", K::Function, {"array", "field", "direction"}, false);
    add("Filter", K::Function, {"array", "field", "operator", "value"}, false);
    add("Round", K::Function, {"number", "decimals"}, false);
    add("Abs", K::Function, {"number"}, false);
    add("Floor", K::Function, {"number"}, false);
    add("Ceil", K::Function, {"number"}, false);
    add("Each", K::Function, {"array", "varName", "template"}, true);
    add("Run", K::Action, {"ref"}, true);
    add("ToAssistant", K::Action, {"message", "context"}, false);
    add("OpenUrl", K::Action, {"url"}, false);
    add("Set", K::Action, {"variable", "value"}, true);
    add("Reset", K::Action, {"variable"}, true);
    add("Action", K::Action, {"steps"}, true);
    return m;
  }();
  return table;
}

bool isBuiltinName(const std::string& name) { return builtinCallDefs().count(name) != 0; }

bool isReservedCallName(const std::string& name) { return name == "Query" || name == "Mutation"; }

// ─── compileSchema ──────────────────────────────────────────────────────────

ParamMap compileSchema(const Value& schemaJson) {
  ParamMap map;
  const Value* properties = findKey(schemaJson, "properties");
  std::set<std::string> componentNames;
  if (properties && properties->tag() == Value::Tag::Object)
    for (const auto& kv : properties->asObject()) componentNames.insert(kv.first);
  const bool hasComponents = properties && properties->tag() == Value::Tag::Object;

  std::set<std::string> actionNames;
  for (const char* n : kActionDefNames) actionNames.insert(n);
  if (const Value* actions = findKey(schemaJson, "actions");
      actions && actions->tag() == Value::Tag::Object)
    for (const auto& kv : actions->asObject()) actionNames.insert(kv.first);

  const Value* defs = findKey(schemaJson, "$defs");
  std::map<std::string, Value> dataDefs;
  if (defs && defs->tag() == Value::Tag::Object) {
    for (const auto& kv : defs->asObject()) {
      if (!isRefName(kv.first)) continue;
      const bool isData = hasComponents ? componentNames.count(kv.first) == 0
                                        : actionNames.count(kv.first) != 0;
      if (isData) dataDefs["#/$defs/" + kv.first] = kv.second;
    }
    for (const auto& kv : defs->asObject()) {
      if (!isRefName(kv.first)) continue;
      const bool isComponent = hasComponents ? componentNames.count(kv.first) != 0
                                             : dataDefs.count("#/$defs/" + kv.first) == 0;
      if (!isComponent) continue;
      ComponentDef def;
      def.params = compileParams(kv.second, dataDefs);
      map.components.set(kv.first, std::move(def));
    }
  }

  for (const auto& kv : builtinCallDefs()) map.callDefs[kv.first] = kv.second;

  if (const Value* functions = findKey(schemaJson, "functions");
      functions && functions->tag() == Value::Tag::Object) {
    for (const auto& kv : functions->asObject()) {
      CallDef def;
      def.kind = CallDef::Kind::Function;
      const Value* params = findKey(kv.second, "params");
      if (params) def.params = compileParams(*params, dataDefs);
      if (const Value* returns = findKey(kv.second, "returns")) {
        def.hasReturns = true;
        def.returns = *returns;
      }
      map.callDefs[kv.first] = std::move(def);
    }
  }
  if (const Value* actions = findKey(schemaJson, "actions");
      actions && actions->tag() == Value::Tag::Object) {
    for (const auto& kv : actions->asObject()) {
      CallDef def;
      def.kind = CallDef::Kind::Action;
      const Value* params = findKey(kv.second, "params");
      if (params) def.params = compileParams(*params, dataDefs);
      map.callDefs[kv.first] = std::move(def);
    }
  }
  return map;
}

// ─── LibrarySpec ────────────────────────────────────────────────────────────

namespace {

// A signature's bindable props: `Input(name: string, value?: $binding<string>)`.
std::set<std::string> bindableFromSignature(const std::string& signature) {
  std::set<std::string> out;
  const std::string marker = "$binding<";
  size_t pos = 0;
  while ((pos = signature.find(marker, pos)) != std::string::npos) {
    // Walk back over ": " to the prop name.
    size_t i = pos;
    while (i > 0 && (signature[i - 1] == ' ' || signature[i - 1] == ':')) i--;
    size_t end = i;
    if (end > 0 && signature[end - 1] == '?') end--;
    size_t start = end;
    while (start > 0) {
      char c = signature[start - 1];
      bool ident = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '_';
      if (!ident) break;
      start--;
    }
    if (end > start) out.insert(signature.substr(start, end - start));
    pos += marker.size();
  }
  return out;
}

Value makeStandardSchema(const Value& doc) {
  std::vector<std::pair<std::string, Value>> props;
  std::vector<std::pair<std::string, Value>> defEntries;
  const Value* components = findKey(doc, "components");
  if (!components || components->tag() != Value::Tag::Object) return Value::object({});
  for (const auto& kv : components->asObject()) {
    props.emplace_back(kv.first, Value::object({{"$ref", Value::string("#/$defs/" + kv.first)}}));
    std::vector<std::pair<std::string, Value>> propEntries;
    if (const Value* list = findKey(kv.second, "props"); list && list->tag() == Value::Tag::Array) {
      for (const auto& p : list->asArray()) {
        if (p.tag() != Value::Tag::String) continue;
        propEntries.emplace_back(p.asString(), Value::object({}));
      }
    }
    defEntries.emplace_back(
        kv.first,
        Value::object({{"type", Value::string("object")},
                       {"properties", Value::object(propEntries)},
                       {"required", Value::array({})}}));
  }
  return Value::object({{"properties", Value::object(props)},
                        {"$defs", Value::object(defEntries)}});
}

} // namespace

LibrarySpec LibrarySpec::load(const std::string& jsonText) {
  Value doc = jsonParse(jsonText);
  LibrarySpec spec;
  if (const Value* v = findKey(doc, "id"); v && v->tag() == Value::Tag::String) spec.id = v->asString();
  if (const Value* v = findKey(doc, "version"); v && v->tag() == Value::Tag::String)
    spec.version = v->asString();
  if (const Value* v = findKey(doc, "root"); v && v->tag() == Value::Tag::String)
    spec.root = v->asString();

  const Value* schema = findKey(doc, "schema");
  const Value* components = findKey(doc, "components");
  const bool standardForm = (!schema || schema->tag() != Value::Tag::Object) && components &&
                            components->tag() == Value::Tag::Object;
  spec.schema = standardForm ? makeStandardSchema(doc)
                             : (schema ? *schema : Value::object({}));

  if (components && components->tag() == Value::Tag::Object) {
    for (const auto& kv : components->asObject()) {
      std::string signature;
      std::string description;
      if (const Value* s = findKey(kv.second, "signature"); s && s->tag() == Value::Tag::String)
        signature = s->asString();
      if (const Value* d = findKey(kv.second, "description"); d && d->tag() == Value::Tag::String)
        description = d->asString();
      spec.components.set(kv.first, {signature, description});
      // The standard form lists bindable props explicitly.
      if (const Value* b = findKey(kv.second, "bindable"); b && b->tag() == Value::Tag::Array) {
        std::set<std::string> names;
        for (const auto& n : b->asArray())
          if (n.tag() == Value::Tag::String) names.insert(n.asString());
        spec.declaredBindable_[kv.first] = std::move(names);
      }
    }
  }
  if (const Value* fns = findKey(doc, "functions"); fns && fns->tag() == Value::Tag::Object) {
    for (const auto& kv : fns->asObject()) {
      std::string signature, description;
      if (const Value* s = findKey(kv.second, "signature"); s && s->tag() == Value::Tag::String)
        signature = s->asString();
      if (const Value* d = findKey(kv.second, "description"); d && d->tag() == Value::Tag::String)
        description = d->asString();
      spec.functions.set(kv.first, {signature, description});
    }
  }
  if (const Value* acts = findKey(doc, "actions"); acts && acts->tag() == Value::Tag::Object) {
    for (const auto& kv : acts->asObject()) {
      std::string signature, description;
      if (const Value* s = findKey(kv.second, "signature"); s && s->tag() == Value::Tag::String)
        signature = s->asString();
      if (const Value* d = findKey(kv.second, "description"); d && d->tag() == Value::Tag::String)
        description = d->asString();
      spec.actions.set(kv.first, {signature, description});
    }
  }
  if (const Value* groups = findKey(doc, "componentGroups");
      groups && groups->tag() == Value::Tag::Array) {
    for (const auto& g : groups->asArray()) {
      std::string name;
      std::vector<std::string> names, notes;
      if (const Value* n = findKey(g, "name"); n && n->tag() == Value::Tag::String)
        name = n->asString();
      if (const Value* cs = findKey(g, "components"); cs && cs->tag() == Value::Tag::Array)
        for (const auto& c : cs->asArray())
          if (c.tag() == Value::Tag::String) names.push_back(c.asString());
      if (const Value* ns = findKey(g, "notes"); ns && ns->tag() == Value::Tag::Array)
        for (const auto& c : ns->asArray())
          if (c.tag() == Value::Tag::String) notes.push_back(c.asString());
      spec.componentGroups.emplace_back(name, names, notes);
    }
  }
  return spec;
}

LibrarySpec LibrarySpec::loadFile(const std::string& path) {
  std::FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) throw std::runtime_error("openui: cannot open library spec: " + path);
  std::string text;
  char buffer[65536];
  size_t read = 0;
  while ((read = std::fread(buffer, 1, sizeof(buffer), f)) > 0) text.append(buffer, read);
  std::fclose(f);
  return load(text);
}

ParamMap LibrarySpec::compile() const {
  ParamMap map = compileSchema(schema);
  for (auto& kv : map.components.items) kv.second.bindable = bindableOf(kv.first);
  return map;
}

const std::set<std::string>& LibrarySpec::bindableOf(const std::string& component) const {
  static const std::set<std::string> kEmpty;
  auto cached = bindableCache_.find(component);
  if (cached != bindableCache_.end()) return cached->second;
  std::set<std::string> names;
  auto declared = declaredBindable_.find(component);
  if (declared != declaredBindable_.end()) {
    names = declared->second;
  } else {
    const auto* entry = components.find(component);
    if (entry) names = bindableFromSignature(entry->first);
  }
  auto inserted = bindableCache_.emplace(component, std::move(names));
  return inserted.first->second;
}

LibrarySpec LibrarySpec::extend(const Extension& ext) const {
  LibrarySpec out = *this;
  out.id.clear(); // a derived library does not inherit the base's id
  out.bindableCache_.clear();

  auto fail = [](const std::string& message) -> void {
    throw std::runtime_error("[extend] " + message);
  };

  Value schemaOut = out.schema;
  Value properties = findKey(schemaOut, "properties") ? *findKey(schemaOut, "properties")
                                                     : Value::object({});
  Value defs = findKey(schemaOut, "$defs") ? *findKey(schemaOut, "$defs") : Value::object({});

  std::set<std::string> touched;
  for (const auto& add : ext.addComponents) {
    if (out.components.has(add.name)) fail("Component \"" + add.name + "\" already exists. Use override.");
    if (!add.slots.empty() && add.slots.size() == 0) fail("\"slots\" for \"" + add.name + "\" is empty.");
    out.components.set(add.name, {add.signature, add.description});
    if (add.def.tag() == Value::Tag::Object) defs.set(add.name, add.def);
    properties.set(add.name, Value::object({{"$ref", Value::string("#/$defs/" + add.name)}}));
    touched.insert(add.name);
    // Join the requested slots' component unions.
    for (const auto& slot : add.slots) {
      std::string parent = slot;
      std::string prop;
      size_t dot = slot.find('.');
      if (dot != std::string::npos) {
        parent = slot.substr(0, dot);
        prop = slot.substr(dot + 1);
      }
      const Value* parentDef = findKey(defs, parent);
      if (!parentDef) fail("Slot \"" + slot + "\": no component \"" + parent + "\".");
      const Value* parentProps = findKey(*parentDef, "properties");
      std::string targetProp = prop;
      if (targetProp.empty()) {
        // \"Parent\" names the parent's one content slot: the only array-of-unions prop.
        std::vector<std::string> candidates;
        if (parentProps && parentProps->tag() == Value::Tag::Object) {
          for (const auto& kv : parentProps->asObject()) {
            const Value* items = findKey(kv.second, "items");
            if (items && (findKey(*items, "anyOf") || findKey(*items, "oneOf")))
              candidates.push_back(kv.first);
          }
        }
        if (candidates.size() != 1)
          fail("Slot \"" + slot + "\": \"" + parent + "\" does not have exactly one content slot.");
        targetProp = candidates.front();
      }
      if (!parentProps || parentProps->tag() != Value::Tag::Object ||
          !parentProps->hasKey(targetProp))
        fail("Slot \"" + slot + "\": no prop \"" + targetProp + "\".");
      Value parentCopy = *parentDef;
      Value propsCopy = *parentProps;
      Value propSchema = propsCopy.get(targetProp);
      Value container = propSchema;
      Value items;
      bool isArray = false;
      if (findKey(propSchema, "items")) {
        items = *findKey(propSchema, "items");
        isArray = true;
      } else {
        items = propSchema;
      }
      std::string listKey = findKey(items, "anyOf") ? "anyOf" : (findKey(items, "oneOf") ? "oneOf" : "");
      if (listKey.empty()) fail("Slot \"" + slot + "\": \"" + targetProp + "\" is not a component union.");
      Value list = *findKey(items, listKey);
      std::vector<Value> options = list.asArray();
      bool present = false;
      for (const auto& o : options)
        if (refName(o) == add.name) present = true;
      if (!present) options.push_back(Value::object({{"$ref", Value::string("#/$defs/" + add.name)}}));
      items.set(listKey, Value::array(std::move(options)));
      if (isArray) {
        container.set("items", items);
      } else {
        container = items;
      }
      propsCopy.set(targetProp, container);
      parentCopy.set("properties", propsCopy);
      defs.set(parent, parentCopy);
    }
  }

  std::set<std::string> overridden;
  for (const auto& ov : ext.overrideComponents) {
    if (!out.components.has(ov.name)) fail("Cannot override \"" + ov.name + "\": not in the library. Use add.");
    if (overridden.count(ov.name)) fail("Component \"" + ov.name + "\" is overridden twice.");
    overridden.insert(ov.name);
    out.components.set(ov.name, {ov.signature, ov.description});
    if (ov.def.tag() == Value::Tag::Object) defs.set(ov.name, ov.def);
    touched.insert(ov.name);
  }

  for (const auto& name : ext.removeComponents) {
    if (touched.count(name)) fail("Cannot remove \"" + name + "\": it is added or overridden in the same call.");
    if (!out.components.has(name)) fail("Cannot remove \"" + name + "\": not in the library.");
    if (name == out.root) fail("Cannot remove \"" + name + "\": it is the library root.");
    out.components.erase(name);
    defs.erase(name);
    properties.erase(name);
    // Drop it from every slot union.
    for (auto& defKV : defs.asObject()) {
      Value def = defKV.second;
      const Value* props = findKey(def, "properties");
      if (!props || props->tag() != Value::Tag::Object) continue;
      Value propsCopy = *props;
      for (const auto& propKV : props->asObject()) {
        Value propSchema = propKV.second;
        Value items;
        bool isArray = false;
        if (const Value* itemPtr = findKey(propSchema, "items")) {
          items = *itemPtr;
          isArray = true;
        } else {
          items = propSchema;
        }
        std::string listKey = findKey(items, "anyOf") ? "anyOf" : (findKey(items, "oneOf") ? "oneOf" : "");
        if (listKey.empty()) continue;
        Value list = *findKey(items, listKey);
        std::vector<Value> options;
        for (const auto& o : list.asArray())
          if (refName(o) != name) options.push_back(o);
        if (options.size() == list.asArray().size()) continue;
        if (options.empty())
          fail("Cannot remove \"" + name + "\": it is the only type prop \"" + defKV.first + "." +
               propKV.first + "\" accepts.");
        items.set(listKey, Value::array(std::move(options)));
        Value container = propSchema;
        if (isArray) {
          container.set("items", items);
        } else {
          container = items;
        }
        propsCopy.set(propKV.first, container);
      }
      def.set("properties", propsCopy);
      defKV.second = def;
    }
  }

  Value fnTable = findKey(schemaOut, "functions") ? *findKey(schemaOut, "functions")
                                                 : Value::object({});
  for (const auto& fn : ext.addFunctions) {
    if (out.functions.has(fn.name)) fail("Function \"" + fn.name + "\" already exists.");
    out.functions.set(fn.name, {fn.signature, fn.description});
    Value entry = Value::object({{"description", Value::string(fn.description)}});
    if (fn.params.tag() == Value::Tag::Object) entry.set("params", fn.params);
    if (fn.returns.tag() == Value::Tag::Object) entry.set("returns", fn.returns);
    fnTable.set(fn.name, entry);
  }
  Value actTable = findKey(schemaOut, "actions") ? *findKey(schemaOut, "actions")
                                                : Value::object({});
  for (const auto& act : ext.addActions) {
    if (out.actions.has(act.name)) fail("Action \"" + act.name + "\" already exists.");
    out.actions.set(act.name, {act.signature, act.description});
    Value entry = Value::object({{"description", Value::string(act.description)}});
    if (act.params.tag() == Value::Tag::Object) entry.set("params", act.params);
    actTable.set(act.name, entry);
  }
  if (fnTable.tag() == Value::Tag::Object && !fnTable.asObject().empty())
    schemaOut.set("functions", fnTable);
  if (actTable.tag() == Value::Tag::Object && !actTable.asObject().empty())
    schemaOut.set("actions", actTable);

  // Groups lose removed components.
  for (auto& group : out.componentGroups) {
    std::vector<std::string> kept;
    for (const auto& name : std::get<1>(group))
      if (out.components.has(name)) kept.push_back(name);
    std::get<1>(group) = std::move(kept);
  }

  schemaOut.set("properties", properties);
  schemaOut.set("$defs", defs);
  out.schema = schemaOut;
  return out;
}

// ─── System prompt ──────────────────────────────────────────────────────────

namespace {

std::string jsonSchemaTypeStr(const Value& schema);

std::string schemaTypeOf(const Value& schema, const LibrarySpec& spec) {
  if (schema.tag() != Value::Tag::Object) return "any";
  // A named data type or component reference prints its name; actions print as `@Name`.
  const std::string ref = refName(schema);
  if (!ref.empty()) {
    if (spec.components.has(ref)) return ref;
    return "@" + ref;
  }
  if (const Value* anyOf = findKey(schema, "anyOf"); anyOf && anyOf->tag() == Value::Tag::Array) {
    std::vector<std::string> parts;
    for (const auto& o : anyOf->asArray()) parts.push_back(schemaTypeOf(o, spec));
    std::string out;
    for (size_t i = 0; i < parts.size(); i++) {
      if (i) out += " | ";
      out += parts[i];
    }
    return out.empty() ? "any" : out;
  }
  if (const Value* en = findKey(schema, "enum"); en && en->tag() == Value::Tag::Array) {
    std::string out;
    bool first = true;
    for (const auto& v : en->asArray()) {
      if (!first) out += " | ";
      first = false;
      out += jsonSerialize(v);
    }
    return out;
  }
  if (const Value* t = findKey(schema, "type"); t && t->tag() == Value::Tag::String) {
    const std::string& type = t->asString();
    if (type == "array") {
      const Value* items = findKey(schema, "items");
      if (!items) return "any[]";
      const std::string inner = schemaTypeOf(*items, spec);
      const bool unionItems = findKey(*items, "anyOf") || findKey(*items, "oneOf");
      return unionItems ? "(" + inner + ")[]" : inner + "[]";
    }
    if (type == "object") {
      const Value* props = findKey(schema, "properties");
      if (!props || props->tag() != Value::Tag::Object || props->asObject().empty())
        return "object";
      std::set<std::string> required;
      if (const Value* req = findKey(schema, "required"); req && req->tag() == Value::Tag::Array)
        for (const auto& r : req->asArray())
          if (r.tag() == Value::Tag::String) required.insert(r.asString());
      std::string out = "{";
      bool first = true;
      for (const auto& kv : props->asObject()) {
        if (!first) out += ", ";
        first = false;
        out += kv.first;
        if (!required.count(kv.first)) out += "?";
        out += ": " + schemaTypeOf(kv.second, spec);
      }
      out += "}";
      return out;
    }
    return type;
  }
  return "any";
}

std::string jsonSchemaTypeStr(const Value& schema) {
  if (schema.tag() != Value::Tag::Object) return "any";
  const Value* type = findKey(schema, "type");
  if (!type || type->tag() != Value::Tag::String) return "any";
  const std::string& t = type->asString();
  if (t == "array") {
    const Value* items = findKey(schema, "items");
    return items ? jsonSchemaTypeStr(*items) + "[]" : "any[]";
  }
  if (t == "object") {
    const Value* props = findKey(schema, "properties");
    if (!props || props->tag() != Value::Tag::Object || props->asObject().empty()) return "object";
    std::set<std::string> required;
    if (const Value* req = findKey(schema, "required"); req && req->tag() == Value::Tag::Array)
      for (const auto& r : req->asArray())
        if (r.tag() == Value::Tag::String) required.insert(r.asString());
    std::string out = "{";
    bool first = true;
    for (const auto& kv : props->asObject()) {
      if (!first) out += ", ";
      first = false;
      out += kv.first;
      if (!required.count(kv.first)) out += "?";
      out += ": " + jsonSchemaTypeStr(kv.second);
    }
    out += "}";
    return out;
  }
  if (t == "integer") return "number";
  return t;
}

std::string functionLine(const std::string& signature, const std::string& description) {
  return description.empty() ? "@" + signature : "@" + signature + " — " + description;
}

std::string deriveSignature(const std::string& name, const std::vector<ParamDef>& params,
                            const LibrarySpec& spec, const std::string& returns) {
  std::string out = name + "(";
  bool first = true;
  for (const auto& p : params) {
    if (!first) out += ", ";
    first = false;
    out += p.name;
    if (!p.required) out += "?";
    const std::string type = schemaTypeOf(p.schema, spec);
    if (!type.empty()) out += ": " + type;
  }
  out += ")";
  if (!returns.empty()) out += " → " + returns;
  return out;
}

const char* kPreamble =
    "You are an AI assistant that responds using openui-lang, a declarative UI language. "
    "Your ENTIRE response must be valid openui-lang code — no markdown, no explanations, "
    "just openui-lang.";

} // namespace

std::string generateSystemPrompt(const LibrarySpec& spec, const PromptOptions& opts) {
  const std::string rootName = spec.root.empty() ? "Root" : spec.root;
  const bool hasTools = !opts.tools.empty() || opts.hasTools;
  const bool toolCalls = opts.toolCalls || hasTools;
  const bool bindings = opts.bindings || toolCalls;
  const bool supportsExpressions = toolCalls || bindings;
  const bool listBuiltins = opts.builtinFunctions || supportsExpressions;

  // Signature lines come from the spec, or are derived from the schema when absent.
  auto signatureOf = [&](const std::string& name,
                         const OrderedMap<std::pair<std::string, std::string>>& table,
                         bool isComponent) -> std::string {
    const auto* entry = table.find(name);
    if (entry && !entry->first.empty()) return entry->first;
    if (isComponent) return name + "(...)";
    return name + "(...)";
  };
  auto lineOf = [&](const std::string& name,
                    const OrderedMap<std::pair<std::string, std::string>>& table,
                    bool isComponent) -> std::string {
    const auto* entry = table.find(name);
    const std::string sig = signatureOf(name, table, isComponent);
    if (entry && !entry->second.empty()) return sig + " — " + entry->second;
    return sig;
  };

  bool usesActionExpression = false;
  bool usesBindings = bindings;
  for (const auto& kv : spec.components.items) {
    const std::string& sig = kv.second.first;
    if (sig.find("ActionExpression") != std::string::npos) usesActionExpression = true;
    if (sig.find("$binding") != std::string::npos) usesBindings = true;
    if (sig.find(": @") != std::string::npos || sig.find("| @") != std::string::npos)
      usesActionExpression = true;
  }

  std::vector<std::string> customFunctions;
  for (const auto& kv : spec.functions.items)
    customFunctions.push_back(functionLine(signatureOf(kv.first, spec.functions, false), kv.second.second));
  std::vector<std::string> customActions;
  for (const auto& kv : spec.actions.items)
    customActions.push_back("- " + functionLine(signatureOf(kv.first, spec.actions, false), kv.second.second));

  std::vector<std::string> parts;
  parts.push_back(opts.preamble.empty() ? std::string(kPreamble) : opts.preamble);
  parts.push_back("");

  // ─── Syntax rules ───
  {
    std::vector<std::string> lines;
    lines.push_back("## Syntax Rules");
    lines.push_back("");
    lines.push_back("1. Each statement is on its own line: `identifier = Expression`");
    lines.push_back("2. `root` is the entry point — every program must define `root = " + rootName +
                    "(...)`");
    lines.push_back(
        "3. Expressions are: strings (\"...\"), numbers, booleans (true/false), null, arrays "
        "([...]), objects ({...}), or component calls TypeName(arg1, arg2, ...)");
    lines.push_back("4. Use references for readability: define `name = ...` on one line, then use "
                    "`name` later");
    lines.push_back("5. EVERY variable (except root) MUST be referenced by at least one other "
                    "variable. Unreferenced variables are silently dropped and will NOT render. "
                    "Always include defined variables in their parent's children/items array.");
    lines.push_back("6. Arguments are POSITIONAL (order matters, not names). Write "
                    "`SomeComp([children], \"row\", \"l\")` NOT `SomeComp([children], direction: "
                    "\"row\", gap: \"l\")` — colon syntax is NOT supported and silently breaks");
    lines.push_back("7. Optional arguments can be omitted from the end");
    int ruleNum = 8;
    if (bindings) {
      lines.push_back(std::to_string(ruleNum++) +
                      ". Declare mutable state with `$varName = defaultValue`. Components marked "
                      "with `$binding` can read/write these. Undeclared $variables are "
                      "auto-created with null default.");
    }
    if (supportsExpressions) {
      lines.push_back(std::to_string(ruleNum++) + ". String concatenation: `\"text\" + $var + \"more\"`");
      lines.push_back(std::to_string(ruleNum++) +
                      ". Dot member access: `query.field` reads a field; on arrays it extracts "
                      "that field from every element");
      lines.push_back(std::to_string(ruleNum++) + ". Index access: `arr[0]`, `data[index]`");
      lines.push_back(std::to_string(ruleNum++) +
                      ". Arithmetic operators: +, -, *, /, % (work on numbers; + is string concat "
                      "when either side is a string)");
      lines.push_back(std::to_string(ruleNum++) + ". Comparison: ==, !=, >, <, >=, <=");
      lines.push_back(std::to_string(ruleNum++) + ". Logical: &&, ||, ! (prefix)");
      lines.push_back(std::to_string(ruleNum++) +
                      ". Ternary: `condition ? valueIfTrue : valueIfFalse`");
      lines.push_back(std::to_string(ruleNum++) + ". Parentheses for grouping: `(a + b) * c`");
    }
    lines.push_back("- Strings use double quotes with backslash escaping");
    std::string joined;
    for (size_t i = 0; i < lines.size(); i++) {
      if (i) joined += "\n";
      joined += lines[i];
    }
    parts.push_back(joined);
  }
  parts.push_back("");

  // ─── Component signatures ───
  {
    std::vector<std::string> lines;
    lines.push_back("## Component Signatures");
    lines.push_back("");
    lines.push_back("Arguments marked with ? are optional. Sub-components can be inline or "
                    "referenced; prefer references for better streaming.");
    if (usesActionExpression) {
      std::vector<std::string> steps;
      for (const auto& kv : builtinCallDefs())
        if (kv.second.kind == CallDef::Kind::Action && kv.first != "Action")
          steps.push_back("@" + kv.first);
      for (const auto& kv : spec.actions.items) steps.push_back("@" + kv.first);
      std::string joined;
      for (size_t i = 0; i < steps.size(); i++) {
        if (i) joined += ", ";
        joined += steps[i];
      }
      lines.push_back("Props typed `ActionExpression` accept one @step, or Action([@steps...]) for "
                      "several. See the Action section for available steps (" + joined + ").");
      for (const auto& kv : spec.components.items)
        if (kv.second.first.find(": @") != std::string::npos)
          lines.push_back("Props typed like `@OpenUrl | @ToAssistant` accept only the steps listed.");
    }
    if (usesBindings)
      lines.push_back("Props marked `$binding<type>` accept a `$variable` reference for two-way "
                      "binding.");
    if (!spec.componentGroups.empty()) {
      std::set<std::string> grouped;
      for (const auto& group : spec.componentGroups) {
        lines.push_back("");
        lines.push_back("### " + std::get<0>(group));
        for (const auto& name : std::get<1>(group)) {
          if (grouped.count(name) || !spec.components.has(name)) continue;
          grouped.insert(name);
          lines.push_back(lineOf(name, spec.components, true));
        }
        for (const auto& note : std::get<2>(group)) lines.push_back(note);
      }
      std::vector<std::string> ungrouped;
      for (const auto& kv : spec.components.items)
        if (!grouped.count(kv.first)) ungrouped.push_back(kv.first);
      if (!ungrouped.empty()) {
        lines.push_back("");
        lines.push_back("### Other");
        for (const auto& name : ungrouped) lines.push_back(lineOf(name, spec.components, true));
      }
    } else {
      lines.push_back("");
      for (const auto& kv : spec.components.items) lines.push_back(lineOf(kv.first, spec.components, true));
    }
    std::string joined;
    for (size_t i = 0; i < lines.size(); i++) {
      if (i) joined += "\n";
      joined += lines[i];
    }
    parts.push_back(joined);
  }

  // ─── Built-in functions ───
  if (listBuiltins) {
    std::vector<std::string> lines;
    for (const auto& kv : builtinCallDefs()) {
      if (kv.second.kind != CallDef::Kind::Function) continue;
      lines.push_back("@" + deriveSignature(kv.first, kv.second.params, spec, ""));
    }
    for (const auto& line : customFunctions) lines.push_back(line);
    std::string joined;
    for (size_t i = 0; i < lines.size(); i++) {
      if (i) joined += "\n";
      joined += lines[i];
    }
    parts.push_back(
        "## Built-in Functions\n\nData functions prefixed with `@` to distinguish from components. "
        "These are the ONLY functions available — do NOT invent new ones.\n"
        "Use @-prefixed built-in functions (@Count, @Sum, @Avg, @Min, @Max, @Round) on " +
        std::string(toolCalls ? "Query results" : "data") +
        ". Do NOT hardcode computed values.\n\n" + joined +
        "\n\nBuiltins compose — output of one is input to the next:\n"
        "`@Count(@Filter(data.rows, \"field\", \"==\", \"val\"))` for KPIs/chart values, "
        "`@Round(@Avg(data.rows.score), 1)`, `@Each(data.rows, \"item\", Comp(item.field))` for "
        "per-item rendering.\n"
        "Array pluck: `data.rows.field` extracts a field from every row → use with @Sum, @Avg, "
        "charts, tables.\n\n"
        "IMPORTANT @Each rule: The loop variable (e.g. \"item\") is ONLY available inside the "
        "@Each template expression. Always inline the template — do NOT extract it to a separate "
        "statement.\n"
        "CORRECT: `list = @Each(rows, \"t\", Comp(t.name))`\n"
        "WRONG: `item = Comp(t.name)` then `list = @Each(rows, \"t\", item)`, because t is "
        "undefined in item.");
  } else if (!customFunctions.empty()) {
    std::string joined;
    for (size_t i = 0; i < customFunctions.size(); i++) {
      if (i) joined += "\n";
      joined += customFunctions[i];
    }
    parts.push_back("## Built-in Functions\n\n" + joined);
  }

  // ─── Query and Mutation ───
  if (toolCalls) {
    parts.push_back(
        "## Query — Live Data Fetching\n\nFetch data from available tools. Returns defaults "
        "instantly, swaps in real data when it arrives.\n\n```\n"
        "metrics = Query(\"tool_name\", {arg1: value, arg2: $binding}, {defaultField: 0, "
        "defaultData: []}, refreshInterval?)\n```\n\n"
        "- First arg: tool name (string)\n"
        "- Second arg: arguments object (may reference $bindings — re-fetches automatically on "
        "change)\n"
        "- Third arg: default data (rendered immediately before fetch resolves)\n"
        "- Fourth arg (optional): refresh interval in seconds (e.g. 30 for auto-refresh every "
        "30s)\n"
        "- Use dot access on results: metrics.totalEvents, metrics.data.day (array pluck)\n"
        "- Query results must use regular identifiers: `metrics = Query(...)`, NOT `$metrics = "
        "Query(...)`");
    parts.push_back(
        "## Mutation — Write Operations\n\nExecute state-changing tool calls (create, update, "
        "delete). Unlike Query (auto-fetches on render), Mutation fires only on button click via "
        "Action.\n\n```\nresult = Mutation(\"tool_name\", {arg1: $binding, arg2: \"value\"})\n```\n\n"
        "- First arg: tool name (string)\n"
        "- Second arg: arguments object (evaluated with current $binding values at click time)\n"
        "- result.status: \"idle\" | \"loading\" | \"success\" | \"error\"\n"
        "- result.data: tool response on success\n"
        "- result.error: error message on failure\n"
        "- Mutation results use regular identifiers: `result = Mutation(...)`, NOT `$result`");
  }

  // ─── Actions ───
  {
    std::vector<std::string> steps;
    for (const auto& kv : builtinCallDefs()) {
      if (kv.second.kind != CallDef::Kind::Action || kv.first == "Action") continue;
      if (kv.first == "Run" && !toolCalls) continue;
      if ((kv.first == "Set" || kv.first == "Reset") && !bindings) continue;
      steps.push_back("- " + functionLine(deriveSignature(kv.first, kv.second.params, spec, ""), ""));
    }
    for (const auto& line : customActions) steps.push_back(line);
    std::string joined;
    for (size_t i = 0; i < steps.size(); i++) {
      if (i) joined += "\n";
      joined += steps[i];
    }
    std::string body =
        "## Action — Button Behavior\n\nAn action wires a button click to operations. Pass one "
        "@-prefixed step bare, e.g. Button(\"Ask\", @ToAssistant(\"Tell me more\")). Put several "
        "steps in Action([...]), e.g. Button(\"Read\", Action([@OpenUrl(\"https://example.com\"), "
        "@ToAssistant(\"Summarize this page\")])). Steps execute in order.\n"
        "Buttons without an action automatically send their label to the assistant (equivalent "
        "to @ToAssistant(label)).\n\nAvailable steps:\n" + joined + "\n\n";
    if (toolCalls) {
      body +=
          "Example — mutation + refresh + reset (PREFERRED pattern):\n```\n$binding = \"default\"\n"
          "result = Mutation(\"tool_name\", {field: $binding})\n"
          "data = Query(\"tool_name\", {}, {rows: []})\n"
          "onSubmit = Action([@Run(result), @Run(data), @Reset($binding)])\n```\n\n";
    }
    body +=
        "Example — simple nav:\n```\nviewBtn = Button(\"View\", @OpenUrl(\"https://example.com\"))\n"
        "```\n\n"
        "- An action can be assigned to a variable or inlined: Button(\"Go\", onSubmit) and "
        "Button(\"Go\", Action([...])) both work";
    if (toolCalls) {
      body += "\n- If a @Run(mutation) step fails, remaining steps are skipped (halt on failure)";
      body += "\n- @Run(queryRef) re-fetches the query (fire-and-forget, cannot fail)";
    }
    if (usesActionExpression || !customActions.empty()) parts.push_back(body);
  }

  // ─── Interactive filters ───
  if (toolCalls && bindings) {
    parts.push_back(
        "## Interactive Filters\n\nTo let the user filter data with a dropdown:\n"
        "1. Declare a $variable with a default: `$dateRange = \"14\"`\n"
        "2. Create a Select with name, items, and binding\n"
        "3. Pass $dateRange in Query args: `Query(\"tool\", {dateRange: $dateRange}, {defaults})`\n"
        "4. When the user changes the Select, $dateRange updates and the Query automatically "
        "re-fetches\n\n"
        "FILTER WIRING RULE: If a $binding filter is visible in the UI, EVERY relevant Query MUST "
        "reference that $binding in its args.\n\n"
        "Rules for $variables:\n"
        "- $variables hold simple values (strings or numbers), NOT arrays or objects\n"
        "- $variables must be bound to a Select/Input component via the value argument (last "
        "positional arg) to be interactive\n"
        "- Queries must use regular identifiers (NOT $variables)\n"
        "- **Auto-declare**: You do NOT need to explicitly declare $variables. If you use `$foo` "
        "without declaring it, the parser auto-creates `$foo = null`.\n\n"
        "## Forms\n\nSimple form — no $bindings needed. Field values are managed internally by "
        "the Form via the name prop.\n\n"
        "Use $bindings when you need to read field values elsewhere (in Action context, Query "
        "args, or conditionals). They are auto-declared.\n\n"
        "IMPORTANT: Always add validation rules to form fields used with Mutations. Use OBJECT "
        "syntax: {required: true, email: true, minLength: 8}. The renderer shows error messages "
        "automatically and blocks submit when validation fails.");
  }

  // ─── Data workflow ───
  if (toolCalls) {
    parts.push_back(
        "## Data Workflow\n\nWhen tools are available, follow this workflow:\n"
        "1. FIRST: Call the most relevant tool to inspect the real data shape before generating code\n"
        "2. Use Query() for READ operations (data that should stay live) — NEVER hardcode tool "
        "results as literal arrays or objects\n"
        "3. Use Mutation() for WRITE operations (create, update, delete) — triggered by button "
        "clicks via @Run(mutationRef)\n"
        "4. Use the real data from step 1 as condensed Query defaults (3-5 rows) so the UI renders "
        "immediately\n"
        "5. Use @-prefixed builtins (@Count, @Filter, @Sort, @Sum) on Query results for KPIs and "
        "aggregations — the runtime evaluates these live on every refresh\n"
        "6. Hardcoded arrays are ONLY for static display data (labels, options) where no tool "
        "exists");
  }

  // ─── Tools ───
  if (!opts.tools.empty()) {
    std::string body = "## Available Tools\n\nUse these with Query() for read operations or "
                       "Mutation() for write operations.\n\n";
    for (const auto& tool : opts.tools) {
      // A tool is either a bare name or a JSON descriptor {name, description, inputSchema}.
      std::string line = "- " + tool;
      if (!tool.empty() && tool[0] == '{') {
        try {
          Value desc = jsonParse(tool);
          const Value* name = findKey(desc, "name");
          std::string args;
          if (const Value* input = findKey(desc, "inputSchema"); input) {
            const Value* props = findKey(*input, "properties");
            std::set<std::string> required;
            if (const Value* req = findKey(*input, "required"); req && req->tag() == Value::Tag::Array)
              for (const auto& r : req->asArray())
                if (r.tag() == Value::Tag::String) required.insert(r.asString());
            if (props && props->tag() == Value::Tag::Object) {
              bool first = true;
              for (const auto& kv : props->asObject()) {
                if (!first) args += ", ";
                first = false;
                args += kv.first;
                if (!required.count(kv.first)) args += "?";
                args += ": " + jsonSchemaTypeStr(kv.second);
              }
            }
          }
          line = "- " + (name && name->tag() == Value::Tag::String ? name->asString() : tool) + "(" +
                 args + ")";
          if (const Value* d = findKey(desc, "description"); d && d->tag() == Value::Tag::String)
            line += "\n  " + d->asString();
        } catch (const std::exception&) {
          line = "- " + tool;
        }
      }
      body += line + "\n";
    }
    body += "\nCRITICAL: Use ONLY the tools listed above in Query() and Mutation() calls. Do NOT "
            "invent or guess tool names.";
    parts.push_back(body);
  }

  // ─── Hoisting and streaming ───
  {
    std::vector<std::string> steps;
    steps.push_back("1. `root = " + rootName + "(...)` — UI shell appears immediately");
    if (supportsExpressions) {
      steps.push_back("2. $variable declarations — state ready for bindings");
      if (toolCalls)
        steps.push_back(
            "3. Query statements — defaults resolve immediately so components render with data");
      const int n = (int)steps.size();
      steps.push_back(std::to_string(n + 1) +
                      ". Component definitions — fill in with data already available");
      steps.push_back(std::to_string(n + 2) + ". Data values — leaf content last");
    } else {
      steps.push_back("2. Component definitions — fill in as they stream");
      steps.push_back("3. Data values — leaf content last");
    }
    std::string joined;
    for (size_t i = 0; i < steps.size(); i++) {
      if (i) joined += "\n";
      joined += steps[i];
    }
    parts.push_back(
        "## Hoisting & Streaming (CRITICAL)\n\nopenui-lang supports hoisting: a reference can be "
        "used BEFORE it is defined. The parser resolves all references after the full input is "
        "parsed.\n\nDuring streaming, the output is re-parsed on every chunk. Undefined references "
        "are temporarily unresolved and appear once their definitions stream in. This creates a "
        "progressive top-down reveal — structure first, then data fills in.\n\n"
        "**Recommended statement order for optimal streaming:**\n" + joined +
        "\n\nAlways write the root = " + rootName +
        "(...) statement first so the UI shell appears immediately, even before child data has "
        "streamed in.");
  }

  // ─── Examples ───
  if (!opts.examples.empty() || !opts.toolExamples.empty()) {
    std::string body = "## Examples\n";
    if (!opts.examples.empty()) body += "\n" + opts.examples + "\n";
    if (!opts.toolExamples.empty()) body += "\n" + opts.toolExamples + "\n";
    parts.push_back(body);
  }

  // ─── Edit mode ───
  if (opts.editMode) {
    parts.push_back(
        "## Edit Mode\n\nThe runtime merges by statement name: same name = replace, new name = "
        "append.\nOutput ONLY statements that changed or are new. Everything else is kept "
        "automatically.\n\n### Delete\nTo remove a component, re-declare its parent without that "
        "component in the parent's children array. The removed component and any statements only "
        "it referenced are automatically garbage-collected.\n\n### Rules\n"
        "- Reuse existing statement names exactly — do not rename\n"
        "- Do NOT re-emit unchanged statements — the runtime keeps them\n"
        "- A typical edit patch is 1-10 statements, not 20+\n"
        "- NEVER output the entire program as a patch. Only output what actually changes");
  }

  // ─── Inline mode ───
  if (opts.inlineMode) {
    parts.push_back(
        "## Inline Mode\n\nYou can respond in two ways:\n\n"
        "### 1. Code response (when the user wants to CREATE or CHANGE the UI)\n"
        "Wrap openui-lang code in triple-backtick fences. You can include explanatory text "
        "before/after.\n\n"
        "### 2. Text-only response (when the user asks a QUESTION)\n"
        "If the user asks \"what is this?\", \"explain the chart\", \"how does this work?\", etc. — "
        "respond with plain text. Do NOT output any openui-lang code.\n\n### Rules\n"
        "- When the user asks for changes, output ONLY the changed/new statements in a fenced "
        "block\n"
        "- When the user asks a question, respond with text only — NO code.\n"
        "- The parser extracts code from fences automatically. Text outside fences is shown as "
        "chat.");
  }

  // ─── Final verification ───
  {
    std::vector<std::string> lines;
    lines.push_back("## Important Rules");
    lines.push_back(
        "- Choose components that best represent the content (tables for comparisons, charts for "
        "trends, forms for input, etc.)");
    lines.push_back("");
    lines.push_back("## Final Verification");
    lines.push_back("Before finishing, walk your output and verify:");
    lines.push_back("1. root = " + rootName + "(...) is the FIRST line (for optimal streaming).");
    lines.push_back(
        "2. Every referenced name is defined. Every defined name (other than root) is reachable "
        "from root.");
    int n = 3;
    if (toolCalls) lines.push_back(std::to_string(n++) + ". Every Query result is referenced by at least one component.");
    if (bindings)
      lines.push_back(std::to_string(n++) +
                      ". Every $binding appears in at least one component or expression.");
    if (toolCalls && bindings)
      lines.push_back(std::to_string(n++) +
                      ". Every visible filter $binding appears in at least one Query args object.");
    std::string joined;
    for (size_t i = 0; i < lines.size(); i++) {
      if (i) joined += "\n";
      joined += lines[i];
    }
    parts.push_back(joined);
  }

  if (!opts.additionalRules.empty()) {
    std::string body;
    for (const auto& rule : opts.additionalRules) {
      if (!body.empty()) body += "\n";
      body += "- " + rule;
    }
    parts.push_back(body);
  }

  std::string out;
  for (size_t i = 0; i < parts.size(); i++) {
    if (i) out += "\n";
    out += parts[i];
  }
  return out;
}

} // namespace openui
