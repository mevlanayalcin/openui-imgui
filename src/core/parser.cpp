// openui_lang — parser.cpp
// Program parsing, entry selection, reference hoisting, streaming, and the edit merge
// (language.md §2, §4, §7).
#include <algorithm>
#include <functional>
#include <set>
#include <string>

#include "internal.hpp"
#include "openui_lang/evaluator.hpp"
#include "openui_lang/parser.hpp"

namespace openui {
namespace {

using detail::MaterializeCtx;
using detail::ValidationIssue;

ParseResult emptyResult(bool incomplete = true) {
  ParseResult result;
  result.root = Value::null();
  result.meta.incomplete = incomplete;
  result.meta.statementCount = 0;
  result.stateDeclarations = Value::object({});
  return result;
}

std::vector<std::string> collectStateRefs(const ASTPtr& node) {
  std::vector<std::string> refs;
  if (!node) return refs;
  std::set<std::string> seen;
  walkAST(*node, [&](const ASTNode& current) {
    if (current.k == NodeKind::StateRef && seen.insert(current.name).second)
      refs.push_back(current.name);
  });
  return refs;
}

std::vector<std::string> collectQueryReads(const std::vector<ASTPtr>& nodes) {
  std::vector<std::string> reads;
  std::set<std::string> seen;
  for (const auto& node : nodes) {
    if (!node) continue;
    walkAST(*node, [&](const ASTNode& current) {
      if (current.k == NodeKind::RuntimeRef && current.refType == "query" &&
          seen.insert(current.name).second)
        reads.push_back(current.name);
    });
  }
  return reads;
}

// Queries that read each other's results, directly or around a loop, can never run first.
std::vector<std::vector<std::string>> findQueryCycles(const std::vector<QueryInfo>& queries) {
  std::map<std::string, int> order;
  for (size_t i = 0; i < queries.size(); i++) order[queries[i].statementId] = (int)i;
  std::map<std::string, std::vector<std::string>> reads;
  for (const auto& q : queries) reads[q.statementId] = q.waitFor;
  std::set<std::string> done;
  std::vector<std::string> path;
  std::vector<std::vector<std::string>> cycles;
  std::function<void(const std::string&)> visit = [&](const std::string& id) {
    path.push_back(id);
    for (const auto& dep : reads[id]) {
      auto at = std::find(path.begin(), path.end(), dep);
      if (at != path.end()) {
        std::vector<std::string> cycle(at, path.end());
        std::sort(cycle.begin(), cycle.end(),
                  [&](const std::string& a, const std::string& b) { return order[a] < order[b]; });
        cycles.push_back(std::move(cycle));
      } else if (reads.count(dep) && !done.count(dep)) {
        visit(dep);
      }
    }
    path.pop_back();
    done.insert(id);
  };
  for (const auto& q : queries)
    if (!done.count(q.statementId)) visit(q.statementId);
  return cycles;
}

// True when every call in the expression is a built-in function such as @Count or @Round.
bool onlyBuiltinFunctions(const ASTNode& node) {
  bool ok = true;
  walkAST(node, [&](const ASTNode& current) {
    if (current.k != NodeKind::Comp) return;
    const auto& table = builtinCallDefs();
    auto it = table.find(current.name);
    if (it == table.end() || it->second.kind != CallDef::Kind::Function) ok = false;
  });
  return ok;
}

// A state default is evaluated once, with the defaults declared above it; query results
// read as null. Library functions and actions only exist in the client, so a default
// calling one is null.
Value stateDefault(const Value& value, const Value& declared) {
  if (isASTNode(value)) {
    if (!onlyBuiltinFunctions(*value.asAST())) return Value::null();
    EvaluationContext ctx;
    ctx.getState = [&declared](const std::string& name) -> Value {
      if (declared.tag() == Value::Tag::Object && declared.hasKey(name)) return declared.get(name);
      return Value::null();
    };
    ctx.resolveRef = [](const std::string&) { return Value::null(); };
    try {
      return evaluate(value.asAST(), ctx);
    } catch (const std::exception&) {
      return Value::null();
    }
  }
  if (value.tag() == Value::Tag::Array) {
    std::vector<Value> out;
    for (const auto& item : value.asArray()) out.push_back(stateDefault(item, declared));
    return Value::array(std::move(out));
  }
  if (value.tag() == Value::Tag::Object) {
    std::vector<std::pair<std::string, Value>> out;
    for (const auto& kv : value.asObject())
      out.emplace_back(kv.first, stateDefault(kv.second, declared));
    return Value::object(std::move(out));
  }
  return value;
}

Statement classifyStatement(const RawStmt& raw, const ASTPtr& expr) {
  Statement stmt;
  stmt.id = raw.id;
  stmt.expr = expr;
  if (expr->k == NodeKind::Comp && expr->name == "Query") {
    stmt.kind = Statement::Kind::Query;
  } else if (expr->k == NodeKind::Comp && expr->name == "Mutation") {
    stmt.kind = Statement::Kind::Mutation;
  } else if (raw.idType == TokenType::StateVar) {
    stmt.kind = Statement::Kind::State;
  } else {
    stmt.kind = Statement::Kind::Value;
  }
  return stmt;
}

struct PartialRef {
  std::string name;
  std::set<std::string> statementIds;
};

struct ExtractedStatements {
  Value stateDeclarations = Value::object({});
  std::vector<QueryInfo> queryStatements;
  std::vector<MutationInfo> mutationStatements;
};

ExtractedStatements extractStatements(const std::vector<Statement>& stmts, MaterializeCtx& ctx,
                                      const PartialRef* partialRef) {
  ExtractedStatements out;

  for (const auto& stmt : stmts) {
    if (stmt.kind == Statement::Kind::State) {
      Value materialized = detail::materializeValue(stmt.expr, ctx);
      out.stateDeclarations.set(stmt.id, stateDefault(materialized, out.stateDeclarations));
      continue;
    }
    if (stmt.kind == Statement::Kind::Query) {
      std::vector<ASTPtr> args;
      const std::string prev = ctx.currentStatementId;
      const bool had = ctx.hasCurrentStatementId;
      ctx.currentStatementId = stmt.id;
      ctx.hasCurrentStatementId = true;
      for (const auto& arg : stmt.expr->args) args.push_back(detail::materializeExpr(arg, ctx));
      ctx.currentStatementId = prev;
      ctx.hasCurrentStatementId = had;
      QueryInfo info;
      info.statementId = stmt.id;
      if (args.size() > 0) info.toolAST = args[0];
      if (args.size() > 1) info.argsAST = args[1];
      if (args.size() > 2) info.defaultsAST = args[2];
      if (args.size() > 3) info.refreshAST = args[3];
      info.deps = collectStateRefs(info.argsAST);
      info.waitFor = collectQueryReads({info.toolAST, info.argsAST});
      out.queryStatements.push_back(std::move(info));
      continue;
    }
    if (stmt.kind == Statement::Kind::Mutation) {
      std::vector<ASTPtr> args;
      const std::string prev = ctx.currentStatementId;
      const bool had = ctx.hasCurrentStatementId;
      ctx.currentStatementId = stmt.id;
      ctx.hasCurrentStatementId = true;
      for (const auto& arg : stmt.expr->args) args.push_back(detail::materializeExpr(arg, ctx));
      ctx.currentStatementId = prev;
      ctx.hasCurrentStatementId = had;
      MutationInfo info;
      info.statementId = stmt.id;
      if (args.size() > 0) info.toolAST = args[0];
      if (args.size() > 1) info.argsAST = args[1];
      out.mutationStatements.push_back(std::move(info));
      continue;
    }
  }

  for (const auto& cycle : findQueryCycles(out.queryStatements)) {
    const std::string prev = ctx.currentStatementId;
    const bool had = ctx.hasCurrentStatementId;
    if (!cycle.empty()) {
      ctx.currentStatementId = cycle.front();
      ctx.hasCurrentStatementId = true;
    }
    ValidationIssue issue;
    issue.code = "query-cycle";
    issue.cycle = cycle;
    detail::pushValidationIssue(ctx, "Query", "", issue);
    ctx.currentStatementId = prev;
    ctx.hasCurrentStatementId = had;
  }

  // Auto-declare: any $variable read but not declared gets the default null.
  for (const auto& stmt : stmts) {
    std::vector<ASTPtr> nodes;
    if (stmt.kind == Statement::Kind::State) {
      nodes.push_back(stmt.expr);
    } else if (stmt.kind == Statement::Kind::Value) {
      nodes.push_back(stmt.expr);
    } else {
      nodes = stmt.expr->args;
    }
    for (const auto& node : nodes) {
      for (const auto& dep : collectStateRefs(node)) {
        if (partialRef && dep == partialRef->name && partialRef->statementIds.count(stmt.id))
          continue;
        if (!out.stateDeclarations.hasKey(dep)) out.stateDeclarations.set(dep, Value::null());
      }
    }
  }

  return out;
}

const char* kRootStatementId = "root";

struct Entry {
  std::string id;
  bool fallback = false;
};

// Entry: `root`, else the first value statement whose value calls the root component.
bool pickEntry(const OrderedMap<Statement>& stmtMap, const std::string& rootName, Entry& out) {
  if (stmtMap.has(kRootStatementId)) {
    out.id = kRootStatementId;
    out.fallback = false;
    return true;
  }
  for (const auto& kv : stmtMap.items) {
    const Statement& stmt = kv.second;
    if (stmt.kind != Statement::Kind::Value) continue;
    if (detail::isComponentCall(stmt.expr.get()) && stmt.expr->name == rootName) {
      out.id = stmt.id;
      out.fallback = true;
      return true;
    }
  }
  return false;
}

// Follow refs to the entry's value; a component call that did not render was dropped.
bool resolvesToComponentCall(const ASTPtr& node, const std::map<std::string, ASTPtr>& syms) {
  ASTPtr current = node;
  std::set<std::string> seen;
  while (current && current->k == NodeKind::Ref && !seen.count(current->name)) {
    seen.insert(current->name);
    auto it = syms.find(current->name);
    if (it == syms.end()) return false;
    current = it->second;
  }
  return detail::isComponentCall(current.get());
}

bool containsComponent(const ASTNode& node) {
  bool found = false;
  walkAST(node, [&](const ASTNode& current) {
    if (detail::isComponentCall(&current)) found = true;
  });
  return found;
}

void stampComponentIds(ASTNode& node, const std::string& id, const ASTNode* self, int& counter,
                       bool& first) {
  if (detail::isComponentCall(&node)) {
    if (self == &node) node.componentId = id;
    else node.componentId = id + "." + std::to_string(counter++);
    first = false;
  }
  switch (node.k) {
    case NodeKind::Comp:
      for (const auto& a : node.args)
        if (a) stampComponentIds(*a, id, self, counter, first);
      for (const auto& kv : node.mappedProps)
        if (kv.second) stampComponentIds(*kv.second, id, self, counter, first);
      break;
    case NodeKind::Arr:
      for (const auto& a : node.args)
        if (a) stampComponentIds(*a, id, self, counter, first);
      break;
    case NodeKind::Obj:
      for (const auto& kv : node.entries)
        if (kv.second) stampComponentIds(*kv.second, id, self, counter, first);
      break;
    case NodeKind::BinOp:
      if (node.a) stampComponentIds(*node.a, id, self, counter, first);
      if (node.b) stampComponentIds(*node.b, id, self, counter, first);
      break;
    case NodeKind::UnaryOp:
      if (node.a) stampComponentIds(*node.a, id, self, counter, first);
      break;
    case NodeKind::Ternary:
      if (node.a) stampComponentIds(*node.a, id, self, counter, first);
      if (node.b) stampComponentIds(*node.b, id, self, counter, first);
      if (node.c) stampComponentIds(*node.c, id, self, counter, first);
      break;
    case NodeKind::Member:
      if (node.a) stampComponentIds(*node.a, id, self, counter, first);
      break;
    case NodeKind::Index:
      if (node.a) stampComponentIds(*node.a, id, self, counter, first);
      if (node.b) stampComponentIds(*node.b, id, self, counter, first);
      break;
    case NodeKind::Assign:
      if (node.a) stampComponentIds(*node.a, id, self, counter, first);
      break;
    default:
      break;
  }
}

ParseResult buildResult(const OrderedMap<Statement>& stmtMap, const std::vector<Statement>& typedStmts,
                        bool wasIncomplete, int stmtCount, const ParamMap& cat,
                        const std::string& rootName, const PartialRef* partialRef) {
  Entry entry;
  const bool hasEntry = pickEntry(stmtMap, rootName, entry);

  std::map<std::string, ASTPtr> syms;
  for (const auto& kv : stmtMap.items) {
    const Statement& stmt = kv.second;
    syms[stmt.id] = stmt.expr;
    int counter = 0;
    bool first = true;
    if (stmt.expr) stampComponentIds(*stmt.expr, stmt.id, stmt.expr.get(), counter, first);
  }

  MaterializeCtx ctx;
  ctx.syms = syms;
  ctx.cat = &cat;
  ctx.partial = wasIncomplete;
  if (hasEntry) {
    ctx.currentStatementId = entry.id;
    ctx.hasCurrentStatementId = true;
  }
  for (const auto& kv : stmtMap.items) {
    const Statement& stmt = kv.second;
    if (hasEntry && stmt.id == entry.id) continue;
    if (stmt.kind == Statement::Kind::State || stmt.kind == Statement::Kind::Query ||
        stmt.kind == Statement::Kind::Mutation)
      continue;
    ctx.unreached.insert(stmt.id);
  }

  Value root = Value::null();
  ASTPtr rootExpression;
  if (hasEntry) {
    auto it = syms.find(entry.id);
    if (it != syms.end()) {
      Value materialized = detail::materializeValue(it->second, ctx);
      if (materialized.tag() == Value::Tag::Element) {
        auto el = std::make_shared<ElementNode>(*materialized.asElement());
        el->statementId = entry.id;
        root = Value::element(el);
      } else if (isASTNode(materialized) && containsComponent(*materialized.asAST())) {
        rootExpression = materialized.asAST();
      }
    }
  }

  ExtractedStatements extracted = extractStatements(typedStmts, ctx, partialRef);

  ctx.currentStatementId = hasEntry ? entry.id : std::string();
  ctx.hasCurrentStatementId = hasEntry;
  const std::string component = rootName;
  if (!hasEntry) {
    ValidationIssue issue;
    issue.code = "no-root";
    issue.reason = "missing";
    detail::pushValidationIssue(ctx, component, "", issue);
  } else {
    const auto it = syms.find(entry.id);
    const bool notComponent =
        root.isNull() && !rootExpression &&
        !resolvesToComponentCall(it == syms.end() ? nullptr : it->second, syms);
    if (notComponent) {
      ValidationIssue issue;
      issue.code = "no-root";
      issue.reason = "not-component";
      detail::pushValidationIssue(ctx, component, "", issue);
    } else if (entry.fallback) {
      ValidationIssue issue;
      issue.code = "no-root";
      issue.reason = root.isNull() ? "missing" : "fallback";
      detail::pushValidationIssue(ctx, component, "", issue);
    }
  }

  ParseResult result;
  result.root = root;
  result.rootExpression = rootExpression;
  result.meta.incomplete = wasIncomplete;
  result.meta.unresolved = ctx.unres;
  if (hasEntry)
    for (const auto& name : ctx.unreached) result.meta.orphaned.push_back(name);
  result.meta.statementCount = stmtCount;
  result.meta.errors = ctx.errors;
  result.stateDeclarations = extracted.stateDeclarations;
  result.queryStatements = std::move(extracted.queryStatements);
  result.mutationStatements = std::move(extracted.mutationStatements);
  for (const auto& kv : stmtMap.items) result.statements.emplace_back(kv.first, kv.second.expr);
  return result;
}

} // namespace

ParseResult parseProgram(const std::string& input, const ParamMap& cat,
                         const std::string& rootName) {
  const std::string trimmed = preprocess(input);
  if (trimmed.empty()) return emptyResult();

  AutoCloseResult closed = autoClose(trimmed);
  const std::vector<RawStmt> stmts = splitStatements(tokenize(closed.text));
  if (stmts.empty()) return emptyResult(closed.wasIncomplete);

  OrderedMap<Statement> stmtMap;
  for (const auto& raw : stmts) {
    ASTPtr expr = parseExpression(raw.tokens);
    stmtMap.set(raw.id, classifyStatement(raw, expr));
  }
  std::vector<Statement> typedStmts;
  for (const auto& kv : stmtMap.items) typedStmts.push_back(kv.second);
  return buildResult(stmtMap, typedStmts, closed.wasIncomplete, (int)stmtMap.size(), cat, rootName,
                     nullptr);
}

// ─── Streaming ──────────────────────────────────────────────────────────────

StreamingParser::StreamingParser(const ParamMap* cat, std::string rootName)
    : cat_(cat), rootName_(std::move(rootName)) {}

void StreamingParser::reset() {
  buf_.clear();
  cleaned_.clear();
  completedEnd_ = 0;
  completedStmtMap_.clear();
  completedCount_ = 0;
}

std::string StreamingParser::mergePatch(const std::string& patch) const {
  return mergeStatements(buf_, patch);
}

void StreamingParser::refreshCleaned() {
  const std::string next = preprocess(buf_);
  const std::string prefix = cleaned_.substr(0, completedEnd_);
  if (next.compare(0, prefix.size(), prefix) != 0) {
    completedEnd_ = 0;
    completedStmtMap_.clear();
    completedCount_ = 0;
  }
  cleaned_ = next;
}

void StreamingParser::addStmt(const std::string& text) {
  const std::string trimmed = trimText(text);
  if (trimmed.empty()) return;
  for (const auto& raw : splitStatements(tokenize(trimmed))) {
    ASTPtr expr = parseExpression(raw.tokens);
    completedStmtMap_.set(raw.id, classifyStatement(raw, expr));
    completedCount_++;
  }
}

size_t StreamingParser::scanNewCompleted() {
  int depth = 0;
  int ternaryDepth = 0;
  char inStr = 0;
  bool esc = false;
  size_t stmtStart = completedEnd_;
  size_t i = completedEnd_;
  for (; i < cleaned_.size(); i++) {
    const char c = cleaned_[i];
    if (esc) {
      esc = false;
      continue;
    }
    if (c == '\\' && inStr) {
      esc = true;
      continue;
    }
    if (inStr) {
      if (c == inStr) inStr = 0;
      continue;
    }
    if (c == '"' || c == '\'') {
      inStr = c;
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      depth++;
    } else if (c == ')' || c == ']' || c == '}') {
      depth = std::max(0, depth - 1);
    } else if (c == '?' && depth == 0) {
      ternaryDepth++;
    } else if (c == ':' && depth == 0 && ternaryDepth > 0) {
      ternaryDepth--;
    } else if (c == '\n' && depth <= 0 && ternaryDepth <= 0) {
      size_t peek = i + 1;
      while (peek < cleaned_.size() && (cleaned_[peek] == ' ' || cleaned_[peek] == '\t' ||
                                        cleaned_[peek] == '\r' || cleaned_[peek] == '\n'))
        peek++;
      if (peek < cleaned_.size() &&
          (cleaned_[peek] == '?' || (cleaned_[peek] == ':' && ternaryDepth > 0)))
        continue;
      const std::string t = trimText(cleaned_.substr(stmtStart, i - stmtStart));
      if (!t.empty()) addStmt(t);
      stmtStart = i + 1;
      completedEnd_ = i + 1;
    }
  }
  return stmtStart;
}

ParseResult StreamingParser::currentResult(bool complete) {
  refreshCleaned();
  const size_t pendingStart = scanNewCompleted();
  const std::string pendingText = trimText(cleaned_.substr(pendingStart));

  if (pendingText.empty()) {
    if (completedCount_ == 0) return emptyResult();
    std::vector<Statement> typed;
    for (const auto& kv : completedStmtMap_.items) typed.push_back(kv.second);
    return buildResult(completedStmtMap_, typed, false, completedCount_, *cat_, rootName_, nullptr);
  }

  AutoCloseResult closed = autoClose(pendingText);
  const std::vector<RawStmt> stmts = splitStatements(tokenize(closed.text));
  if (stmts.empty()) {
    if (completedCount_ == 0) return emptyResult(closed.wasIncomplete);
    std::vector<Statement> typed;
    for (const auto& kv : completedStmtMap_.items) typed.push_back(kv.second);
    return buildResult(completedStmtMap_, typed, closed.wasIncomplete, completedCount_, *cat_,
                       rootName_, nullptr);
  }

  OrderedMap<Statement> allStmtMap = completedStmtMap_;
  std::set<std::string> pendingIds;
  for (const auto& raw : stmts) {
    if (completedStmtMap_.has(raw.id) && closed.wasIncomplete) continue;
    ASTPtr expr = parseExpression(raw.tokens);
    allStmtMap.set(raw.id, classifyStatement(raw, expr));
    pendingIds.insert(raw.id);
  }

  PartialRef partialRef;
  bool hasPartialRef = false;
  if (!complete) {
    // A `$name` ending the raw text may still be growing (`$d` of `$dishes`): skip it
    // unless the same name already appears in full in the pending text.
    const std::string tail = trailingStateRef(buf_);
    if (!tail.empty() && pendingText.size() > tail.size() &&
        pendingText.compare(pendingText.size() - tail.size(), tail.size(), tail) == 0) {
      const std::string prefix = pendingText.substr(0, pendingText.size() - tail.size());
      if (!containsCompleteRef(prefix, tail)) {
        partialRef.name = tail;
        partialRef.statementIds = pendingIds;
        hasPartialRef = true;
      }
    }
  }

  std::vector<Statement> typed;
  for (const auto& kv : allStmtMap.items) typed.push_back(kv.second);
  return buildResult(allStmtMap, typed, closed.wasIncomplete, completedCount_ + (int)stmts.size(),
                     *cat_, rootName_, hasPartialRef ? &partialRef : nullptr);
}

ParseResult StreamingParser::push(const std::string& chunk, bool complete) {
  buf_ += chunk;
  return currentResult(complete);
}

ParseResult StreamingParser::set(const std::string& fullText, bool complete) {
  if (fullText.size() < buf_.size() || fullText.compare(0, buf_.size(), buf_) != 0) reset();
  const std::string delta = fullText.substr(buf_.size());
  if (!delta.empty()) buf_ += delta;
  return currentResult(complete);
}

ParseResult StreamingParser::getResult(bool complete) { return currentResult(complete); }

ParseResult StreamingParser::finish() { return currentResult(true); }

// ─── Edit merge ─────────────────────────────────────────────────────────────

namespace {

struct ParsedStatement {
  std::string id;
  ASTPtr ast;
  std::string raw;
};

std::vector<ParsedStatement> parseStatementsForMerge(const std::string& input) {
  std::vector<ParsedStatement> out;
  for (const auto& raw : splitStatements(tokenize(input))) {
    ParsedStatement stmt;
    stmt.id = raw.id;
    stmt.ast = parseExpression(raw.tokens);
    const size_t end = raw.hasEnd ? raw.end : input.size();
    stmt.raw = trimEndText(input.substr(raw.start, end > raw.start ? end - raw.start : 0));
    out.push_back(std::move(stmt));
  }
  return out;
}

void collectRefs(const ASTNode& node, std::set<std::string>& out) {
  walkAST(node, [&](const ASTNode& current) {
    if (current.k == NodeKind::Ref || current.k == NodeKind::RuntimeRef) out.insert(current.name);
  });
}

// Remove statements unreachable from `root`; $state declarations are always kept.
void gcUnreachable(std::vector<std::string>& order, std::map<std::string, std::string>& merged,
                   const std::map<std::string, ASTPtr>& asts, const std::string& rootId) {
  auto rootIt = asts.find(rootId);
  if (rootIt == asts.end()) return;

  std::set<std::string> reachable;
  reachable.insert(rootId);
  std::vector<std::string> queue{rootId};
  while (!queue.empty()) {
    const std::string id = queue.back();
    queue.pop_back();
    auto ast = asts.find(id);
    if (ast == asts.end()) continue;
    std::set<std::string> refs;
    collectRefs(*ast->second, refs);
    for (const auto& ref : refs) {
      if (reachable.count(ref) || !asts.count(ref)) continue;
      reachable.insert(ref);
      queue.push_back(ref);
    }
  }
  for (const auto& id : order)
    if (!id.empty() && id[0] == '$') reachable.insert(id);

  for (size_t i = order.size(); i > 0; i--) {
    const std::string& id = order[i - 1];
    if (reachable.count(id)) continue;
    merged.erase(id);
    order.erase(order.begin() + (long)(i - 1));
  }
}

} // namespace

std::string mergeStatements(const std::string& existing, const std::string& patch,
                            const std::string& rootId) {
  const std::vector<ParsedStatement> existingStmts = parseStatementsForMerge(existing);
  const std::vector<ParsedStatement> patchStmts =
      parseStatementsForMerge(stripFences(patch));

  auto joinRaw = [](const std::vector<ParsedStatement>& stmts) {
    std::string out;
    for (size_t i = 0; i < stmts.size(); i++) {
      if (i) out += "\n";
      out += stmts[i].raw;
    }
    return out;
  };

  if (existingStmts.empty()) return joinRaw(patchStmts);
  if (patchStmts.empty()) return existing;

  std::map<std::string, std::string> merged;
  std::map<std::string, ASTPtr> asts;
  std::vector<std::string> order;

  for (const auto& stmt : existingStmts) {
    if (!merged.count(stmt.id)) order.push_back(stmt.id);
    merged[stmt.id] = stmt.raw;
    asts[stmt.id] = stmt.ast;
  }

  for (const auto& stmt : patchStmts) {
    if (stmt.ast && stmt.ast->k == NodeKind::Null) {
      // `name = null` in a patch deletes the statement.
      merged.erase(stmt.id);
      asts.erase(stmt.id);
      auto at = std::find(order.begin(), order.end(), stmt.id);
      if (at != order.end()) order.erase(at);
      continue;
    }
    if (!merged.count(stmt.id)) order.push_back(stmt.id);
    merged[stmt.id] = stmt.raw;
    asts[stmt.id] = stmt.ast;
  }

  gcUnreachable(order, merged, asts, rootId);

  std::string out;
  bool first = true;
  for (const auto& id : order) {
    auto it = merged.find(id);
    if (it == merged.end()) continue;
    if (!first) out += "\n";
    first = false;
    out += it->second;
  }
  return out;
}

} // namespace openui
