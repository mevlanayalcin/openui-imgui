// openui_lang — regex.hpp
// A small backtracking matcher for the subset of regular expressions the spec allows in
// a `pattern` validation rule (language.md §5.4): character classes, quantifiers,
// anchors, groups and alternation, with no flags.
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace openui {
namespace detail {

struct RegexNode {
  enum class Kind { Char, Any, Class, Group, AnchorStart, AnchorEnd, Repeat, Alt } kind = Kind::Char;
  char ch = 0;
  bool negate = false;
  std::vector<std::pair<char, char>> ranges;
  std::shared_ptr<RegexNode> child;
  int min = 0;
  int max = -1; // -1 = unbounded
  std::vector<std::shared_ptr<RegexNode>> body; // Group body / Alt options
};

struct RegexImpl {
  std::vector<std::shared_ptr<RegexNode>> root;
};

} // namespace detail

class Regex {
public:
  explicit Regex(const std::string& pattern);
  // False when the pattern could not be parsed; `test` then reports a match, the way the
  // validator skips a pattern ECMAScript would reject.
  bool ok() const { return ok_; }
  bool test(const std::string& text) const;

private:
  std::shared_ptr<detail::RegexImpl> impl_;
  bool ok_ = false;
};

} // namespace openui
