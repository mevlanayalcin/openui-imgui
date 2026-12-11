// openui_lang — materialize.cpp
// Schema-aware materialization: reference resolution with hoisting and cycle detection,
// positional-arg naming, literal validation with the spec's recovery, and lowering to
// ElementNodes plus deferred runtime expressions (language.md §2.3, §8.4).
#include <string>

#include "internal.hpp"
#include "openui_lang/parser.hpp"
#include "openui_lang/value.hpp"

namespace openui {
namespace detail {
namespace {

ASTPtr makePlaceholder(const std::string& name) {
  auto ph = std::make_shared<ASTNode>();
  ph->k = NodeKind::Ph;
  ph->name = name;
  return ph;
}

bool isRuntimeCall(const std::string& name, const MaterializeCtx& ctx) {
  return (ctx.cat && ctx.cat->callDefs.count(name) != 0) || isReservedCallName(name);
}

std::vector<std::pair<std::string, ASTPtr>> nameArgs(const std::vector<ASTPtr>& args,
                                                     const std::vector<ParamDef>& params) {
  std::vector<std::pair<std::string, ASTPtr>> named;
  const size_t n = args.size() < params.size() ? args.size() : params.size();
  for (size_t i = 0; i < n; i++) named.emplace_back(params[i].name, args[i]);
  return named;
}

ASTPtr findMapped(const std::vector<std::pair<std::string, ASTPtr>>& named,
                  const std::string& key) {
  for (const auto& kv : named)
    if (kv.first == key) return kv.second;
  return nullptr;
}

void eraseMapped(std::vector<std::pair<std::string, ASTPtr>>& named, const std::string& key) {
  for (size_t i = 0; i < named.size(); i++) {
    if (named[i].first == key) {
      named.erase(named.begin() + (long)i);
      return;
    }
  }
}

Value withStatementId(const Value& elValue, const std::string& id) {
  auto el = elValue.asElement();
  if (!el) return elValue;
  if (!el->statementId.has_value() || *el->statementId == id) {
    el->statementId = id;
    return elValue;
  }
  auto copy = std::make_shared<ElementNode>(*el);
  copy->statementId = id;
  return Value::element(copy);
}

template <typename Fn>
auto withStatement(MaterializeCtx& ctx, const std::string& id, Fn fn) -> decltype(fn()) {
  const std::string prev = ctx.currentStatementId;
  const bool hadPrev = ctx.hasCurrentStatementId;
  ctx.currentStatementId = id;
  ctx.hasCurrentStatementId = true;
  struct Restore {
    MaterializeCtx& ctx;
    std::string prev;
    bool hadPrev;
    ~Restore() {
      ctx.currentStatementId = prev;
      ctx.hasCurrentStatementId = hadPrev;
    }
  } restore{ctx, prev, hadPrev};
  return fn();
}

ASTPtr materializeExprInternal(const ASTPtr& node, MaterializeCtx& ctx,
                               const std::set<std::string>& scopedRefs);

// Resolve a Ref: inline from the symbol table, detect cycles, and emit RuntimeRef for
// Query/Mutation declarations. Memoized per pass so a shared reference materializes once.
Value resolveRef(MaterializeCtx& ctx, const std::string& name, const char* mode) {
  const bool exprMode = std::string(mode) == "expr";
  if (ctx.visited.count(name) || ctx.syms.count(name) == 0) {
    ctx.unres.push_back(name);
    return exprMode ? Value::ast(makePlaceholder(name)) : Value::null();
  }
  const ASTPtr target = ctx.syms[name];
  ctx.unreached.erase(name);
  if (target->k == NodeKind::Comp && isReservedCallName(target->name)) {
    auto ref = std::make_shared<ASTNode>();
    ref->k = NodeKind::RuntimeRef;
    ref->name = name;
    ref->refType = target->name == "Mutation" ? "mutation" : "query";
    return Value::ast(ref);
  }
  const std::string key = std::string(mode) + ":" + name;
  auto cached = ctx.memo.find(key);
  if (cached != ctx.memo.end()) return cached->second;

  ctx.visited.insert(name);
  Value value = withStatement(ctx, name, [&]() -> Value {
    const size_t unresBefore = ctx.unres.size();
    Value result = exprMode ? Value::ast(materializeExprInternal(target, ctx, {}))
                            : materializeValue(target, ctx);
    if (!exprMode && result.tag() == Value::Tag::Element) result = withStatementId(result, name);
    if (ctx.unres.size() == unresBefore) ctx.memo[key] = result;
    return result;
  });
  ctx.visited.erase(name);
  return value;
}

std::vector<std::pair<std::string, ASTPtr>> mapCallArgs(const std::string& name,
                                                        const std::vector<ASTPtr>& args,
                                                        const CallDef& def, MaterializeCtx& ctx,
                                                        bool& ok) {
  const std::vector<ParamDef>& params = def.params;
  ok = true;
  if (args.size() > params.size()) {
    ValidationIssue issue;
    issue.code = "excess-args";
    issue.declared = (int)params.size();
    issue.got = (int)args.size();
    pushValidationIssue(ctx, name, "", issue);
  }
  auto mapped = nameArgs(args, params);
  bool invalid = false;
  const size_t errorsBefore = ctx.errors.size();
  for (const auto& p : params) {
    const ASTPtr arg = findMapped(mapped, p.name);
    Value lit;
    if (arg) {
      // A dynamic argument is checked when the call runs, not here.
      if (!literalValue(*arg, lit)) continue;
    }
    if (lit.isNull()) {
      if (!p.required || p.hasDefault) continue;
      ValidationIssue issue;
      issue.code = arg ? "null-required" : "missing-required";
      issue.signature = buildParamsSignature(name, params);
      pushValidationIssue(ctx, name, "/" + p.name, issue);
      invalid = true;
      continue;
    }
    Checked next = validateSchemaValue(lit, p.schema, name, "/" + p.name, ctx);
    if (next.kind == Checked::Kind::Invalid)
      next = resolveInvalidValue(p.required, p.defaultValue, p.hasDefault);
    if (next.kind == Checked::Kind::Invalid) {
      invalid = true;
    } else if (next.kind == Checked::Kind::Omit) {
      eraseMapped(mapped, p.name);
    } else if (!deepEqual(next.value, lit)) {
      for (auto& kv : mapped)
        if (kv.first == p.name) kv.second = toLiteralAST(next.value);
    }
  }
  // An action never runs with a value the model did not write.
  if (def.kind == CallDef::Kind::Action && ctx.errors.size() > errorsBefore) invalid = true;
  if (invalid) {
    ok = false;
    return {};
  }
  ok = true;
  return mapped;
}

ASTPtr materializeCall(const ASTPtr& node, MaterializeCtx& ctx,
                       const std::function<ASTPtr(const ASTPtr&)>& materializeArg) {
  std::vector<ASTPtr> args;
  args.reserve(node->args.size());
  for (const auto& a : node->args) args.push_back(materializeArg(a));

  const CallDef* def = nullptr;
  if (ctx.cat) {
    auto it = ctx.cat->callDefs.find(node->name);
    if (it != ctx.cat->callDefs.end()) def = &it->second;
  }
  auto out = std::make_shared<ASTNode>(*node);
  out->args = args;
  out->mappedProps.clear();
  if (!def || def->lazy) return out;

  bool ok = true;
  std::vector<std::pair<std::string, ASTPtr>> mapped =
      def->builtin ? nameArgs(args, def->params) : mapCallArgs(node->name, args, *def, ctx, ok);
  if (def->builtin || ok) {
    out->mappedProps = std::move(mapped);
    return out;
  }
  // An invalid action step is an empty plan, a no-op; an invalid function call is null.
  if (def->kind == CallDef::Kind::Action) {
    std::vector<ASTPtr> emptyArgs;
    emptyArgs.push_back(mkArr({}));
    return mkComp("Action", std::move(emptyArgs));
  }
  return mkNull();
}

ASTPtr materializeLazyBuiltin(const ASTPtr& node, MaterializeCtx& ctx,
                              const std::set<std::string>& scopedRefs, bool& handled) {
  handled = false;
  if (!ctx.cat) return nullptr;
  auto it = ctx.cat->callDefs.find(node->name);
  if (it == ctx.cat->callDefs.end()) return nullptr;
  const CallDef& def = it->second;
  if (def.kind != CallDef::Kind::Function || !def.lazy || node->args.size() < 3) return nullptr;
  const ASTPtr& varArg = node->args[1];
  std::string varName;
  if (varArg->k == NodeKind::Ref) varName = varArg->name;
  else if (varArg->k == NodeKind::Str) varName = varArg->str;
  if (varName.empty()) return nullptr;

  std::set<std::string> nextScoped = scopedRefs;
  nextScoped.insert(varName);
  auto out = std::make_shared<ASTNode>(*node);
  out->args.clear();
  out->mappedProps.clear();
  for (size_t i = 0; i < node->args.size(); i++) {
    if (i == 1) out->args.push_back(node->args[1]);
    else out->args.push_back(materializeExprInternal(node->args[i], ctx, nextScoped));
  }
  handled = true;
  return out;
}

ASTPtr materializeExprInternal(const ASTPtr& node, MaterializeCtx& ctx,
                               const std::set<std::string>& scopedRefs) {
  if (!node) return mkNull();
  switch (node->k) {
    case NodeKind::Ref: {
      if (scopedRefs.count(node->name)) return node;
      Value resolved = resolveRef(ctx, node->name, "expr");
      return isASTNode(resolved) ? resolved.asAST() : node;
    }
    case NodeKind::Ph:
      return node;
    case NodeKind::Comp: {
      if (node->fn && !isRuntimeCall(node->name, ctx)) {
        ValidationIssue issue;
        issue.code = "unknown-function";
        pushValidationIssue(ctx, node->name, "", issue);
        return mkNull();
      }
      bool handled = false;
      ASTPtr lazy = materializeLazyBuiltin(node, ctx, scopedRefs, handled);
      if (handled) return lazy;
      if (isRuntimeCall(node->name, ctx)) {
        return materializeCall(node, ctx,
                               [&](const ASTPtr& a) {
                                 return materializeExprInternal(a, ctx, scopedRefs);
                               });
      }
      auto out = std::make_shared<ASTNode>(*node);
      out->args.clear();
      out->mappedProps.clear();
      for (const auto& a : node->args)
        out->args.push_back(materializeExprInternal(a, ctx, scopedRefs));
      const ComponentDef* def = ctx.cat ? ctx.cat->components.find(node->name) : nullptr;
      if (def) {
        for (size_t i = 0; i < def->params.size() && i < out->args.size(); i++)
          out->mappedProps.emplace_back(def->params[i].name, out->args[i]);
        return out;
      }
      ValidationIssue issue;
      issue.code = "unknown-component";
      if (ctx.cat)
        for (const auto& kv : ctx.cat->components.items) issue.available.push_back(kv.first);
      pushValidationIssue(ctx, node->name, "", issue);
      return out;
    }
    case NodeKind::Arr: {
      auto out = std::make_shared<ASTNode>(*node);
      out->args.clear();
      for (const auto& e : node->args) out->args.push_back(materializeExprInternal(e, ctx, scopedRefs));
      return out;
    }
    case NodeKind::Obj: {
      auto out = std::make_shared<ASTNode>(*node);
      out->entries.clear();
      for (const auto& kv : node->entries)
        out->entries.emplace_back(kv.first, materializeExprInternal(kv.second, ctx, scopedRefs));
      return out;
    }
    case NodeKind::BinOp: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = materializeExprInternal(node->a, ctx, scopedRefs);
      out->b = materializeExprInternal(node->b, ctx, scopedRefs);
      return out;
    }
    case NodeKind::UnaryOp: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = materializeExprInternal(node->a, ctx, scopedRefs);
      return out;
    }
    case NodeKind::Ternary: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = materializeExprInternal(node->a, ctx, scopedRefs);
      out->b = materializeExprInternal(node->b, ctx, scopedRefs);
      out->c = materializeExprInternal(node->c, ctx, scopedRefs);
      return out;
    }
    case NodeKind::Member: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = materializeExprInternal(node->a, ctx, scopedRefs);
      return out;
    }
    case NodeKind::Index: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = materializeExprInternal(node->a, ctx, scopedRefs);
      out->b = materializeExprInternal(node->b, ctx, scopedRefs);
      return out;
    }
    case NodeKind::Assign: {
      auto out = std::make_shared<ASTNode>(*node);
      out->a = materializeExprInternal(node->a, ctx, scopedRefs);
      return out;
    }
    default:
      return node;
  }
}

} // namespace

bool isComponentCall(const ASTNode* node) {
  return node && node->k == NodeKind::Comp && !node->fn && !isBuiltinName(node->name) &&
         !isReservedCallName(node->name);
}

bool containsDynamicValue(const Value& v) {
  switch (v.tag()) {
    case Value::Tag::AST: return true;
    case Value::Tag::Array: {
      for (const auto& x : v.asArray())
        if (containsDynamicValue(x)) return true;
      return false;
    }
    case Value::Tag::Element: {
      auto el = v.asElement();
      if (!el) return false;
      if (el->hasDynamicProps) return true;
      for (const auto& kv : el->props)
        if (containsDynamicValue(kv.second)) return true;
      return false;
    }
    case Value::Tag::Object: {
      if (v.hasKey("steps")) return true;
      for (const auto& kv : v.asObject())
        if (containsDynamicValue(kv.second)) return true;
      return false;
    }
    default:
      return false;
  }
}

ASTPtr materializeExpr(const ASTPtr& node, MaterializeCtx& ctx) {
  return materializeExprInternal(node, ctx, {});
}

Value materializeValue(const ASTPtr& node, MaterializeCtx& ctx) {
  if (!node) return Value::null();
  switch (node->k) {
    case NodeKind::Ref:
      return resolveRef(ctx, node->name, "value");
    case NodeKind::Str:
      return Value::string(node->str);
    case NodeKind::Num:
      return Value::number(node->num);
    case NodeKind::Bool:
      return Value::boolean(node->boolean);
    case NodeKind::Null:
    case NodeKind::Ph:
      return Value::null();
    case NodeKind::Arr: {
      std::vector<Value> items;
      for (const auto& e : node->args) {
        if (e->k == NodeKind::Ph) continue; // unresolved placeholders are left out
        Value value = materializeValue(e, ctx);
        if (value.isNull() && (e->k == NodeKind::Comp || e->k == NodeKind::Ref)) continue;
        items.push_back(std::move(value));
      }
      return Value::array(std::move(items));
    }
    case NodeKind::Obj: {
      std::vector<std::pair<std::string, Value>> entries;
      for (const auto& kv : node->entries)
        entries.emplace_back(kv.first, materializeValue(kv.second, ctx));
      return Value::object(std::move(entries));
    }
    case NodeKind::Comp: {
      const std::string name = node->name;
      if (node->fn && !isRuntimeCall(name, ctx)) {
        ValidationIssue issue;
        issue.code = "unknown-function";
        pushValidationIssue(ctx, name, "", issue);
        return Value::null();
      }
      if (isReservedCallName(name)) {
        ValidationIssue issue;
        issue.code = "inline-reserved";
        pushValidationIssue(ctx, name, "", issue);
        return Value::null();
      }
      if (isRuntimeCall(name, ctx)) {
        bool handled = false;
        ASTPtr lazy = materializeLazyBuiltin(node, ctx, {}, handled);
        if (handled) return Value::ast(lazy);
        ASTPtr call = materializeCall(
            node, ctx, [&](const ASTPtr& a) { return materializeExpr(a, ctx); });
        return Value::ast(call);
      }

      const ComponentDef* def = ctx.cat ? ctx.cat->components.find(name) : nullptr;
      std::vector<std::pair<std::string, Value>> props;
      if (def) {
        bool dropComponent = false;
        const size_t count = def->params.size() < node->args.size() ? def->params.size()
                                                                   : node->args.size();
        for (size_t i = 0; i < count; i++) {
          const ParamDef& param = def->params[i];
          Value value = materializeValue(node->args[i], ctx);
          props.emplace_back(param.name, value);
          if (param.schema.isNull()) continue;
          Checked next = validateSchemaValue(value, param.schema, name, "/" + param.name, ctx);
          if (next.kind == Checked::Kind::Invalid) {
            next = resolveInvalidValue(param.required, param.defaultValue, param.hasDefault);
            if (next.kind == Checked::Kind::Invalid) {
              dropComponent = true;
            } else if (next.kind == Checked::Kind::Omit) {
              props.pop_back();
            }
          }
          if (next.kind == Checked::Kind::Value) {
            for (auto& kv : props)
              if (kv.first == param.name) kv.second = next.value;
          }
        }
        if (node->args.size() > def->params.size()) {
          ValidationIssue issue;
          issue.code = "excess-args";
          issue.declared = (int)def->params.size();
          issue.got = (int)node->args.size();
          pushValidationIssue(ctx, name, "", issue);
        }
        // Required props: fill from the schema default, else drop the component.
        std::vector<const ParamDef*> stillInvalid;
        for (const auto& p : def->params) {
          if (!p.required) continue;
          bool present = false;
          bool nullValue = false;
          for (const auto& kv : props) {
            if (kv.first == p.name) {
              present = true;
              nullValue = kv.second.isNull();
            }
          }
          if (present && !nullValue) continue;
          if (p.hasDefault) {
            bool wrote = false;
            for (auto& kv : props)
              if (kv.first == p.name) {
                kv.second = p.defaultValue;
                wrote = true;
              }
            if (!wrote) props.emplace_back(p.name, p.defaultValue);
            continue;
          }
          stillInvalid.push_back(&p);
        }
        if (!stillInvalid.empty()) {
          for (const auto* p : stillInvalid) {
            bool present = false;
            for (const auto& kv : props)
              if (kv.first == p->name) present = true;
            ValidationIssue issue;
            issue.code = present ? "null-required" : "missing-required";
            issue.signature = buildParamsSignature(name, def->params);
            pushValidationIssue(ctx, name, "/" + p->name, issue);
          }
          return Value::null();
        }
        if (dropComponent) return Value::null();
      } else {
        ValidationIssue issue;
        issue.code = "unknown-component";
        if (ctx.cat)
          for (const auto& kv : ctx.cat->components.items) issue.available.push_back(kv.first);
        pushValidationIssue(ctx, name, "", issue);
        return Value::null();
      }

      bool dynamic = false;
      for (const auto& kv : props)
        if (containsDynamicValue(kv.second)) {
          dynamic = true;
          break;
        }
      auto el = std::make_shared<ElementNode>();
      el->typeName = name;
      el->props = std::move(props);
      el->partial = ctx.partial;
      el->hasDynamicProps = dynamic;
      if (!node->componentId.empty()) el->componentId = node->componentId;
      return Value::element(el);
    }
    default:
      if (isRuntimeExpr(*node)) {
        ASTPtr expr = materializeExpr(node, ctx);
        return Value::ast(expr);
      }
      return Value::null();
  }
}

} // namespace detail
} // namespace openui
