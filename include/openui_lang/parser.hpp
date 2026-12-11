// openui_lang — parser.hpp
// The AST, the tolerant line-oriented parser, the streaming parser, and the
// edit-merge used by OpenUI Lang 1.0 (language.md §1, §2, §4, §7).
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "openui_lang/lexer.hpp"
#include "openui_lang/schema.hpp"
#include "openui_lang/value.hpp"

namespace openui {

// ─── AST ─────────────────────────────────────────────────────────────────────

enum class NodeKind {
  Comp,      // component / function / action call
  Str,
  Num,
  Bool,
  Null,
  Arr,
  Obj,
  Ref,       // reference to another statement
  Ph,        // placeholder for an unresolved reference
  StateRef,  // $name
  RuntimeRef,// a Query/Mutation statement read from an expression
  BinOp,
  UnaryOp,
  Ternary,
  Member,
  Index,
  Assign,    // $name = expr (two-way binding assignment)
};

struct ASTNode {
  NodeKind k = NodeKind::Null;
  std::string name;    // Comp.name, Ref.n, Ph.n, StateRef.n, RuntimeRef.n, Member.field, Assign.target
  std::string op;      // BinOp / UnaryOp operator
  std::string str;     // Str value
  double num = 0;      // Num value
  bool boolean = false;// Bool value
  std::string refType; // RuntimeRef: "query" | "mutation"

  std::vector<ASTPtr> args;                                // Comp args, Arr elements
  std::vector<std::pair<std::string, ASTPtr>> entries;     // Obj entries
  ASTPtr a, b, c;                                          // left/right, operand, cond/then/else, obj/index, value
  std::vector<std::pair<std::string, ASTPtr>> mappedProps; // Comp: positional args named by schema
  bool fn = false;                                         // Comp written with `@`
  std::string componentId;                                 // Comp: `name` or `name.n`
};

ASTPtr mkNull();
ASTPtr mkNum(double v);
ASTPtr mkStr(std::string v);
ASTPtr mkBool(bool v);
ASTPtr mkRef(std::string n);
ASTPtr mkArr(std::vector<ASTPtr> els);
ASTPtr mkObj(std::vector<std::pair<std::string, ASTPtr>> entries);
ASTPtr mkComp(std::string name, std::vector<ASTPtr> args, bool fn = false);
ASTPtr mkBinOp(std::string op, ASTPtr left, ASTPtr right);
ASTPtr mkUnary(std::string op, ASTPtr operand);
ASTPtr mkTernary(ASTPtr cond, ASTPtr thenV, ASTPtr elseV);
ASTPtr mkMember(ASTPtr obj, std::string field);
ASTPtr mkIndex(ASTPtr obj, ASTPtr index);

bool isASTNode(const Value& v);
bool isRuntimeExpr(const ASTNode& node);
// {n: [1]} -> Obj AST, used when a runtime value has to become an expression.
ASTPtr toLiteralAST(const Value& v);
// A literal AST node's value; false when the node is not a literal.
bool literalValue(const ASTNode& node, Value& out);
void walkAST(const ASTNode& node, const std::function<void(const ASTNode&)>& visit);

// ─── Statements ──────────────────────────────────────────────────────────────

struct RawStmt {
  std::string id;
  TokenType idType = TokenType::Ident;
  std::vector<Token> tokens; // expression tokens
  size_t start = 0;          // source offset of the identifier
  size_t end = 0;            // source offset of the newline (or end of input)
  bool hasEnd = false;
};

struct Statement {
  enum class Kind { Value, State, Query, Mutation };
  Kind kind = Kind::Value;
  std::string id;
  ASTPtr expr;
};

// ─── Parse result ────────────────────────────────────────────────────────────

// The error object of language.md §8.3. Parser errors use source "parser"; the runtime
// adds "runtime", "query" and "mutation".
struct ValidationError {
  std::string source = "parser";
  std::string code;
  std::string component;
  std::string path;
  std::string message;
  std::string statementId;
  bool hasStatementId = false;
  std::string hint;     // signature, or the available names for an unknown name
  std::string toolName; // query and mutation errors
  std::string severity; // "warning" for a non-fatal no-root; empty otherwise
};

struct QueryInfo {
  std::string statementId;
  ASTPtr toolAST;
  ASTPtr argsAST;
  ASTPtr defaultsAST;
  ASTPtr refreshAST;
  std::vector<std::string> deps;    // $variables the args read
  std::vector<std::string> waitFor; // queries whose results the tool name or args read
  bool complete = true;
};

struct MutationInfo {
  std::string statementId;
  ASTPtr toolAST;
  ASTPtr argsAST;
};

struct ParseMeta {
  bool incomplete = true;
  std::vector<std::string> unresolved;
  std::vector<std::string> orphaned;
  int statementCount = 0;
  std::vector<ValidationError> errors;
};

struct ParseResult {
  Value root;         // Element or Null
  ASTPtr rootExpression;
  ParseMeta meta;
  Value stateDeclarations; // ordered object of $name -> default
  std::vector<QueryInfo> queryStatements;
  std::vector<MutationInfo> mutationStatements;
  std::vector<std::pair<std::string, ASTPtr>> statements; // as parsed, in order
};

// ─── Source preparation (§1.2) ──────────────────────────────────────────────

std::string stripFences(const std::string& input);
std::string stripComments(const std::string& input);
std::string preprocess(const std::string& input);

// Implicitly close an unterminated string and unclosed brackets (§4 rule 2).
struct AutoCloseResult {
  std::string text;
  bool wasIncomplete = false;
};
AutoCloseResult autoClose(const std::string& input);

// Split a token stream into `name = expression` statements (§1.4).
std::vector<RawStmt> splitStatements(const std::vector<Token>& tokens);

// Precedence-climbing expression parser (§1.5).
ASTPtr parseExpression(const std::vector<Token>& tokens);

// ─── Programs ───────────────────────────────────────────────────────────────

ParseResult parseProgram(const std::string& input, const ParamMap& cat, const std::string& rootName);

// Merge a patch into an existing program by statement name, then garbage-collect
// statements `root` cannot reach (§7).
std::string mergeStatements(const std::string& existing, const std::string& patch,
                            const std::string& rootId = "root");

// Chunk-at-a-time parser: the result is valid after every chunk, and after
// finish() it equals a batch parse of the joined text (§4).
class StreamingParser {
public:
  StreamingParser(const ParamMap* cat, std::string rootName);
  ParseResult push(const std::string& chunk, bool complete = false);
  ParseResult set(const std::string& fullText, bool complete = false);
  ParseResult getResult(bool complete = false);
  // Ends the stream: the pending tail is closed and becomes completed statements.
  ParseResult finish();
  // Applies a patch to the finished program and returns the merged program text.
  std::string mergePatch(const std::string& patch) const;
  const std::string& text() const { return buf_; }

private:
  ParseResult currentResult(bool complete);
  void refreshCleaned();
  size_t scanNewCompleted();
  void addStmt(const std::string& text);
  void reset();

  const ParamMap* cat_ = nullptr;
  std::string rootName_;
  std::string buf_;     // raw accumulated input
  std::string cleaned_; // preprocessed view of buf_
  size_t completedEnd_ = 0;
  OrderedMap<Statement> completedStmtMap_;
  int completedCount_ = 0;
};

// Whitespace helpers shared by the parser, the streaming parser and the edit merge.
std::string trimText(const std::string& s);
std::string trimEndText(const std::string& s);
// A `$name` at the very end of streamed text (it may still be growing), or "".
std::string trailingStateRef(const std::string& text);
// Whether `ref` already appears complete (followed by a non-word character) in `text`.
bool containsCompleteRef(const std::string& text, const std::string& ref);

} // namespace openui
