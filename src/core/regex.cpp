// openui_lang — regex.cpp
// Backtracking matcher for `pattern` rules: literals, `.`, escapes (\d \w \s ...),
// character classes with ranges and negation, `^`/`$` anchors, groups, alternation and
// the *, +, ?, {n}, {n,}, {n,m} quantifiers.
#include "regex.hpp"

#include <functional>
#include <utility>

namespace openui {

namespace {

using NodePtr = std::shared_ptr<detail::RegexNode>;
using Kind = detail::RegexNode::Kind;


bool inRanges(char c, const std::vector<std::pair<char, char>>& ranges) {
  for (const auto& r : ranges)
    if (c >= r.first && c <= r.second) return true;
  return false;
}

bool addEscapeClass(char e, std::vector<std::pair<char, char>>& ranges, bool& negate) {
  switch (e) {
    case 'd': ranges.emplace_back('0', '9'); return true;
    case 'D': ranges.emplace_back('0', '9'); negate = !negate; return true;
    case 'w':
      ranges.emplace_back('a', 'z');
      ranges.emplace_back('A', 'Z');
      ranges.emplace_back('0', '9');
      ranges.emplace_back('_', '_');
      return true;
    case 'W':
      ranges.emplace_back('a', 'z');
      ranges.emplace_back('A', 'Z');
      ranges.emplace_back('0', '9');
      ranges.emplace_back('_', '_');
      negate = !negate;
      return true;
    case 's':
      ranges.emplace_back('\t', '\t');
      ranges.emplace_back('\n', '\n');
      ranges.emplace_back('\r', '\r');
      ranges.emplace_back(' ', ' ');
      ranges.emplace_back('\f', '\f');
      ranges.emplace_back('\v', '\v');
      return true;
    case 'S':
      ranges.emplace_back('\t', '\t');
      ranges.emplace_back('\n', '\n');
      ranges.emplace_back('\r', '\r');
      ranges.emplace_back(' ', ' ');
      ranges.emplace_back('\f', '\f');
      ranges.emplace_back('\v', '\v');
      negate = !negate;
      return true;
    default: return false;
  }
}

char escapedChar(char e) {
  switch (e) {
    case 'n': return '\n';
    case 't': return '\t';
    case 'r': return '\r';
    case 'f': return '\f';
    case 'v': return '\v';
    case '0': return '\0';
    default: return e;
  }
}

class Parser {
public:
  explicit Parser(const std::string& pattern) : s_(pattern) {}
  bool ok() const { return ok_; }

  std::vector<NodePtr> parse() {
    std::vector<NodePtr> out = parseAlt();
    if (pos_ != s_.size()) ok_ = false;
    return out;
  }

private:
  std::vector<NodePtr> parseAlt() {
    std::vector<std::vector<NodePtr>> options;
    options.push_back(parseSeq());
    while (pos_ < s_.size() && s_[pos_] == '|') {
      pos_++;
      options.push_back(parseSeq());
    }
    if (options.size() == 1) return options.front();
    auto node = std::make_shared<detail::RegexNode>();
    node->kind = Kind::Alt;
    for (auto& option : options) {
      auto group = std::make_shared<detail::RegexNode>();
      group->kind = Kind::Group;
      group->body = std::move(option);
      node->body.push_back(group);
    }
    return {node};
  }

  std::vector<NodePtr> parseSeq() {
    std::vector<NodePtr> out;
    while (pos_ < s_.size() && s_[pos_] != '|' && s_[pos_] != ')') {
      NodePtr atom = parseAtom();
      if (!ok_) return out;
      if (!atom) return out;
      out.push_back(parseQuant(std::move(atom)));
    }
    return out;
  }

  NodePtr parseQuant(NodePtr atom) {
    if (pos_ >= s_.size()) return atom;
    int min = 0, max = -1;
    const char c = s_[pos_];
    if (c == '*') {
      min = 0;
      max = -1;
      pos_++;
    } else if (c == '+') {
      min = 1;
      max = -1;
      pos_++;
    } else if (c == '?') {
      min = 0;
      max = 1;
      pos_++;
    } else if (c == '{') {
      size_t close = s_.find('}', pos_);
      if (close == std::string::npos) return atom;
      const std::string spec = s_.substr(pos_ + 1, close - pos_ - 1);
      int lo = 0, hi = -1;
      size_t comma = spec.find(',');
      try {
        if (comma == std::string::npos) {
          lo = std::stoi(spec);
          hi = lo;
        } else {
          lo = std::stoi(spec.substr(0, comma));
          const std::string rest = spec.substr(comma + 1);
          hi = rest.empty() ? -1 : std::stoi(rest);
        }
      } catch (const std::exception&) {
        return atom;
      }
      min = lo;
      max = hi;
      pos_ = close + 1;
    } else {
      return atom;
    }
    auto node = std::make_shared<detail::RegexNode>();
    node->kind = Kind::Repeat;
    node->child = std::move(atom);
    node->min = min;
    node->max = max;
    return node;
  }

  NodePtr parseAtom() {
    if (pos_ >= s_.size()) return nullptr;
    const char c = s_[pos_];
    auto node = std::make_shared<detail::RegexNode>();
    if (c == '(') {
      pos_++;
      // Non-capturing groups `(?:...)` are accepted; captures are not needed.
      if (pos_ + 1 < s_.size() && s_[pos_] == '?' && s_[pos_ + 1] == ':') pos_ += 2;
      node->kind = Kind::Group;
      node->body = parseAlt();
      if (pos_ >= s_.size() || s_[pos_] != ')') {
        ok_ = false;
        return node;
      }
      pos_++;
      return node;
    }
    if (c == '[') {
      pos_++;
      node->kind = Kind::Class;
      if (pos_ < s_.size() && s_[pos_] == '^') {
        node->negate = true;
        pos_++;
      }
      bool first = true;
      while (pos_ < s_.size() && (s_[pos_] != ']' || first)) {
        first = false;
        if (s_[pos_] == '\\' && pos_ + 1 < s_.size()) {
          const char e = s_[pos_ + 1];
          bool neg = false;
          std::vector<std::pair<char, char>> extra;
          if (addEscapeClass(e, extra, neg)) {
            for (const auto& r : extra) node->ranges.push_back(r);
            if (neg) node->negate = !node->negate;
            pos_ += 2;
            continue;
          }
          node->ranges.emplace_back(escapedChar(e), escapedChar(e));
          pos_ += 2;
          continue;
        }
        const char lo = s_[pos_];
        if (pos_ + 2 < s_.size() && s_[pos_ + 1] == '-' && s_[pos_ + 2] != ']') {
          node->ranges.emplace_back(lo, s_[pos_ + 2]);
          pos_ += 3;
          continue;
        }
        node->ranges.emplace_back(lo, lo);
        pos_++;
      }
      if (pos_ >= s_.size()) {
        ok_ = false;
        return node;
      }
      pos_++; // ']'
      return node;
    }
    if (c == '.') {
      pos_++;
      node->kind = Kind::Any;
      return node;
    }
    if (c == '^') {
      pos_++;
      node->kind = Kind::AnchorStart;
      return node;
    }
    if (c == '$') {
      pos_++;
      node->kind = Kind::AnchorEnd;
      return node;
    }
    if (c == '\\' && pos_ + 1 < s_.size()) {
      const char e = s_[pos_ + 1];
      bool neg = false;
      std::vector<std::pair<char, char>> ranges;
      if (addEscapeClass(e, ranges, neg)) {
        node->kind = Kind::Class;
        node->ranges = std::move(ranges);
        node->negate = neg;
        pos_ += 2;
        return node;
      }
      node->kind = Kind::Char;
      node->ch = escapedChar(e);
      pos_ += 2;
      return node;
    }
    if (c == '*' || c == '+' || c == '?' || c == ')') {
      ok_ = false;
      return node;
    }
    pos_++;
    node->kind = Kind::Char;
    node->ch = c;
    return node;
  }

  const std::string& s_;
  size_t pos_ = 0;
  bool ok_ = true;
};

bool matchNode(const NodePtr& node, const std::string& s, size_t pos,
               const std::function<bool(size_t)>& k);

bool matchSeq(const std::vector<NodePtr>& seq, size_t index, const std::string& s, size_t pos,
              const std::function<bool(size_t)>& k) {
  if (index == seq.size()) return k(pos);
  return matchNode(seq[index], s, pos, [&](size_t next) {
    return matchSeq(seq, index + 1, s, next, k);
  });
}

bool matchNode(const NodePtr& node, const std::string& s, size_t pos,
               const std::function<bool(size_t)>& k) {
  switch (node->kind) {
    case Kind::Char:
      return pos < s.size() && s[pos] == node->ch && k(pos + 1);
    case Kind::Any:
      return pos < s.size() && s[pos] != '\n' && k(pos + 1);
    case Kind::Class: {
      if (pos >= s.size()) return false;
      const bool inside = inRanges(s[pos], node->ranges);
      return (inside != node->negate) && k(pos + 1);
    }
    case Kind::AnchorStart:
      return pos == 0 && k(pos);
    case Kind::AnchorEnd:
      return pos == s.size() && k(pos);
    case Kind::Group:
      return matchSeq(node->body, 0, s, pos, k);
    case Kind::Alt:
      for (const auto& option : node->body)
        if (matchNode(option, s, pos, k)) return true;
      return false;
    case Kind::Repeat: {
      std::function<bool(size_t, int)> tryMore = [&](size_t p, int count) -> bool {
        if (node->max < 0 || count < node->max) {
          const bool advanced =
              matchNode(node->child, s, p, [&](size_t next) -> bool {
                if (next == p) return false; // an empty iteration would loop forever
                return tryMore(next, count + 1);
              });
          if (advanced) return true;
        }
        if (count >= node->min) return k(p);
        return false;
      };
      return tryMore(pos, 0);
    }
  }
  return false;
}

} // namespace

Regex::Regex(const std::string& pattern) {
  impl_ = std::make_shared<detail::RegexImpl>();
  Parser parser(pattern);
  impl_->root = parser.parse();
  ok_ = parser.ok();
}

bool Regex::test(const std::string& text) const {
  if (!impl_ || !ok_) return true; // an unreadable pattern is skipped, like ECMAScript try/catch
  for (size_t start = 0; start <= text.size(); start++) {
    if (matchSeq(impl_->root, 0, text, start, [](size_t) { return true; })) return true;
  }
  return false;
}

} // namespace openui
