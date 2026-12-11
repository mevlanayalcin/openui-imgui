// openui_lang — evaluator.cpp
// AST evaluation (language.md §3): coercions, operators, member access/pluck, the
// built-in functions, @Each, actions, custom functions and actions, and component
// instances. The tree evaluator applies props with two-way binding detection.
#include "openui_lang/evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

#include "internal.hpp"

namespace openui {
namespace {

using detail::Checked;
using detail::MaterializeCtx;

// ─── Store comparison helpers ───────────────────────────────────────────────

bool sameValue(const Value& a, const Value& b) {
  if (a.tag() == Value::Tag::Number && b.tag() == Value::Tag::Number)
    return (a.asNumber() == b.asNumber());
  return deepEqual(a, b);
}

bool shallowSameObject(const Value& a, const Value& b) {
  if (a.tag() != Value::Tag::Object || b.tag() != Value::Tag::Object) return false;
  if (a.asObject().size() != b.asObject().size()) return false;
  for (const auto& kv : a.asObject()) {
    if (!b.hasKey(kv.first)) return false;
    if (!sameValue(kv.second, b.get(kv.first))) return false;
  }
  return true;
}

// ─── Built-in helpers ───────────────────────────────────────────────────────

double jsRound(double x) {
  // ECMAScript Math.round: halves round toward +Infinity.
  if (std::isnan(x) || std::isinf(x)) return x;
  return std::floor(x + 0.5);
}

const Value* childOf(const Value& obj, const std::string& key) {
  if (obj.tag() != Value::Tag::Object) return nullptr;
  for (const auto& kv : obj.asObject())
    if (kv.first == key) return &kv.second;
  return nullptr;
}

// A field read with dot-path support: "customer.name" -> obj.customer.name
bool fieldOf(const Value& obj, const std::string& path, Value& out) {
  const Value* cur = &obj;
  size_t start = 0;
  while (true) {
    const size_t dot = path.find('.', start);
    const std::string key =
        path.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
    const Value* next = childOf(*cur, key);
    if (!next) return false;
    if (dot == std::string::npos) {
      out = *next;
      return true;
    }
    cur = next;
    start = dot + 1;
  }
}

double toNumberSafe(const Value& v) { return toNumber(v); }

bool isNumericValue(const Value& v) {
  if (v.tag() == Value::Tag::Number) return true;
  if (v.tag() != Value::Tag::String) return false;
  const std::string& s = v.asString();
  if (s.empty()) return false;
  return jsToNumberOpt(s).has_value();
}

// ─── Locale collation ───────────────────────────────────────────────────────

struct Folded {
  std::string base;
  char caseRank = '0';   // '0' lowercase/base, '1' uppercase
  char accentRank = '0';
};

Folded foldAscii(unsigned cp) {
  Folded f;
  if (cp >= 'A' && cp <= 'Z') {
    f.base = std::string(1, (char)(cp - 'A' + 'a'));
    f.caseRank = '1';
  } else if (cp >= 'a' && cp <= 'z') {
    f.base = std::string(1, (char)cp);
  } else if (cp < 0x80) {
    f.base = std::string(1, (char)cp);
  } else {
    f.base = "~"; // unmapped: sorts after ASCII, deterministically
    f.accentRank = '1';
  }
  return f;
}

struct FoldEntry {
  unsigned cp;
  const char* base;
  char caseRank;
};

// Latin-1 Supplement and the common Latin Extended-A letters, folded to their base.
const FoldEntry kFoldTable[] = {
    {0xC0, "a", '1'}, {0xC1, "a", '1'}, {0xC2, "a", '1'}, {0xC3, "a", '1'}, {0xC4, "a", '1'},
    {0xC5, "a", '1'}, {0xC6, "ae", '1'}, {0xC7, "c", '1'}, {0xC8, "e", '1'}, {0xC9, "e", '1'},
    {0xCA, "e", '1'}, {0xCB, "e", '1'}, {0xCC, "i", '1'}, {0xCD, "i", '1'}, {0xCE, "i", '1'},
    {0xCF, "i", '1'}, {0xD0, "d", '1'}, {0xD1, "n", '1'}, {0xD2, "o", '1'}, {0xD3, "o", '1'},
    {0xD4, "o", '1'}, {0xD5, "o", '1'}, {0xD6, "o", '1'}, {0xD8, "o", '1'}, {0xD9, "u", '1'},
    {0xDA, "u", '1'}, {0xDB, "u", '1'}, {0xDC, "u", '1'}, {0xDD, "y", '1'}, {0xDE, "th", '1'},
    {0xDF, "ss", '0'}, {0xE0, "a", '0'}, {0xE1, "a", '0'}, {0xE2, "a", '0'}, {0xE3, "a", '0'},
    {0xE4, "a", '0'}, {0xE5, "a", '0'}, {0xE6, "ae", '0'}, {0xE7, "c", '0'}, {0xE8, "e", '0'},
    {0xE9, "e", '0'}, {0xEA, "e", '0'}, {0xEB, "e", '0'}, {0xEC, "i", '0'}, {0xED, "i", '0'},
    {0xEE, "i", '0'}, {0xEF, "i", '0'}, {0xF0, "d", '0'}, {0xF1, "n", '0'}, {0xF2, "o", '0'},
    {0xF3, "o", '0'}, {0xF4, "o", '0'}, {0xF5, "o", '0'}, {0xF6, "o", '0'}, {0xF8, "o", '0'},
    {0xF9, "u", '0'}, {0xFA, "u", '0'}, {0xFB, "u", '0'}, {0xFC, "u", '0'}, {0xFD, "y", '0'},
    {0xFE, "th", '0'}, {0xFF, "y", '0'}, {0x100, "a", '1'}, {0x101, "a", '0'}, {0x102, "a", '1'},
    {0x103, "a", '0'}, {0x104, "a", '1'}, {0x105, "a", '0'}, {0x106, "c", '1'}, {0x107, "c", '0'},
    {0x10C, "c", '1'}, {0x10D, "c", '0'}, {0x10E, "d", '1'}, {0x10F, "d", '0'}, {0x110, "d", '1'},
    {0x111, "d", '0'}, {0x112, "e", '1'}, {0x113, "e", '0'}, {0x116, "e", '1'}, {0x117, "e", '0'},
    {0x118, "e", '1'}, {0x119, "e", '0'}, {0x11A, "e", '1'}, {0x11B, "e", '0'}, {0x11E, "g", '1'},
    {0x11F, "g", '0'}, {0x122, "g", '1'}, {0x123, "g", '0'}, {0x12A, "i", '1'}, {0x12B, "i", '0'},
    {0x130, "i", '1'}, {0x131, "i", '0'}, {0x139, "l", '1'}, {0x13A, "l", '0'}, {0x141, "l", '1'},
    {0x142, "l", '0'}, {0x143, "n", '1'}, {0x144, "n", '0'}, {0x147, "n", '1'}, {0x148, "n", '0'},
    {0x14C, "o", '1'}, {0x14D, "o", '0'}, {0x150, "o", '1'}, {0x151, "o", '0'}, {0x152, "oe", '1'},
    {0x153, "oe", '0'}, {0x154, "r", '1'}, {0x155, "r", '0'}, {0x158, "r", '1'}, {0x159, "r", '0'},
    {0x15A, "s", '1'}, {0x15B, "s", '0'}, {0x15E, "s", '1'}, {0x15F, "s", '0'}, {0x160, "s", '1'},
    {0x161, "s", '0'}, {0x162, "t", '1'}, {0x163, "t", '0'}, {0x164, "t", '1'}, {0x165, "t", '0'},
    {0x16A, "u", '1'}, {0x16B, "u", '0'}, {0x16E, "u", '1'}, {0x16F, "u", '0'}, {0x170, "u", '1'},
    {0x171, "u", '0'}, {0x179, "z", '1'}, {0x17A, "z", '0'}, {0x17B, "z", '1'}, {0x17C, "z", '0'},
    {0x17D, "z", '1'}, {0x17E, "z", '0'},
};

unsigned decodeUtf8(const std::string& s, size_t& i) {
  unsigned char c = (unsigned char)s[i];
  if (c < 0x80) {
    i++;
    return c;
  }
  unsigned cp = c & 0x3F;
  int extra = 0;
  if ((c & 0xE0) == 0xC0) {
    cp = c & 0x1F;
    extra = 1;
  } else if ((c & 0xF0) == 0xE0) {
    cp = c & 0x0F;
    extra = 2;
  } else if ((c & 0xF8) == 0xF0) {
    cp = c & 0x07;
    extra = 3;
  } else {
    i++;
    return 0xFFFD;
  }
  for (int k = 0; k < extra && i + 1 < s.size(); k++) {
    i++;
    cp = (cp << 6) | ((unsigned char)s[i] & 0x3F);
  }
  i++;
  return cp;
}

// ECMAScript `localeCompare` with no arguments, approximated: base-letter order first,
// then lowercase before uppercase, then unaccented before accented.
int localeCompareImpl(const std::string& a, const std::string& b) {
  std::string pa, pb, ca, cb, aa, ab;
  for (const std::string* s : {&a, &b}) {
    std::string primary, caseRanks, accents;
    size_t i = 0;
    while (i < s->size()) {
      const unsigned cp = decodeUtf8(*s, i);
      Folded f = foldAscii(cp);
      bool mapped = cp < 0x80;
      if (!mapped) {
        for (const auto& entry : kFoldTable) {
          if (entry.cp == cp) {
            f.base = entry.base;
            f.caseRank = entry.caseRank;
            f.accentRank = '1';
            mapped = true;
            break;
          }
        }
      }
      primary += f.base;
      caseRanks += f.caseRank;
      accents += f.accentRank;
    }
    if (s == &a) {
      pa = primary;
      ca = caseRanks;
      aa = accents;
    } else {
      pb = primary;
      cb = caseRanks;
      ab = accents;
    }
  }
  if (pa != pb) return pa < pb ? -1 : 1;
  if (ca != cb) return ca < cb ? -1 : 1;
  if (aa != ab) return aa < ab ? -1 : 1;
  return 0;
}

Value objGet(const Value& obj, const std::string& key) {
  if (obj.tag() != Value::Tag::Object) return Value::null();
  return obj.get(key);
}

// `a.field` reads an object field; on an array it plucks (a digit field indexes, and
// `.length` is the element count). Anything else gives null (language.md §3.3).
Value memberOf(const Value& target, const std::string& field) {
  if (target.tag() == Value::Tag::Object) return target.get(field);
  if (target.tag() == Value::Tag::Array) {
    if (field == "length") return Value::number((double)target.asArray().size());
    if (!field.empty()) {
      bool digits = true;
      for (char c : field)
        if (c < '0' || c > '9') digits = false;
      if (digits) {
        const size_t index = (size_t)std::strtoul(field.c_str(), nullptr, 10);
        if (index < target.asArray().size()) return target.asArray()[index];
      }
    }
    return Value::null();
  }
  return Value::null();
}

} // namespace

// ─── Store ──────────────────────────────────────────────────────────────────

Value Store::get(const std::string& name) const {
  for (const auto& kv : entries_)
    if (kv.first == name) return kv.second;
  return Value::null();
}

bool Store::has(const std::string& name) const {
  for (const auto& kv : entries_)
    if (kv.first == name) return true;
  return false;
}

void Store::set(const std::string& name, Value value, bool pristine) {
  if (pristine) pristine_.insert(name);
  else pristine_.erase(name);
  for (auto& kv : entries_) {
    if (kv.first != name) continue;
    const Value& existing = kv.second;
    if (sameValue(existing, value)) return;
    if (value.tag() == Value::Tag::Object && existing.tag() == Value::Tag::Object &&
        shallowSameObject(value, existing))
      return;
    kv.second = std::move(value);
    notify();
    return;
  }
  entries_.emplace_back(name, std::move(value));
  notify();
}

void Store::remove(const std::string& name) {
  for (size_t i = 0; i < entries_.size(); i++) {
    if (entries_[i].first == name) {
      entries_.erase(entries_.begin() + (long)i);
      notify();
      return;
    }
  }
}

void Store::clear() {
  entries_.clear();
  pristine_.clear();
  notify();
}

Value Store::getSnapshot() const { return Value::object(entries_); }

void Store::subscribe(std::function<void()> listener) { listeners_.push_back(std::move(listener)); }

void Store::notify() {
  auto copy = listeners_;
  for (auto& l : copy) l();
}

void Store::initialize(const Value& defaults, const Value& persisted) {
  bool changed = false;
  if (persisted.tag() == Value::Tag::Object) {
    for (const auto& kv : persisted.asObject()) {
      pristine_.erase(kv.first);
      if (!has(kv.first) || !sameValue(get(kv.first), kv.second)) {
        set(kv.first, kv.second);
        changed = true;
      }
    }
  }
  if (defaults.tag() == Value::Tag::Object) {
    for (const auto& kv : defaults.asObject()) {
      if (!has(kv.first)) {
        set(kv.first, kv.second);
        pristine_.insert(kv.first);
        changed = true;
      } else if (pristine_.count(kv.first) && !sameValue(get(kv.first), kv.second)) {
        set(kv.first, kv.second);
        changed = true;
      }
    }
  }
  if (changed) notify();
}

// ─── Action plans ───────────────────────────────────────────────────────────

bool isActionPlan(const Value& v) { return v.tag() == Value::Tag::ActionPlan && v.asPlan() != nullptr; }

Value stripReactiveAssign(const Value& v, const EvaluationContext& ctx) {
  if (v.tag() != Value::Tag::Binding) return v;
  auto b = v.asBinding();
  if (!b) return Value::null();
  return ctx.getState ? ctx.getState(b->target) : Value::null();
}

namespace {

Value makePlan(std::vector<ActionStep> steps) {
  auto plan = std::make_shared<ActionPlan>();
  plan->steps = std::move(steps);
  return Value::plan(plan);
}

Value flattenPlans(const std::vector<Value>& values) {
  std::vector<ActionStep> steps;
  for (const auto& v : values) {
    if (isActionPlan(v)) {
      for (const auto& s : v.asPlan()->steps) steps.push_back(s);
    }
  }
  return makePlan(std::move(steps));
}

Value paramsSchemaOf(const std::vector<ParamDef>& params) {
  std::vector<std::pair<std::string, Value>> properties;
  std::vector<Value> required;
  for (const auto& p : params) {
    properties.emplace_back(p.name, p.schema.isNull() ? Value::object({}) : p.schema);
    if (p.required) required.push_back(Value::string(p.name));
  }
  return Value::object({{"type", Value::string("object")},
                        {"properties", Value::object(properties)},
                        {"required", Value::array(required)}});
}

bool missesRequired(const Value& args, const std::vector<ParamDef>& params) {
  for (const auto& p : params) {
    if (!p.required || p.hasDefault) continue;
    if (!args.hasKey(p.name)) return true;
    if (args.get(p.name).isNull()) return true;
  }
  return false;
}

Checked checkValue(const Value& value, const Value& schema, const std::string& name,
                   const std::string& path, const EvaluationContext& ctx, bool strict) {
  MaterializeCtx m;
  m.partial = false;
  m.cat = nullptr;
  Checked checked = detail::validateSchemaValue(value, schema, name, path, m);
  for (const auto& e : m.errors)
    if (ctx.reportError) ctx.reportError("@" + name + ": " + e.message);
  if (strict && !m.errors.empty()) return {Checked::Kind::Invalid, Value::null()};
  return checked;
}

Value evaluateArgs(const ASTNode& node, const EvaluationContext& ctx) {
  std::vector<std::pair<std::string, ASTPtr>> named = node.mappedProps;
  if (named.empty()) {
    const auto& table = builtinCallDefs();
    auto it = table.find(node.name);
    if (it != table.end()) {
      for (size_t i = 0; i < it->second.params.size() && i < node.args.size(); i++)
        named.emplace_back(it->second.params[i].name, node.args[i]);
    }
  }
  Value out = Value::object({});
  for (const auto& kv : named) {
    if (!kv.second) continue;
    out.set(kv.first, evaluate(kv.second, ctx));
  }
  return out;
}

// A library function's or action's args; an explicit null for an optional param is
// omitted, so its default applies.
Value callArgs(const ASTNode& node, const EvaluationContext& ctx,
               const std::vector<ParamDef>& params) {
  std::vector<std::pair<std::string, ASTPtr>> named = node.mappedProps;
  if (named.empty()) {
    for (size_t i = 0; i < params.size() && i < node.args.size(); i++)
      named.emplace_back(params[i].name, node.args[i]);
  }
  Value args = Value::object({});
  for (const auto& kv : named) {
    if (!kv.second) continue;
    args.set(kv.first, evaluate(kv.second, ctx));
  }
  std::set<std::string> required;
  for (const auto& p : params)
    if (p.required) required.insert(p.name);
  std::vector<std::pair<std::string, Value>> kept;
  for (const auto& kv : args.asObject()) {
    if (kv.second.isNull() && !required.count(kv.first)) continue;
    kept.push_back(kv);
  }
  return Value::object(std::move(kept));
}

Value callBuiltinFunction(const std::string& name, const Value& args) {
  auto argOf = [&](const char* key) -> const Value* { return args.find(key); };
  const Value* array = argOf("array");
  const bool isArray = array && array->tag() == Value::Tag::Array;
  const Value* numbers = argOf("numbers");

  if (name == "Count") return Value::number(isArray ? (double)array->asArray().size() : 0);
  if (name == "First")
    return isArray && !array->asArray().empty() ? array->asArray().front() : Value::null();
  if (name == "Last")
    return isArray && !array->asArray().empty() ? array->asArray().back() : Value::null();
  if (name == "Sum") {
    double total = 0;
    if (numbers && numbers->tag() == Value::Tag::Array)
      for (const auto& v : numbers->asArray()) total += toNumberSafe(v);
    return Value::number(total);
  }
  if (name == "Avg") {
    if (!numbers || numbers->tag() != Value::Tag::Array || numbers->asArray().empty())
      return Value::number(0);
    double total = 0;
    for (const auto& v : numbers->asArray()) total += toNumberSafe(v);
    return Value::number(total / (double)numbers->asArray().size());
  }
  if (name == "Min" || name == "Max") {
    if (!numbers || numbers->tag() != Value::Tag::Array || numbers->asArray().empty())
      return Value::number(0);
    double acc = toNumberSafe(numbers->asArray().front());
    for (const auto& v : numbers->asArray()) {
      const double n = toNumberSafe(v);
      acc = name == "Min" ? std::min(acc, n) : std::max(acc, n);
    }
    return Value::number(acc);
  }
  if (name == "Sort") {
    if (!isArray) return array ? *array : Value::null();
    const Value* fieldArg = argOf("field");
    const std::string field = fieldArg ? jsToString(*fieldArg) : std::string();
    const Value* dirArg = argOf("direction");
    const bool desc = dirArg && !dirArg->isNull() && jsToString(*dirArg) == "desc";
    std::vector<Value> items = array->asArray();
    std::vector<std::pair<size_t, Value>> indexed;
    indexed.reserve(items.size());
    for (size_t i = 0; i < items.size(); i++) indexed.emplace_back(i, items[i]);

    auto cmp = [&](const std::pair<size_t, Value>& a, const std::pair<size_t, Value>& b) {
      Value av = a.second;
      Value bv = b.second;
      if (!field.empty()) {
        Value found;
        av = fieldOf(a.second, field, found) ? found : Value::null();
        bv = fieldOf(b.second, field, found) ? found : Value::null();
      }
      const bool aNum = isNumericValue(av);
      const bool bNum = isNumericValue(bv);
      int order = 0;
      if (aNum && bNum) {
        const double diff = toNumberSafe(av) - toNumberSafe(bv);
        order = diff < 0 ? -1 : (diff > 0 ? 1 : 0);
      } else {
        order = localeCompareImpl(av.isNull() ? std::string() : jsToString(av),
                                  bv.isNull() ? std::string() : jsToString(bv));
      }
      if (order == 0) return a.first < b.first; // stable
      return desc ? order > 0 : order < 0;
    };
    std::stable_sort(indexed.begin(), indexed.end(), cmp);
    std::vector<Value> out;
    out.reserve(indexed.size());
    for (auto& kv : indexed) out.push_back(kv.second);
    return Value::array(std::move(out));
  }
  if (name == "Filter") {
    if (!isArray) return Value::array({});
    const Value* fieldArg = argOf("field");
    const std::string field = fieldArg ? jsToString(*fieldArg) : std::string();
    const Value* opArg = argOf("operator");
    const std::string op = (opArg && !opArg->isNull()) ? jsToString(*opArg) : std::string();
    const Value* target = argOf("value");
    const Value targetValue = target ? *target : Value::null();
    std::vector<Value> out;
    for (const auto& item : array->asArray()) {
      Value v = item;
      if (!field.empty()) {
        Value found;
        v = fieldOf(item, field, found) ? found : Value::null();
      }
      bool keep = false;
      if (op.empty() || op == "==") keep = isLooselyEqual(v, targetValue);
      else if (op == "!=") keep = !isLooselyEqual(v, targetValue);
      else if (op == ">") keep = toNumberSafe(v) > toNumberSafe(targetValue);
      else if (op == "<") keep = toNumberSafe(v) < toNumberSafe(targetValue);
      else if (op == ">=") keep = toNumberSafe(v) >= toNumberSafe(targetValue);
      else if (op == "<=") keep = toNumberSafe(v) <= toNumberSafe(targetValue);
      else if (op == "contains")
        keep = (v.isNull() ? std::string() : jsToString(v))
                   .find(targetValue.isNull() ? std::string() : jsToString(targetValue)) !=
               std::string::npos;
      else keep = false;
      if (keep) out.push_back(item);
    }
    return Value::array(std::move(out));
  }
  if (name == "Round" || name == "Abs" || name == "Floor" || name == "Ceil") {
    const Value* numberArg = argOf("number");
    const Value numberValue = numberArg ? *numberArg : Value::null();
    double factor = 1;
    if (name == "Round") {
      const Value* decArg = argOf("decimals");
      const double decimals = (decArg && !decArg->isNull()) ? toNumberSafe(*decArg) : 0;
      factor = std::pow(10.0, decimals);
    }
    std::function<Value(const Value&)> applyOne = [&](const Value& v) -> Value {
      if (v.tag() == Value::Tag::Array) {
        std::vector<Value> out;
        for (const auto& item : v.asArray()) out.push_back(applyOne(item));
        return Value::array(std::move(out));
      }
      const double n = toNumberSafe(v);
      if (name == "Round") return Value::number(jsRound(n * factor) / factor);
      if (name == "Abs") return Value::number(std::fabs(n));
      if (name == "Floor") return Value::number(std::floor(n));
      return Value::number(std::ceil(n));
    };
    return applyOne(numberValue);
  }
  return Value::null();
}

ASTPtr substituteRef(const ASTPtr& node, const std::string& varName, const Value& value);

std::vector<std::pair<std::string, ASTPtr>> mapValues(
    const std::vector<std::pair<std::string, ASTPtr>>& record,
    const std::function<ASTPtr(const ASTPtr&)>& fn) {
  std::vector<std::pair<std::string, ASTPtr>> out;
  for (const auto& kv : record) out.emplace_back(kv.first, fn(kv.second));
  return out;
}

ASTPtr substituteRef(const ASTPtr& node, const std::string& varName, const Value& value) {
  if (!node) return node;
  switch (node->k) {
    case NodeKind::Ref:
      return node->name == varName ? toLiteralAST(value) : node;
    case NodeKind::Member: {
      ASTPtr subObj = substituteRef(node->a, varName, value);
      if (subObj->k == NodeKind::Obj) {
        for (const auto& kv : subObj->entries)
          if (kv.first == node->name) return kv.second;
      }
      auto out = std::make_shared<ASTNode>(*node);
      out->a = subObj;
      return out;
    }
    case NodeKind::Index: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = substituteRef(node->a, varName, value);
      out->b = substituteRef(node->b, varName, value);
      return out;
    }
    case NodeKind::BinOp: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = substituteRef(node->a, varName, value);
      out->b = substituteRef(node->b, varName, value);
      return out;
    }
    case NodeKind::UnaryOp: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = substituteRef(node->a, varName, value);
      return out;
    }
    case NodeKind::Ternary: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = substituteRef(node->a, varName, value);
      out->b = substituteRef(node->b, varName, value);
      out->c = substituteRef(node->c, varName, value);
      return out;
    }
    case NodeKind::Arr: {
      auto out = std::make_shared<ASTNode>(*node);
      out->args.clear();
      for (const auto& e : node->args) out->args.push_back(substituteRef(e, varName, value));
      return out;
    }
    case NodeKind::Obj: {
      auto out = std::make_shared<ASTNode>(*node);
      out->entries.clear();
      for (const auto& kv : node->entries)
        out->entries.emplace_back(kv.first, substituteRef(kv.second, varName, value));
      return out;
    }
    case NodeKind::Comp: {
      auto out = std::make_shared<ASTNode>(*node);
      out->args.clear();
      for (const auto& a : node->args) out->args.push_back(substituteRef(a, varName, value));
      if (!node->mappedProps.empty())
        out->mappedProps =
            mapValues(node->mappedProps, [&](const ASTPtr& a) { return substituteRef(a, varName, value); });
      return out;
    }
    case NodeKind::Assign: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = substituteRef(node->a, varName, value);
      return out;
    }
    default:
      return node;
  }
}

// Evaluate a single prop value with binding awareness. A `$variable` passed to a
// bindable prop becomes a two-way binding; anywhere else it reads its value.
Value evaluatePropValue(const Value& value, const EvaluationContext& ctx, bool reactive,
                        const std::function<Value(const Value&)>& recurseElement,
                        const std::function<Value(const Value&, bool)>& recurse) {
  if (value.isNull()) return value;
  switch (value.tag()) {
    case Value::Tag::Bool:
    case Value::Tag::Number:
    case Value::Tag::String:
      return value;
    case Value::Tag::Binding:
      return reactive ? value : stripReactiveAssign(value, ctx);
    case Value::Tag::AST: {
      const ASTPtr node = value.asAST();
      if (!node) return Value::null();
      if (node->k == NodeKind::StateRef && reactive) {
        auto binding = std::make_shared<Binding>();
        binding->target = node->name;
        auto self = std::make_shared<ASTNode>();
        self->k = NodeKind::StateRef;
        self->name = "$value";
        binding->expr = self;
        return Value::binding(binding);
      }
      const Value result = evaluate(node, ctx);
      if (result.tag() == Value::Tag::Element) return recurseElement(result);
      if (result.tag() == Value::Tag::Array) {
        std::vector<Value> out;
        for (const auto& item : result.asArray())
          out.push_back(item.tag() == Value::Tag::Element ? recurseElement(item) : item);
        return Value::array(std::move(out));
      }
      if (result.tag() == Value::Tag::Binding && !reactive) return stripReactiveAssign(result, ctx);
      return result;
    }
    case Value::Tag::Array: {
      std::vector<Value> out;
      for (const auto& v : value.asArray()) out.push_back(recurse(v, reactive));
      return Value::array(std::move(out));
    }
    case Value::Tag::Element:
      return recurseElement(value);
    case Value::Tag::ActionPlan:
      return value;
    case Value::Tag::Object: {
      bool needsEval = false;
      for (const auto& kv : value.asObject()) {
        const Value::Tag tag = kv.second.tag();
        if (tag == Value::Tag::AST || tag == Value::Tag::Array || tag == Value::Tag::Object ||
            tag == Value::Tag::Element || tag == Value::Tag::Binding ||
            tag == Value::Tag::ActionPlan) {
          needsEval = true;
          break;
        }
      }
      if (!needsEval) return value;
      std::vector<std::pair<std::string, Value>> out;
      for (const auto& kv : value.asObject()) out.emplace_back(kv.first, recurse(kv.second, reactive));
      return Value::object(std::move(out));
    }
    default:
      return value;
  }
}

// Evaluate a nested element's props with the current context.
struct PropEval {
  const EvaluationContext& ctx;
  Value prop(const Value& v, bool reactive);
  Value element(const Value& el);
};

Value PropEval::prop(const Value& v, bool reactive) {
  return evaluatePropValue(
      v, ctx, reactive, [this](const Value& e) { return element(e); },
      [this](const Value& v2, bool r) -> Value { return prop(v2, r); });
}

Value PropEval::element(const Value& el) {
  auto node = el.asElement();
  if (!node || !node->hasDynamicProps) return el;
  auto copy = std::make_shared<ElementNode>(*node);
  for (auto& kv : copy->props) {
    const bool reactive = ctx.cat && ctx.cat->components.has(copy->typeName) &&
                          ctx.cat->components.find(copy->typeName)->bindable.count(kv.first) != 0;
    kv.second = prop(kv.second, reactive);
  }
  return Value::element(copy);
}

Value evaluateElementInline(const Value& element, const EvaluationContext& ctx) {
  PropEval eval{ctx};
  return eval.element(element);
}

Value evaluateActionCall(const ASTNode& node, const EvaluationContext& ctx) {
  const std::string& name = node.name;
  if (name == "Action") {
    Value list = !node.args.empty() ? evaluate(node.args[0], ctx) : Value::array({});
    std::vector<Value> values;
    if (list.tag() == Value::Tag::Array) values = list.asArray();
    return flattenPlans(values);
  }
  if (name == "Run") {
    if (node.args.empty() || !node.args[0] || node.args[0]->k != NodeKind::RuntimeRef)
      return makePlan({});
    ActionStep step;
    step.type = "run";
    step.statementId = node.args[0]->name;
    step.refType = node.args[0]->refType;
    return makePlan({step});
  }
  if (name == "Set") {
    if (node.args.size() < 2 || !node.args[0] || node.args[0]->k != NodeKind::StateRef)
      return makePlan({});
    ActionStep step;
    step.type = "set";
    step.target = node.args[0]->name;
    step.valueAST = node.args[1];
    return makePlan({step});
  }
  if (name == "Reset") {
    std::vector<std::string> targets;
    for (const auto& a : node.args)
      if (a && a->k == NodeKind::StateRef) targets.push_back(a->name);
    if (targets.empty()) return makePlan({});
    ActionStep step;
    step.type = "reset";
    step.targets = std::move(targets);
    return makePlan({step});
  }
  if (name == "ToAssistant") {
    const Value args = evaluateArgs(node, ctx);
    ActionStep step;
    step.type = "continue_conversation";
    step.message = args.hasKey("message") ? jsToString(args.get("message")) : std::string();
    if (args.hasKey("context") && !args.get("context").isNull()) step.context = args.get("context");
    return makePlan({step});
  }
  if (name == "OpenUrl") {
    const Value args = evaluateArgs(node, ctx);
    ActionStep step;
    step.type = "open_url";
    step.url = args.hasKey("url") ? jsToString(args.get("url")) : std::string();
    return makePlan({step});
  }
  return makePlan({});
}

Value evaluateLazyBuiltin(const ASTNode& node, const EvaluationContext& ctx) {
  if (node.name != "Each") return Value::null();
  if (node.args.size() < 3) return Value::array({});
  const Value arr = evaluate(node.args[0], ctx);
  if (arr.tag() != Value::Tag::Array) return Value::array({});
  const ASTPtr& varArg = node.args[1];
  std::string varName;
  if (varArg->k == NodeKind::Ref) varName = varArg->name;
  else if (varArg->k == NodeKind::Str) varName = varArg->str;
  if (varName.empty()) return Value::array({});
  const ASTPtr& tmpl = node.args[2];

  std::vector<Value> out;
  for (const auto& item : arr.asArray()) {
    const ASTPtr substituted = substituteRef(tmpl, varName, item);
    EvaluationContext child = ctx;
    const Value captured = item;
    child.resolveRef = [ctx, varName, captured](const std::string& refName) -> Value {
      if (refName == varName) return captured;
      return ctx.resolveRef ? ctx.resolveRef(refName) : Value::null();
    };
    Value result = evaluate(substituted, child);
    if (result.tag() == Value::Tag::Element) result = evaluateElementInline(result, child);
    out.push_back(std::move(result));
  }
  return Value::array(std::move(out));
}

Value callFunction(const std::string& name, const RuntimeFunction& def, const ASTNode& node,
                   const EvaluationContext& ctx) {
  // Derive positional params from the function's JSON Schema.
  std::vector<ParamDef> params;
  const Value* properties = nullptr;
  for (const auto& kv : def.params.asObject())
    if (kv.first == "properties") properties = &kv.second;
  std::set<std::string> required;
  for (const auto& kv : def.params.asObject())
    if (kv.first == "required" && kv.second.tag() == Value::Tag::Array)
      for (const auto& r : kv.second.asArray())
        if (r.tag() == Value::Tag::String) required.insert(r.asString());
  if (properties && properties->tag() == Value::Tag::Object) {
    for (const auto& kv : properties->asObject()) {
      ParamDef p;
      p.name = kv.first;
      p.required = required.count(kv.first) != 0;
      Value dflt;
      p.hasDefault = detail::schemaDefaultValue(kv.second, dflt);
      if (p.hasDefault) p.defaultValue = dflt;
      p.schema = kv.second;
      params.push_back(std::move(p));
    }
  }
  Value raw = callArgs(node, ctx, params);
  if (missesRequired(raw, params)) return Value::null();
  Checked checked = checkValue(raw, def.params, name, "", ctx, false);
  if (checked.kind == Checked::Kind::Invalid) return Value::null();
  if (checked.kind == Checked::Kind::Omit) return Value::null();
  Value result;
  try {
    result = def.fn ? def.fn(checked.value) : Value::null();
  } catch (const std::exception& e) {
    if (ctx.reportError) ctx.reportError("@" + name + " threw: " + e.what());
    return Value::null();
  } catch (...) {
    if (ctx.reportError) ctx.reportError("@" + name + " threw");
    return Value::null();
  }
  if (def.returns.isNull()) return result;
  Checked returned = checkValue(result, def.returns, name, "/returns", ctx, false);
  if (returned.kind == Checked::Kind::Invalid) return Value::null();
  if (returned.kind == Checked::Kind::Omit) return Value::null();
  return returned.value;
}

Value evaluateCustomAction(const ASTNode& node, const CallDef& def, const EvaluationContext& ctx) {
  Value args = callArgs(node, ctx, def.params);
  if (missesRequired(args, def.params)) return makePlan({});
  Checked params = checkValue(args, paramsSchemaOf(def.params), node.name, "", ctx, true);
  if (params.kind == Checked::Kind::Invalid || params.kind == Checked::Kind::Omit)
    return makePlan({});
  ActionStep step;
  step.type = "custom_action";
  step.name = node.name;
  step.params = params.value;
  step.own = true;
  return makePlan({step});
}

} // namespace

// ─── evaluate ───────────────────────────────────────────────────────────────

Value evaluate(const ASTPtr& node, const EvaluationContext& ctx) {
  if (!node) return Value::null();
  switch (node->k) {
    case NodeKind::Str: return Value::string(node->str);
    case NodeKind::Num: return Value::number(node->num);
    case NodeKind::Bool: return Value::boolean(node->boolean);
    case NodeKind::Null:
    case NodeKind::Ph: return Value::null();

    case NodeKind::StateRef: {
      if (ctx.extraScope) {
        auto it = ctx.extraScope->find(node->name);
        if (it != ctx.extraScope->end()) return it->second;
      }
      return ctx.getState ? ctx.getState(node->name) : Value::null();
    }
    case NodeKind::Ref:
    case NodeKind::RuntimeRef:
      return ctx.resolveRef ? ctx.resolveRef(node->name) : Value::null();

    case NodeKind::Arr: {
      std::vector<Value> out;
      out.reserve(node->args.size());
      for (const auto& el : node->args) out.push_back(evaluate(el, ctx));
      return Value::array(std::move(out));
    }
    case NodeKind::Obj: {
      std::vector<std::pair<std::string, Value>> out;
      out.reserve(node->entries.size());
      for (const auto& kv : node->entries) out.emplace_back(kv.first, evaluate(kv.second, ctx));
      return Value::object(std::move(out));
    }

    case NodeKind::Comp: {
      const std::string& name = node->name;
      const auto& table = builtinCallDefs();
      auto builtin = table.find(name);
      if (builtin != table.end()) {
        if (builtin->second.kind == CallDef::Kind::Function) {
          if (builtin->second.lazy) return evaluateLazyBuiltin(*node, ctx);
          return callBuiltinFunction(name, evaluateArgs(*node, ctx));
        }
        return evaluateActionCall(*node, ctx);
      }
      if (ctx.functions) {
        auto fn = ctx.functions->find(name);
        if (fn != ctx.functions->end()) return callFunction(name, fn->second, *node, ctx);
      }
      if (ctx.cat) {
        auto custom = ctx.cat->callDefs.find(name);
        if (custom != ctx.cat->callDefs.end() && !custom->second.builtin &&
            custom->second.kind == CallDef::Kind::Action)
          return evaluateCustomAction(*node, custom->second, ctx);
      }

      // A component call: named props were computed at materialization. A call with no
      // mapping is not a component at all (an inline Query/Mutation), so it is null.
      const ComponentDef* componentDef = ctx.cat ? ctx.cat->components.find(name) : nullptr;
      if (!componentDef) return Value::null();
      std::vector<std::pair<std::string, ASTPtr>> named = node->mappedProps;
      if (named.empty())
        for (size_t i = 0; i < componentDef->params.size() && i < node->args.size(); i++)
          named.emplace_back(componentDef->params[i].name, node->args[i]);
      auto el = std::make_shared<ElementNode>();
      el->typeName = name;
      el->partial = false;
      el->hasDynamicProps = true;
      if (!node->componentId.empty()) el->componentId = node->componentId;
      for (const auto& kv : named) {
        const bool reactive =
            ctx.cat && ctx.cat->components.has(name) &&
            ctx.cat->components.find(name)->bindable.count(kv.first) != 0;
        if (kv.second && kv.second->k == NodeKind::StateRef) {
          if (reactive) {
            auto binding = std::make_shared<Binding>();
            binding->target = kv.second->name;
            auto self = std::make_shared<ASTNode>();
            self->k = NodeKind::StateRef;
            self->name = "$value";
            binding->expr = self;
            el->props.emplace_back(kv.first, Value::binding(binding));
          } else if (ctx.cat) {
            el->props.emplace_back(kv.first,
                                   ctx.getState ? ctx.getState(kv.second->name) : Value::null());
          } else {
            el->props.emplace_back(kv.first, Value::ast(kv.second));
          }
        } else {
          el->props.emplace_back(kv.first, evaluate(kv.second, ctx));
        }
      }
      if (ctx.cat) {
        for (auto& kv : el->props) {
          if (kv.second.tag() == Value::Tag::Element) {
            kv.second = evaluateElementInline(kv.second, ctx);
          } else if (kv.second.tag() == Value::Tag::Array) {
            std::vector<Value> out;
            for (const auto& item : kv.second.asArray())
              out.push_back(item.tag() == Value::Tag::Element ? evaluateElementInline(item, ctx)
                                                              : item);
            kv.second = Value::array(std::move(out));
          }
        }
      }
      return Value::element(el);
    }

    case NodeKind::BinOp: {
      if (node->op == "&&") {
        const Value left = evaluate(node->a, ctx);
        return toBoolean(left) ? evaluate(node->b, ctx) : left;
      }
      if (node->op == "||") {
        const Value left = evaluate(node->a, ctx);
        return toBoolean(left) ? left : evaluate(node->b, ctx);
      }
      const Value left = evaluate(node->a, ctx);
      const Value right = evaluate(node->b, ctx);
      const std::string& op = node->op;
      if (op == "+") {
        if (left.tag() == Value::Tag::String || right.tag() == Value::Tag::String)
          return Value::string((left.isNull() ? std::string() : jsToString(left)) +
                               (right.isNull() ? std::string() : jsToString(right)));
        return Value::number(toNumber(left) + toNumber(right));
      }
      if (op == "-") return Value::number(toNumber(left) - toNumber(right));
      if (op == "*") return Value::number(toNumber(left) * toNumber(right));
      if (op == "/") {
        const double divisor = toNumber(right);
        return Value::number(divisor == 0 ? 0 : toNumber(left) / divisor);
      }
      if (op == "%") {
        const double divisor = toNumber(right);
        return Value::number(divisor == 0 ? 0 : std::fmod(toNumber(left), divisor));
      }
      if (op == "==") return Value::boolean(isLooselyEqual(left, right));
      if (op == "!=") return Value::boolean(!isLooselyEqual(left, right));
      if (op == ">") return Value::boolean(toNumber(left) > toNumber(right));
      if (op == "<") return Value::boolean(toNumber(left) < toNumber(right));
      if (op == ">=") return Value::boolean(toNumber(left) >= toNumber(right));
      if (op == "<=") return Value::boolean(toNumber(left) <= toNumber(right));
      return Value::null();
    }

    case NodeKind::UnaryOp: {
      if (node->op == "!") return Value::boolean(!toBoolean(evaluate(node->a, ctx)));
      if (node->op == "-") return Value::number(-toNumber(evaluate(node->a, ctx)));
      return Value::null();
    }

    case NodeKind::Ternary:
      return toBoolean(evaluate(node->a, ctx)) ? evaluate(node->b, ctx) : evaluate(node->c, ctx);

    case NodeKind::Member: {
      const Value obj = evaluate(node->a, ctx);
      if (obj.isNull()) return Value::null();
      if (obj.tag() == Value::Tag::Array) {
        // `a.length`, else a pluck: the field from every element (null where missing).
        if (node->name == "length") return Value::number((double)obj.asArray().size());
        std::vector<Value> out;
        for (const auto& item : obj.asArray()) out.push_back(memberOf(item, node->name));
        return Value::array(std::move(out));
      }
      return memberOf(obj, node->name);
    }

    case NodeKind::Index: {
      const Value obj = evaluate(node->a, ctx);
      const Value idx = evaluate(node->b, ctx);
      if (obj.isNull() || idx.isNull()) return Value::null();
      if (obj.tag() == Value::Tag::Array) {
        const double n = toNumber(idx);
        if (n != std::floor(n) || n < 0 || n >= (double)obj.asArray().size()) return Value::null();
        return obj.asArray()[(size_t)n];
      }
      if (obj.tag() == Value::Tag::Object) return objGet(obj, jsToString(idx));
      return Value::null();
    }

    case NodeKind::Assign: {
      auto binding = std::make_shared<Binding>();
      binding->target = node->name;
      binding->expr = node->a;
      return Value::binding(binding);
    }
  }
  return Value::null();
}

// ─── Tree evaluation ────────────────────────────────────────────────────────

Value evaluateElementProps(const Value& element, const EvalTreeContext& tree) {
  auto el = element.asElement();
  if (!el) return element;
  if (!el->hasDynamicProps) return element;
  auto copy = std::make_shared<ElementNode>(*el);
  std::string key;
  auto report = [&](const std::string& message) {
    if (!tree.errors) return;
    ValidationError error;
    error.code = "runtime-error";
    error.component = copy->typeName;
    if (copy->statementId) {
      error.statementId = *copy->statementId;
      error.hasStatementId = true;
    }
    error.message = "Evaluating prop \"" + key + "\" on " + copy->typeName + " failed: " + message;
    error.path = "/" + key;
    tree.errors->push_back(std::move(error));
  };

  for (auto& kv : copy->props) {
    key = kv.first;
    const bool reactive = tree.cat && tree.cat->components.has(copy->typeName) &&
                          tree.cat->components.find(copy->typeName)->bindable.count(key) != 0;
    try {
      EvaluationContext propCtx = tree.ctx;
      if (propCtx.functions) {
        propCtx.reportError = [&](const std::string& message) { report(message); };
      }
      std::function<Value(const Value&)> recurseElement = [&](const Value& inner) -> Value {
        return evaluateElementProps(inner, tree);
      };
      std::function<Value(const Value&, bool)> recurse;
      recurse = [&](const Value& v, bool r) -> Value {
        return evaluatePropValue(v, propCtx, r, recurseElement, recurse);
      };
      kv.second = evaluatePropValue(kv.second, propCtx, reactive, recurseElement, recurse);
    } catch (const std::exception& e) {
      report(e.what());
    } catch (...) {
      report("unknown error");
    }
  }
  return Value::element(copy);
}

Value evaluateRoot(const ParseResult& result, const EvalTreeContext& tree) {
  if (result.root.tag() == Value::Tag::Element) return evaluateElementProps(result.root, tree);
  if (!result.rootExpression) return Value::null();
  const Value value = evaluate(result.rootExpression, tree.ctx);
  if (value.tag() == Value::Tag::Element) return evaluateElementProps(value, tree);
  if (tree.errors) {
    ValidationError error;
    error.code = "no-root";
    error.statementId = "root";
    error.hasStatementId = true;
    error.message = "root does not evaluate to a component";
    tree.errors->push_back(std::move(error));
  }
  return Value::null();
}

} // namespace openui
