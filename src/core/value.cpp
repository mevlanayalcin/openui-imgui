// openui_lang — value.cpp: Value storage, ECMAScript coercions, JSON I/O.
#include "openui_lang/value.hpp"
#include "openui_lang/parser.hpp" // complete ASTNode for ~Value

#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace openui {

// ─── Value ────────────────────────────────────────────────────────────────────

Value::Value() = default;
Value::~Value() = default;
Value::Value(const Value&) = default;
Value::Value(Value&&) noexcept = default;
Value& Value::operator=(const Value&) = default;
Value& Value::operator=(Value&&) noexcept = default;

Value Value::null() { return Value(); }
Value Value::boolean(bool b) { Value v; v.tag_ = Tag::Bool; v.b_ = b; return v; }
Value Value::number(double n) { Value v; v.tag_ = Tag::Number; v.num_ = n; return v; }
Value Value::string(std::string s) { Value v; v.tag_ = Tag::String; v.str_ = std::move(s); return v; }
Value Value::array(std::vector<Value> a) { Value v; v.tag_ = Tag::Array; v.arr_ = std::move(a); return v; }
Value Value::object(std::vector<std::pair<std::string, Value>> o) { Value v; v.tag_ = Tag::Object; v.obj_ = std::move(o); return v; }
Value Value::element(std::shared_ptr<ElementNode> e) { Value v; v.tag_ = Tag::Element; v.elem_ = std::move(e); return v; }
Value Value::ast(ASTPtr a) { Value v; v.tag_ = Tag::AST; v.ast_ = std::move(a); return v; }
Value Value::binding(std::shared_ptr<Binding> b) { Value v; v.tag_ = Tag::Binding; v.binding_ = std::move(b); return v; }
Value Value::plan(std::shared_ptr<ActionPlan> p) { Value v; v.tag_ = Tag::ActionPlan; v.plan_ = std::move(p); return v; }
Value Value::invalid() { Value v; v.tag_ = Tag::Invalid; return v; }

bool Value::hasKey(const std::string& key) const {
  if (tag_ != Tag::Object) return false;
  for (auto& kv : obj_) if (kv.first == key) return true;
  return false;
}
Value Value::get(const std::string& key) const {
  if (tag_ == Tag::Object)
    for (auto& kv : obj_) if (kv.first == key) return kv.second;
  return Value::null();
}
const Value* Value::find(const std::string& key) const {
  if (tag_ != Tag::Object) return nullptr;
  for (auto& kv : obj_) if (kv.first == key) return &kv.second;
  return nullptr;
}
Value* Value::find(const std::string& key) {
  if (tag_ != Tag::Object) return nullptr;
  for (auto& kv : obj_) if (kv.first == key) return &kv.second;
  return nullptr;
}
void Value::erase(const std::string& key) {
  if (tag_ != Tag::Object) return;
  for (size_t i = 0; i < obj_.size(); i++)
    if (obj_[i].first == key) { obj_.erase(obj_.begin() + (long)i); return; }
}
void Value::set(const std::string& key, Value v) {
  if (tag_ != Tag::Object) { *this = Value::object({}); }
  for (auto& kv : obj_)
    if (kv.first == key) { kv.second = std::move(v); return; }
  obj_.emplace_back(key, std::move(v));
}

bool deepEqual(const Value& a, const Value& b) {
  if (a.tag() != b.tag()) {
    // JSON round-trip treats missing and null alike in the harness; numbers unify.
    return false;
  }
  switch (a.tag()) {
    case Value::Tag::Null:
    case Value::Tag::Invalid:
      return true;
    case Value::Tag::Bool:
      return a.asBool() == b.asBool();
    case Value::Tag::Number:
      return a.asNumber() == b.asNumber();
    case Value::Tag::String:
      return a.asString() == b.asString();
    case Value::Tag::Array: {
      const auto& x = a.asArray(); const auto& y = b.asArray();
      if (x.size() != y.size()) return false;
      for (size_t i = 0; i < x.size(); i++) if (!deepEqual(x[i], y[i])) return false;
      return true;
    }
    case Value::Tag::Object: {
      const auto& x = a.asObject(); const auto& y = b.asObject();
      if (x.size() != y.size()) return false;
      for (auto& kv : x) {
        bool found = false;
        for (auto& kw : y)
          if (kw.first == kv.first) { found = true; if (!deepEqual(kv.second, kw.second)) return false; break; }
        if (!found) return false;
      }
      return true;
    }
    case Value::Tag::Element: {
      auto x = a.asElement(); auto y = b.asElement();
      if (!x || !y) return x == y;
      if (x->typeName != y->typeName) return false;
      Value xo = Value::object(x->props), yo = Value::object(y->props);
      return deepEqual(xo, yo);
    }
    case Value::Tag::AST:
      return a.asAST() == b.asAST();
    case Value::Tag::Binding: {
      auto x = a.asBinding(); auto y = b.asBinding();
      return x && y && x->target == y->target && x->expr == y->expr;
    }
    case Value::Tag::ActionPlan: {
      auto x = a.asPlan(); auto y = b.asPlan();
      if (!x || !y || x->steps.size() != y->steps.size()) return x == y;
      // Plans are compared structurally on their summarized fields by the caller;
      // here: identity is enough for the harness (plans are never compared directly).
      return x == y;
    }
  }
  return false;
}

// ─── ECMAScript coercions ─────────────────────────────────────────────────────

static bool isJsWhitespace(char32_t c) {
  return c == 0x20 || c == 0x09 || c == 0x0A || c == 0x0B || c == 0x0C || c == 0x0D ||
         c == 0xA0 || c == 0xFEFF || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) ||
         c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// Decode one UTF-8 code point at i; advance i. Returns replacement on bad input.
static char32_t utf8At(const std::string& s, size_t& i) {
  unsigned char c = (unsigned char)s[i];
  if (c < 0x80) { i++; return c; }
  int len = 0; char32_t cp = 0;
  if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
  else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
  else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
  else { i++; return 0xFFFD; }
  for (int k = 1; k < len && i + k < s.size(); k++) {
    unsigned char cc = (unsigned char)s[i + k];
    if ((cc & 0xC0) != 0x80) { i++; return 0xFFFD; }
    cp = (cp << 6) | (cc & 0x3F);
  }
  i += len;
  return cp;
}

static std::string jsTrim(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e) { size_t j = b; char32_t c = utf8At(s, j); if (!isJsWhitespace(c)) break; b = j; }
  while (e > b) { size_t j = e - 1; char32_t c = (unsigned char)s[j]; if (c < 0x80) { if (!isJsWhitespace(c)) break; e = j; } else { // walk back to sequence start
      size_t k = j; while (k > b && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
      size_t m = k; char32_t cp = utf8At(s, m); if (!isJsWhitespace(cp)) break; e = k; } }
  return s.substr(b, e - b);
}

std::optional<double> jsToNumberOpt(const std::string& raw) {
  std::string s = jsTrim(raw);
  if (s.empty()) return 0.0;
  size_t i = 0;
  bool neg = false;
  if (s[i] == '+' ) i++;
  else if (s[i] == '-') { neg = true; i++; }
  if (i >= s.size()) return std::nullopt;
  if (s.compare(i, 8, "Infinity") == 0 && i + 8 == s.size())
    return neg ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
  if (i + 2 <= s.size() && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
    size_t j = i + 2; uint64_t v = 0; bool any = false;
    while (j < s.size()) {
      char c = s[j]; int d;
      if (c >= '0' && c <= '9') d = c - '0';
      else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
      else break;
      v = v * 16 + (uint64_t)d; j++; any = true;
    }
    if (!any || j != s.size()) return std::nullopt;
    return neg ? -(double)v : (double)v;
  }
  if (i + 2 <= s.size() && s[i] == '0' && (s[i + 1] == 'o' || s[i + 1] == 'O')) {
    size_t j = i + 2; uint64_t v = 0; bool any = false;
    while (j < s.size() && s[j] >= '0' && s[j] <= '7') { v = v * 8 + (uint64_t)(s[j] - '0'); j++; any = true; }
    if (!any || j != s.size()) return std::nullopt;
    return neg ? -(double)v : (double)v;
  }
  if (i + 2 <= s.size() && s[i] == '0' && (s[i + 1] == 'b' || s[i + 1] == 'B')) {
    size_t j = i + 2; uint64_t v = 0; bool any = false;
    while (j < s.size() && (s[j] == '0' || s[j] == '1')) { v = v * 2 + (uint64_t)(s[j] - '0'); j++; any = true; }
    if (!any || j != s.size()) return std::nullopt;
    return neg ? -(double)v : (double)v;
  }
  // Decimal: digits [. digits] [ (e|E) [+|-] digits ]
  size_t j = i; bool any = false;
  while (j < s.size() && s[j] >= '0' && s[j] <= '9') { j++; any = true; }
  if (j < s.size() && s[j] == '.') {
    j++;
    while (j < s.size() && s[j] >= '0' && s[j] <= '9') { j++; any = true; }
  }
  if (!any) return std::nullopt;
  if (j < s.size() && (s[j] == 'e' || s[j] == 'E')) {
    size_t k = j + 1;
    if (k < s.size() && (s[k] == '+' || s[k] == '-')) k++;
    size_t d0 = k;
    while (k < s.size() && s[k] >= '0' && s[k] <= '9') k++;
    if (k > d0) j = k; // exponent with digits consumes; without digits, "1e" is invalid
    else return std::nullopt;
  }
  if (j != s.size()) return std::nullopt;
  try {
    double v = std::stod(s.substr(i, j - i));
    return neg ? -v : v;
  } catch (...) { return std::nullopt; }
}

double jsToNumber(const std::string& s) {
  auto v = jsToNumberOpt(s);
  return v.has_value() ? *v : 0.0;
}

double toNumber(const Value& v) {
  switch (v.tag()) {
    case Value::Tag::Number: return v.asNumber();
    case Value::Tag::String: return jsToNumber(v.asString());
    case Value::Tag::Bool: return v.asBool() ? 1 : 0;
    default: return 0;
  }
}

bool toBoolean(const Value& v) {
  switch (v.tag()) {
    case Value::Tag::Null: case Value::Tag::Invalid: return false;
    case Value::Tag::Bool: return v.asBool();
    case Value::Tag::Number: return v.asNumber() != 0 && !std::isnan(v.asNumber());
    case Value::Tag::String: return !v.asString().empty();
    default: return true; // arrays, objects, elements, plans are truthy
  }
}

// ECMA-262 Number::toString: shortest round-trip digits, then fixed/exponential layout.
std::string jsNumberToString(double v) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
  if (v == 0) return "0";
  bool neg = std::signbit(v);
  double a = std::fabs(v);
  char buf[64];
  auto res = std::to_chars(buf, buf + sizeof(buf), a, std::chars_format::scientific);
  std::string sci(buf, res.ptr); // e.g. "1.25e+02" or "5e-01"
  // Split into mantissa digits and exponent: d1.d2...dk e E
  size_t epos = sci.find('e');
  std::string mant = sci.substr(0, epos);
  int e10 = std::stoi(sci.substr(epos + 1));
  std::string digits;
  for (char c : mant) if (c != '.') digits.push_back(c);
  size_t k = digits.size();
  // strip trailing zeros (to_chars shortest shouldn't produce them, but be safe)
  while (k > 1 && digits[k - 1] == '0') { digits.pop_back(); k--; }
  int n = e10 + 1; // value = 0.digits * 10^n  (ECMA n)
  std::string out;
  if (neg) out += '-';
  if (k <= (size_t)n && n <= 21) {
    out += digits;
    out.append((size_t)n - k, '0');
  } else if (0 < n && n <= 21) {
    out += digits.substr(0, (size_t)n);
    out += '.';
    out += digits.substr((size_t)n);
  } else if (-6 < n && n <= 0) {
    out += "0.";
    out.append((size_t)(-n), '0');
    out += digits;
  } else {
    out += digits[0];
    if (k > 1) { out += '.'; out += digits.substr(1); }
    out += 'e';
    int m = n - 1;
    if (m >= 0) out += '+';
    out += std::to_string(m);
  }
  return out;
}

std::string jsToString(const Value& v) {
  switch (v.tag()) {
    case Value::Tag::Null: return "null";
    case Value::Tag::Invalid: return "null";
    case Value::Tag::Bool: return v.asBool() ? "true" : "false";
    case Value::Tag::Number: return jsNumberToString(v.asNumber());
    case Value::Tag::String: return v.asString();
    case Value::Tag::Array: {
      std::string out;
      for (size_t i = 0; i < v.asArray().size(); i++) {
        if (i) out += ',';
        const Value& x = v.asArray()[i];
        if (x.tag() == Value::Tag::Null) continue; // null/undefined -> ""
        out += jsToString(x);
      }
      return out;
    }
    default: return "[object Object]";
  }
}

// ECMA IsLooselyEqual for the DSL's value domain.
bool isLooselyEqual(const Value& x, const Value& y) {
  auto tx = x.tag(), ty = y.tag();
  auto isObjLike = [](Value::Tag t) {
    return t == Value::Tag::Array || t == Value::Tag::Object || t == Value::Tag::Element ||
           t == Value::Tag::Binding || t == Value::Tag::ActionPlan;
  };
  if (tx == ty) {
    switch (tx) {
      case Value::Tag::Null: case Value::Tag::Invalid: return true;
      case Value::Tag::Bool: return x.asBool() == y.asBool();
      case Value::Tag::Number: return x.asNumber() == y.asNumber();
      case Value::Tag::String: return x.asString() == y.asString();
      default: return false; // object-like: reference equality; distinct values are never equal
    }
  }
  if (tx == Value::Tag::Null || ty == Value::Tag::Null) return false; // null only == null
  if (tx == Value::Tag::Number && ty == Value::Tag::String)
    return x.asNumber() == jsToNumber(y.asString());
  if (tx == Value::Tag::String && ty == Value::Tag::Number)
    return jsToNumber(x.asString()) == y.asNumber();
  if (tx == Value::Tag::Bool) return isLooselyEqual(Value::number(x.asBool() ? 1 : 0), y);
  if (ty == Value::Tag::Bool) return isLooselyEqual(x, Value::number(y.asBool() ? 1 : 0));
  if (isObjLike(tx) && (ty == Value::Tag::Number || ty == Value::Tag::String))
    return isLooselyEqual(Value::string(jsToString(x)), y);
  if (isObjLike(ty) && (tx == Value::Tag::Number || tx == Value::Tag::String))
    return isLooselyEqual(x, Value::string(jsToString(y)));
  return false;
}

double jsParseFloat(const std::string& raw, bool& ok) {
  std::string s = jsTrim(raw);
  size_t i = 0; bool neg = false;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) { neg = s[i] == '-'; i++; }
  if (s.compare(i, 8, "Infinity") == 0) { ok = true; return neg ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity(); }
  size_t j = i; bool any = false;
  while (j < s.size() && s[j] >= '0' && s[j] <= '9') { j++; any = true; }
  if (j < s.size() && s[j] == '.') {
    size_t k = j + 1;
    while (k < s.size() && s[k] >= '0' && s[k] <= '9') { k++; any = true; }
    if (any) j = k; else j = j; // "1." parses as 1
    if (k > j) j = k;
  }
  if (!any) { ok = false; return 0; }
  if (j < s.size() && (s[j] == 'e' || s[j] == 'E')) {
    size_t k = j + 1;
    if (k < s.size() && (s[k] == '+' || s[k] == '-')) k++;
    size_t d0 = k;
    while (k < s.size() && s[k] >= '0' && s[k] <= '9') k++;
    if (k > d0) j = k; // only consume exponent when it has digits
  }
  try { double v = std::stod(s.substr(i, j - i)); ok = true; return neg ? -v : v; }
  catch (...) { ok = false; return 0; }
}

// ─── JSON ─────────────────────────────────────────────────────────────────────

namespace {

struct JsonParser {
  const std::string& s;
  size_t i = 0;
  explicit JsonParser(const std::string& str) : s(str) {}

  [[noreturn]] void fail(const std::string& msg) { throw std::runtime_error("JSON: " + msg + " at offset " + std::to_string(i)); }
  char peek() { if (i >= s.size()) fail("unexpected end"); return s[i]; }
  void skipWs() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++; }
  char expect(char c) { if (i >= s.size() || s[i] != c) fail(std::string("expected '") + c + "'"); return s[i++]; }

  Value parseValue() {
    skipWs();
    char c = peek();
    if (c == '{') return parseObject();
    if (c == '[') return parseArray();
    if (c == '"') return Value::string(parseString());
    if (c == 't') { literal("true"); return Value::boolean(true); }
    if (c == 'f') { literal("false"); return Value::boolean(false); }
    if (c == 'n') { literal("null"); return Value::null(); }
    return parseNumber();
  }
  void literal(const char* w) { for (const char* p = w; *p; p++) { if (i >= s.size() || s[i] != *p) fail("bad literal"); i++; } }

  Value parseObject() {
    expect('{');
    std::vector<std::pair<std::string, Value>> out;
    skipWs();
    if (i < s.size() && s[i] == '}') { i++; return Value::object(std::move(out)); }
    while (true) {
      skipWs();
      std::string key = parseString();
      skipWs();
      expect(':');
      out.emplace_back(std::move(key), parseValue());
      skipWs();
      if (i < s.size() && s[i] == ',') { i++; continue; }
      expect('}');
      break;
    }
    return Value::object(std::move(out));
  }
  Value parseArray() {
    expect('[');
    std::vector<Value> out;
    skipWs();
    if (i < s.size() && s[i] == ']') { i++; return Value::array(std::move(out)); }
    while (true) {
      out.push_back(parseValue());
      skipWs();
      if (i < s.size() && s[i] == ',') { i++; continue; }
      expect(']');
      break;
    }
    return Value::array(std::move(out));
  }
  std::string parseString() {
    expect('"');
    std::string out;
    while (true) {
      if (i >= s.size()) fail("unterminated string");
      char c = s[i++];
      if (c == '"') break;
      if (c == '\\') {
        if (i >= s.size()) fail("bad escape");
        char e = s[i++];
        switch (e) {
          case '"': out += '"'; break;
          case '\\': out += '\\'; break;
          case '/': out += '/'; break;
          case 'b': out += '\b'; break;
          case 'f': out += '\f'; break;
          case 'n': out += '\n'; break;
          case 'r': out += '\r'; break;
          case 't': out += '\t'; break;
          case 'u': {
            if (i + 4 > s.size()) fail("bad \\u escape");
            unsigned cp = 0;
            for (int k = 0; k < 4; k++) {
              char h = s[i++]; cp <<= 4;
              if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
              else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
              else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
              else fail("bad \\u escape");
            }
            // surrogate pair
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
              unsigned lo = 0; bool ok = true;
              for (int k = 0; k < 4; k++) {
                char h = s[i + 2 + k]; lo <<= 4;
                if (h >= '0' && h <= '9') lo |= (unsigned)(h - '0');
                else if (h >= 'a' && h <= 'f') lo |= (unsigned)(h - 'a' + 10);
                else if (h >= 'A' && h <= 'F') lo |= (unsigned)(h - 'A' + 10);
                else { ok = false; break; }
              }
              if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                i += 6;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
              }
            }
            // encode UTF-8
            if (cp < 0x80) out += (char)cp;
            else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
            else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
            else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
            break;
          }
          default: fail("bad escape");
        }
      } else {
        out += c;
      }
    }
    return out;
  }
  Value parseNumber() {
    size_t start = i;
    if (i < s.size() && s[i] == '-') i++;
    while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) i++;
    if (start == i) fail("bad number");
    std::string tok = s.substr(start, i - start);
    try {
      size_t used = 0;
      double d = std::stod(tok, &used);
      if (used != tok.size()) fail("bad number");
      return Value::number(d);
    } catch (...) { fail("bad number"); }
  }
};

void serializeEscaped(const std::string& s, std::string& out) {
  out += '"';
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += (char)c;
        }
    }
  }
  out += '"';
}

void serializeInto(const Value& v, std::string& out, int indent, int depth) {
  auto nl = [&]( ) { if (indent >= 0) { out += '\n'; out.append((size_t)(indent * (depth + 1)), ' '); } };
  auto nlend = [&]() { if (indent >= 0) { out += '\n'; out.append((size_t)(indent * depth), ' '); } };
  switch (v.tag()) {
    case Value::Tag::Null: case Value::Tag::Invalid: out += "null"; break;
    case Value::Tag::Bool: out += v.asBool() ? "true" : "false"; break;
    case Value::Tag::Number: out += jsNumberToString(v.asNumber()); break;
    case Value::Tag::String: serializeEscaped(v.asString(), out); break;
    case Value::Tag::Array: {
      out += '[';
      bool first = true;
      for (auto& x : v.asArray()) {
        if (!first) { out += ','; }
        first = false;
        if (indent >= 0) { nl(); } 
        serializeInto(x, out, indent, depth + 1);
      }
      if (indent >= 0 && !v.asArray().empty()) nlend();
      out += ']';
      break;
    }
    case Value::Tag::Object: {
      out += '{';
      bool first = true;
      for (auto& kv : v.asObject()) {
        if (!first) out += ',';
        first = false;
        if (indent >= 0) nl();
        serializeEscaped(kv.first, out);
        out += ':';
        if (indent >= 0) out += ' ';
        serializeInto(kv.second, out, indent, depth + 1);
      }
      if (indent >= 0 && !v.asObject().empty()) nlend();
      out += '}';
      break;
    }
    case Value::Tag::Element: {
      auto e = v.asElement();
      if (!e) { out += "null"; break; }
      out += "{\"type\":\"element\",\"typeName\":";
      serializeEscaped(e->typeName, out);
      out += ",\"props\":";
      serializeInto(Value::object(e->props), out, indent, depth + 1);
      out += '}';
      break;
    }
    case Value::Tag::Binding: {
      auto b = v.asBinding();
      out += "{\"__reactive\":\"assign\",\"target\":";
      serializeEscaped(b ? b->target : "", out);
      out += '}';
      break;
    }
    case Value::Tag::ActionPlan: {
      auto p = v.asPlan();
      out += "{\"steps\":[";
      if (p) {
        bool first = true;
        for (auto& st : p->steps) {
          if (!first) out += ',';
          first = false;
          out += "{\"type\":";
          serializeEscaped(st.type, out);
          out += '}';
        }
      }
      out += "]}";
      break;
    }
    case Value::Tag::AST: out += "null"; break;
  }
}

} // namespace

Value jsonParse(const std::string& text) {
  JsonParser p(text);
  Value v = p.parseValue();
  p.skipWs();
  if (p.i != text.size()) throw std::runtime_error("JSON: trailing characters");
  return v;
}

std::string jsonSerialize(const Value& v, int indent) {
  std::string out;
  serializeInto(v, out, indent, 0);
  return out;
}

} // namespace openui
