// openui_imgui — renderer_core.cpp
// Tree traversal, component registry, reactive bindings, form validation, deferred action
// dispatch, streaming reveal and toast notifications.
#include "openui_imgui/renderer.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "openui_imgui/icons.hpp"
#include "openui_lang/evaluator.hpp"
#include "openui_lang/parser.hpp"

namespace openui::imgui_ui {
namespace {

constexpr float kToastLifetime = 3.0f;

std::string slotId(const std::string& path, const std::string& slot) {
  return path + "/" + slot;
}

struct Located {
  const ElementNode* node = nullptr;
  const ElementNode* form = nullptr;
  std::string formName;

  explicit operator bool() const { return node != nullptr; }
};

Located locateElement(const Value& value, const std::string& statementId,
                      const ElementNode* form, const std::string& formName) {
  Located found;
  if (value.isNull() || value.isInvalid()) return found;
  if (value.tag() == Value::Tag::Array) {
    for (const auto& item : value.asArray()) {
      found = locateElement(item, statementId, form, formName);
      if (found) return found;
    }
    return found;
  }
  if (value.tag() != Value::Tag::Element) return found;
  const ElementNode* element = asElement(value);
  if (!element) return found;

  const ElementNode* nextForm = form;
  std::string nextFormName = formName;
  if (element->typeName == "Form") {
    nextForm = element;
    nextFormName = propString(*element, "name");
  }
  if (element->statementId && *element->statementId == statementId) {
    found.node = element;
    found.form = nextForm;
    found.formName = nextFormName;
    return found;
  }
  for (const auto& kv : element->props) {
    found = locateElement(kv.second, statementId, nextForm, nextFormName);
    if (found) return found;
  }
  return found;
}

void collectFields(const Value& fields, std::vector<const ElementNode*>& out) {
  if (fields.tag() == Value::Tag::Array) {
    for (const auto& item : fields.asArray()) collectFields(item, out);
    return;
  }
  const ElementNode* element = asElement(fields);
  if (!element) return;
  out.push_back(element);
}

} // namespace

// ─── Prop helpers ───────────────────────────────────────────────────────────

const Value* propOf(const ElementNode& element, const std::string& name) {
  for (const auto& kv : element.props)
    if (kv.first == name) return &kv.second;
  return nullptr;
}

std::string propString(const ElementNode& element, const std::string& name,
                       const std::string& fallback) {
  const Value* value = propOf(element, name);
  if (!value || value->isNull() || value->isInvalid()) return fallback;
  if (value->tag() == Value::Tag::AST || value->tag() == Value::Tag::Binding) return fallback;
  return displayText(*value);
}

double propNumber(const ElementNode& element, const std::string& name, double fallback) {
  const Value* value = propOf(element, name);
  if (!value || value->isNull() || value->isInvalid()) return fallback;
  if (value->tag() == Value::Tag::AST || value->tag() == Value::Tag::Binding) return fallback;
  return openui::toNumber(*value);
}

bool propBool(const ElementNode& element, const std::string& name, bool fallback) {
  const Value* value = propOf(element, name);
  if (!value || value->isNull() || value->isInvalid()) return fallback;
  if (value->tag() == Value::Tag::AST || value->tag() == Value::Tag::Binding) return fallback;
  return openui::toBoolean(*value);
}

std::string displayText(const Value& value) {
  switch (value.tag()) {
    case Value::Tag::Null:
    case Value::Tag::Invalid:
    case Value::Tag::AST:
    case Value::Tag::Element:
    case Value::Tag::Binding:
    case Value::Tag::ActionPlan:
      return std::string();
    case Value::Tag::Bool: return value.asBool() ? "true" : "false";
    case Value::Tag::Number: return openui::jsNumberToString(value.asNumber());
    case Value::Tag::String: return value.asString();
    case Value::Tag::Array: {
      std::string out;
      for (size_t i = 0; i < value.asArray().size(); i++) {
        if (i) out += ", ";
        out += displayText(value.asArray()[i]);
      }
      return out;
    }
    case Value::Tag::Object: return openui::jsToString(value);
  }
  return std::string();
}

std::string bindingTarget(const Value& value) {
  if (value.tag() != Value::Tag::Binding) return std::string();
  auto binding = value.asBinding();
  return binding ? binding->target : std::string();
}

const ElementNode* asElement(const Value& value) {
  if (value.tag() != Value::Tag::Element) return nullptr;
  return value.asElement().get();
}

// ─── Impl ───────────────────────────────────────────────────────────────────

struct ImGuiRenderer::Impl {
  std::optional<openui::LibrarySpec> library;
  std::optional<openui::ParamMap> catalog;
  std::unique_ptr<openui::Runtime> ownedRuntime;
  openui::Runtime* runtime = nullptr;

  std::map<std::string, ComponentHandler> handlers;
  std::map<std::string, std::string> categories;
  std::set<std::string> dataDescriptors;

  std::function<void(const std::string&)> toAssistant;
  std::function<void(const std::string&)> openUrl;
  std::function<void(const std::string&, const Value&)> customAction;
  std::function<void(const openui::ActionEvent&)> actionEvent;
  TextureProvider textureProvider;

  std::vector<Toast> toasts;
  std::map<std::string, FormState> forms;
  std::map<std::string, float> metrics;
  std::map<std::string, double> firstSeen;

  std::vector<float> widths;
  // Row cells currently being drawn, innermost last. A cell's entry is consumed by the
  // first surface it opens, which grows to fill the row so sibling cards line up.
  std::vector<float> rowCellHeights;
  bool reveal = true;
  float revealSeconds = 0.22f;

  NodeCtx current;
  int rendered = 0;
  int unresolved = 0;
  std::map<std::string, int> seenTypes;
  std::string activeFormName;

  struct PendingWrite {
    std::string binding;
    std::string form;
    std::string field;
    std::string componentType;
    Value value;
  };
  std::vector<PendingWrite> writes;
  std::vector<std::pair<std::string, std::string>> clicks; // statementId, formName
  struct PendingTrigger {
    Value plan;
    std::string label;
    std::string form;
  };
  std::vector<PendingTrigger> triggers;

  // One nested child window per surface. Dear ImGui does not allow ChannelsSplit on the
  // same draw list twice, so surfaces are real child windows instead: their background is
  // painted by ImGui itself (ImGuiCol_ChildBg) before their contents, which keeps nested
  // cards, tabs, callouts and switch groups visible.
  struct SurfaceFrame {
    std::string id;
    std::string path;
    ImVec2 min;
    float width = 0.0f;
    float padding = 0.0f;
    float radius = 0.0f;
    float minHeight = 0.0f;
    ImVec4 fill;
    ImVec4 border;
    float contentTop = 0.0f;
  };
  std::vector<SurfaceFrame> surfaces;
  // Monotonic per-frame counter: nested and sibling surfaces never share an ImGui ID.
  int surfaceSeq = 0;

  static std::string slotId(const std::string& path, const std::string& slot) {
    return path + "/" + slot;
  }
};

// ─── Construction / library ─────────────────────────────────────────────────

ImGuiRenderer::ImGuiRenderer() : impl_(std::make_unique<Impl>()) {
  registerStandardComponents();
}

ImGuiRenderer::ImGuiRenderer(const openui::LibrarySpec& spec) : impl_(std::make_unique<Impl>()) {
  registerStandardComponents();
  setLibrary(spec);
}

ImGuiRenderer::~ImGuiRenderer() = default;

void ImGuiRenderer::setLibrary(const openui::LibrarySpec& spec) {
  impl_->library = spec;
  impl_->catalog = spec.compile();
  if (!impl_->runtime) {
    impl_->ownedRuntime = std::make_unique<openui::Runtime>(*impl_->catalog, spec.root);
    impl_->runtime = impl_->ownedRuntime.get();
    impl_->runtime->onAction([this](const openui::ActionEvent& event) {
      openui::ActionEvent enriched = event;
      if (!enriched.hasFormName && !impl_->activeFormName.empty()) {
        enriched.hasFormName = true;
        enriched.formName = impl_->activeFormName;
        std::vector<std::pair<std::string, Value>> payload;
        payload.emplace_back(impl_->activeFormName, runtime().getFormPayload(impl_->activeFormName));
        enriched.formState = Value::object(std::move(payload));
      }
      if (enriched.type == "continue_conversation") {
        if (impl_->toAssistant) impl_->toAssistant(enriched.humanFriendlyMessage);
      } else if (enriched.type == "open_url") {
        const Value* url = enriched.params.find("url");
        if (impl_->openUrl && url) impl_->openUrl(displayText(*url));
      } else if (enriched.type == "CopyToClipboard") {
        std::string text;
        if (const Value* payload = enriched.params.find("text")) text = displayText(*payload);
        if (text.empty())
          if (const Value* payload = enriched.params.find("value")) text = displayText(*payload);
        if (!text.empty()) ImGui::SetClipboardText(text.c_str());
        toast("Copied to clipboard", ToastKind::Success);
      } else if (!enriched.type.empty()) {
        if (impl_->customAction) impl_->customAction(enriched.type, enriched.params);
      }
      if (impl_->actionEvent) impl_->actionEvent(enriched);
    });
  }
}

const openui::LibrarySpec& ImGuiRenderer::library() const {
  static const openui::LibrarySpec empty;
  return impl_->library ? *impl_->library : empty;
}

openui::Runtime& ImGuiRenderer::runtime() {
  if (!impl_->runtime) {
    // A host that never called setLibrary() still gets a working, empty runtime.
    static openui::ParamMap emptyCatalog;
    impl_->ownedRuntime = std::make_unique<openui::Runtime>(emptyCatalog, "root");
    impl_->runtime = impl_->ownedRuntime.get();
  }
  return *impl_->runtime;
}

bool ImGuiRenderer::hasRuntime() const { return impl_->runtime != nullptr; }

void ImGuiRenderer::attachRuntime(openui::Runtime& runtime) {
  impl_->ownedRuntime.reset();
  impl_->runtime = &runtime;
  impl_->runtime->onAction([this](const openui::ActionEvent& event) {
    if (impl_->actionEvent) impl_->actionEvent(event);
    if (event.type == "continue_conversation") {
      if (impl_->toAssistant) impl_->toAssistant(event.humanFriendlyMessage);
    } else if (event.type == "open_url") {
      const Value* url = event.params.find("url");
      if (impl_->openUrl && url) impl_->openUrl(displayText(*url));
    } else if (!event.type.empty() && impl_->customAction) {
      impl_->customAction(event.type, event.params);
    }
  });
}

void ImGuiRenderer::detachRuntime() {
  if (impl_->ownedRuntime) {
    impl_->runtime = impl_->ownedRuntime.get();
    return;
  }
  impl_->runtime = nullptr;
}

bool ImGuiRenderer::mountProgram(const std::string& program) {
  resetStats();
  impl_->forms.clear();
  impl_->firstSeen.clear();
  runtime().mount(program);
  return !runtime().tree().isNull();
}

bool ImGuiRenderer::updateProgram(const std::string& program, bool streaming) {
  runtime().update(program, streaming);
  return !runtime().tree().isNull();
}

// ─── Registry ───────────────────────────────────────────────────────────────

void ImGuiRenderer::registerComponent(const std::string& name, ComponentHandler handler,
                                      const std::string& category) {
  impl_->handlers[name] = std::move(handler);
  impl_->categories[name] = category;
}

bool ImGuiRenderer::hasComponent(const std::string& name) const {
  return impl_->handlers.count(name) != 0;
}

void ImGuiRenderer::markDataDescriptor(const std::string& name) {
  impl_->dataDescriptors.insert(name);
}

bool ImGuiRenderer::isDataDescriptor(const std::string& name) const {
  return impl_->dataDescriptors.count(name) != 0;
}

void ImGuiRenderer::unregisterComponent(const std::string& name) {
  impl_->handlers.erase(name);
  impl_->categories.erase(name);
}

std::vector<std::string> ImGuiRenderer::registeredComponents() const {
  std::vector<std::string> names;
  names.reserve(impl_->handlers.size());
  for (const auto& kv : impl_->handlers) names.push_back(kv.first);
  return names;
}

std::string ImGuiRenderer::componentCategory(const std::string& name) const {
  auto it = impl_->categories.find(name);
  return it == impl_->categories.end() ? std::string() : it->second;
}

void ImGuiRenderer::registerStandardComponents() {
  detail::registerLayoutWidgets(*this);
  detail::registerContentWidgets(*this);
  detail::registerFormWidgets(*this);
  detail::registerDataWidgets(*this);
  detail::registerChartWidgets(*this);
}

// ─── Callbacks / theming / streaming ────────────────────────────────────────

void ImGuiRenderer::onToAssistant(std::function<void(const std::string&)> handler) {
  impl_->toAssistant = std::move(handler);
}

void ImGuiRenderer::onOpenUrl(std::function<void(const std::string&)> handler) {
  impl_->openUrl = std::move(handler);
}

void ImGuiRenderer::onCustomAction(
    std::function<void(const std::string&, const Value&)> handler) {
  impl_->customAction = std::move(handler);
}

void ImGuiRenderer::onActionEvent(std::function<void(const openui::ActionEvent&)> handler) {
  impl_->actionEvent = std::move(handler);
}

void ImGuiRenderer::setTextureProvider(TextureProvider provider) {
  impl_->textureProvider = std::move(provider);
}

bool ImGuiRenderer::textureFor(const std::string& src, TextureInfo& out) const {
  if (!impl_->textureProvider || src.empty()) return false;
  return impl_->textureProvider(src, out);
}

void ImGuiRenderer::openExternal(const std::string& url) {
  if (url.empty()) return;
  if (impl_->openUrl) impl_->openUrl(url);
  toast("Opening " + url, ToastKind::Info);
}

void ImGuiRenderer::sendToAssistant(const std::string& message) {
  if (message.empty()) return;
  if (impl_->toAssistant) impl_->toAssistant(message);
}

void ImGuiRenderer::setStreamingReveal(bool enabled) { impl_->reveal = enabled; }
void ImGuiRenderer::setRevealDuration(float seconds) {
  impl_->revealSeconds = std::max(0.0f, seconds);
}
bool ImGuiRenderer::streamingReveal() const { return impl_->reveal; }

void ImGuiRenderer::setThemeMode(ThemeMode mode) { applyTheme(mode); }
ThemeMode ImGuiRenderer::themeMode() const { return currentMode(); }

// ─── Bindings ───────────────────────────────────────────────────────────────

bool ImGuiRenderer::isBound(const ElementNode& element, const std::string& prop) const {
  const Value* value = propOf(element, prop);
  return value && value->tag() == Value::Tag::Binding;
}

openui::Store* ImGuiRenderer::store() {
  return impl_->runtime ? &impl_->runtime->store() : nullptr;
}

Value ImGuiRenderer::readBound(const NodeCtx& ctx, const ElementNode& element,
                               const std::string& prop, const Value& fallback) {
  const Value* value = propOf(element, prop);
  if (value && value->tag() == Value::Tag::Binding) {
    auto binding = value->asBinding();
    if (binding && store()) {
      Value current = store()->get(binding->target);
      if (current.tag() == Value::Tag::Object && current.hasKey("value"))
        return current.get("value");
      if (!current.isNull()) return current;
    }
    return fallback;
  }
  const std::string fieldName = propString(element, "name");
  if (!fieldName.empty() && impl_->runtime) {
    Value formValue = impl_->runtime->getFieldValue(ctx.formName, fieldName);
    if (!formValue.isNull()) return formValue;
  }
  if (value && !value->isNull() && value->tag() != Value::Tag::AST) return *value;
  return fallback;
}

void ImGuiRenderer::writeBound(const NodeCtx& ctx, const ElementNode& element,
                               const std::string& prop, const Value& value) {
  Impl::PendingWrite write;
  write.value = value;
  write.componentType = element.typeName;
  const Value* current = propOf(element, prop);
  if (current && current->tag() == Value::Tag::Binding) {
    auto binding = current->asBinding();
    if (!binding) return;
    write.binding = binding->target;
  } else {
    write.form = ctx.formName;
    write.field = propString(element, "name");
    if (write.field.empty()) return;
  }
  // Any edit clears the field's previously shown validation message.
  if (!ctx.formName.empty()) {
    const std::string fieldName = propString(element, "name");
    if (!fieldName.empty()) {
      FormFieldState& state = form(ctx.formName).fields[fieldName];
      state.value = value;
      state.touched = true;
      state.error.clear();
    }
  }
  impl_->writes.push_back(std::move(write));
}

std::string ImGuiRenderer::validateField(const ElementNode& fieldElement,
                                         const Value& value) const {
  const Value* rules = propOf(fieldElement, "rules");
  if (!rules || rules->isNull()) return std::string();
  const std::vector<openui::ParsedRule> parsed =
      rules->tag() == Value::Tag::Object ? openui::parseStructuredRules(*rules)
                                         : openui::parseRules(*rules);
  return openui::validate(value, parsed);
}

FormState& ImGuiRenderer::form(const std::string& name) {
  auto& state = impl_->forms[name];
  state.name = name;
  return state;
}

FormFieldState* ImGuiRenderer::field(const std::string& formName, const std::string& fieldName) {
  auto it = impl_->forms.find(formName);
  if (it == impl_->forms.end()) return nullptr;
  auto fieldIt = it->second.fields.find(fieldName);
  if (fieldIt == it->second.fields.end()) return nullptr;
  return &fieldIt->second;
}

void ImGuiRenderer::setFieldError(const std::string& formName, const std::string& fieldName,
                                  const std::string& error) {
  form(formName).fields[fieldName].error = error;
}

void ImGuiRenderer::clearFieldError(const std::string& formName, const std::string& fieldName) {
  auto it = impl_->forms.find(formName);
  if (it == impl_->forms.end()) return;
  auto fieldIt = it->second.fields.find(fieldName);
  if (fieldIt != it->second.fields.end()) fieldIt->second.error.clear();
}

// ─── Layout helpers ─────────────────────────────────────────────────────────

float ImGuiRenderer::contentWidth() const {
  if (impl_->widths.empty()) return ImGui::GetContentRegionAvail().x;
  return std::max(1.0f, impl_->widths.back());
}

void ImGuiRenderer::pushWidth(float width) {
  impl_->widths.push_back(std::max(1.0f, width));
}

void ImGuiRenderer::popWidth() {
  if (!impl_->widths.empty()) impl_->widths.pop_back();
}

float ImGuiRenderer::cachedMetric(const std::string& key, float fallback) const {
  auto it = impl_->metrics.find(key);
  return it == impl_->metrics.end() ? fallback : it->second;
}

void ImGuiRenderer::setCachedMetric(const std::string& key, float value) {
  impl_->metrics[key] = value;
}

void ImGuiRenderer::pushRowCellHeight(float height) {
  impl_->rowCellHeights.push_back(height);
}

void ImGuiRenderer::popRowCellHeight() {
  if (!impl_->rowCellHeights.empty()) impl_->rowCellHeights.pop_back();
}

ImDrawList* ImGuiRenderer::drawList() const { return ImGui::GetWindowDrawList(); }

// ─── Stats ──────────────────────────────────────────────────────────────────

int ImGuiRenderer::renderedElements() const { return impl_->rendered; }
const std::map<std::string, int>& ImGuiRenderer::seenComponents() const {
  return impl_->seenTypes;
}
int ImGuiRenderer::unresolvedElements() const { return impl_->unresolved; }
int ImGuiRenderer::parseErrorCount() const {
  if (!impl_->runtime) return 0;
  return static_cast<int>(impl_->runtime->parseResult().meta.errors.size());
}
void ImGuiRenderer::resetStats() {
  impl_->rendered = 0;
  impl_->unresolved = 0;
  impl_->seenTypes.clear();
}

// ─── Traversal ──────────────────────────────────────────────────────────────

namespace {

// Fallback card for a component the registry does not know.
void drawUnsupported(ImGuiRenderer& renderer, const ElementNode& element) {
  const auto& t = tokens();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const float pad = space(Space::M);
  ImGui::PushFont(font(TextRole::SmallBold));
  const float lineHeightPx = ImGui::GetTextLineHeight();
  float y = origin.y + pad;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->AddRectFilled(origin, ImVec2(origin.x + width, y + lineHeightPx * 2.0f + pad * 2.0f),
                      col(t.color.surfaceSunk), radius(Radius::S));
  draw->AddRect(origin, ImVec2(origin.x + width, y + lineHeightPx * 2.0f + pad * 2.0f),
                col(t.color.border), radius(Radius::S), 0, 1.0f);
  draw->AddText(ImVec2(origin.x + pad, y), col(t.color.warning), "Unsupported component");
  ImGui::PopFont();
  ImGui::PushFont(font(TextRole::Small));
  const std::string detail = element.typeName.empty() ? "unknown" : element.typeName;
  draw->AddText(ImVec2(origin.x + pad, y + lineHeightPx + 2.0f), col(t.color.textMuted),
                detail.c_str());
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + lineHeightPx * 2.0f + pad * 2.0f));
  ImGui::Dummy(ImVec2(width, 0.0f));
}

} // namespace

void ImGuiRenderer::renderNode(const Value& value, const NodeCtx& parent,
                               const std::string& slot) {
  if (value.isNull() || value.isInvalid()) return;
  if (value.tag() == Value::Tag::Array) {
    int index = 0;
    for (const auto& item : value.asArray()) {
      renderNode(item, parent, slotId(slot, std::to_string(index)));
      index++;
    }
    return;
  }
  if (value.tag() == Value::Tag::String || value.tag() == Value::Tag::Number ||
      value.tag() == Value::Tag::Bool) {
    const std::string primitive = displayText(value);
    if (!primitive.empty()) text(TextRole::Body, primitive, tokens().color.text);
    return;
  }
  if (value.tag() == Value::Tag::Object) {
    // A bare object inside children renders as its key/value pairs.
    for (const auto& kv : value.asObject()) {
      ImGui::PushID(kv.first.c_str());
      text(TextRole::Small, kv.first, tokens().color.textMuted);
      const std::string asText = displayText(kv.second);
      if (!asText.empty()) textWrapped(TextRole::Body, asText, tokens().color.text);
      ImGui::PopID();
    }
    return;
  }
  if (value.tag() != Value::Tag::Element) return;
  const ElementNode* element = asElement(value);
  if (!element) return;

  NodeCtx ctx = parent;
  ctx.depth = parent.depth + 1;
  ctx.maxWidth = contentWidth();
  const std::string base = parent.idPath.empty() ? std::string("root") : parent.idPath;
  const std::string statement = element->statementId ? *element->statementId : std::string();
  const std::string identity = element->componentId ? *element->componentId : element->typeName;
  ctx.idPath = base + "/" + slot + ":" + identity + (statement.empty() ? "" : "@" + statement);
  if (!statement.empty()) ctx.statementId = statement;
  ctx.streaming = parent.streaming || element->partial;
  const std::string previousForm = impl_->activeFormName;
  if (!ctx.formName.empty()) impl_->activeFormName = ctx.formName;

  ImGui::PushID(ctx.idPath.c_str());

  const double now = ImGui::GetTime();
  auto seen = impl_->firstSeen.emplace(ctx.idPath, now);
  float alpha = 1.0f;
  if (impl_->reveal && impl_->revealSeconds > 0.0f) {
    const double age = now - seen.first->second;
    const float t = static_cast<float>(
        std::clamp(age / static_cast<double>(impl_->revealSeconds), 0.0, 1.0));
    alpha = 0.15f + 0.85f * t;
  }
  const bool fade = alpha < 1.0f;
  if (fade) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);

  auto handler = impl_->handlers.find(element->typeName);
  const NodeCtx previousCtx = impl_->current;
  impl_->seenTypes[element->typeName]++;
  impl_->current = ctx;
  if (handler != impl_->handlers.end()) {
    handler->second(*this, *element, ctx);
  } else {
    impl_->unresolved++;
    drawUnsupported(*this, *element);
  }
  impl_->current = previousCtx;
  impl_->rendered++;

  if (fade) ImGui::PopStyleVar();
  impl_->activeFormName = previousForm;
  ImGui::PopID();
}

void ImGuiRenderer::renderChildren(const Value& children, const NodeCtx& parent, Space gap) {
  if (children.isNull() || children.isInvalid()) return;
  if (children.tag() != Value::Tag::Array) {
    renderNode(children, parent, "0");
    return;
  }
  const float gapPx = space(gap) - ImGui::GetStyle().ItemSpacing.y;
  int index = 0;
  for (const auto& item : children.asArray()) {
    if (index > 0 && gapPx > 0.0f) ImGui::Dummy(ImVec2(1.0f, gapPx));
    renderNode(item, parent, std::to_string(index));
    index++;
  }
}

// ─── Surfaces ───────────────────────────────────────────────────────────────

void ImGuiRenderer::beginSurface(const NodeCtx& ctx, const SurfaceOptions& options) {
  const DesignTokens& t = tokens();
  Impl::SurfaceFrame frame;
  frame.id = "##surf_" + std::to_string(impl_->surfaceSeq++);
  frame.path = ctx.idPath;
  frame.min = ImGui::GetCursorScreenPos();
  frame.width = options.width > 0.0f ? options.width : contentWidth();
  frame.padding = options.padding >= 0.0f ? options.padding : space(Space::L);
  frame.radius = options.radius >= 0.0f ? options.radius : radius(Radius::L);
  frame.minHeight = options.minHeight;
  // Flush card bottoms: the first surface inside a row cell grows to the height the row
  // settled on last frame. Only that one consumes the value, so a table or callout nested
  // inside the card keeps its own size.
  if (!impl_->rowCellHeights.empty() && impl_->rowCellHeights.back() > 0.0f) {
    const float target = impl_->rowCellHeights.back() - frame.padding * 2.0f;
    impl_->rowCellHeights.back() = 0.0f;
    frame.minHeight = std::max(frame.minHeight, target);
  }
  frame.fill = options.fill.w > 0.0f ? options.fill
                                      : (options.sink ? t.color.surfaceSunk : t.color.surface);
  // A shadow reads as elevation; a strong border is used instead of a post-layout overlay,
  // which would paint over the surface's own contents.
  frame.border = options.border.w > 0.0f ? options.border
                                         : (options.shadow ? t.color.borderStrong
                                                           : t.color.border);
  impl_->surfaces.push_back(frame);
  if (std::getenv("OPENUI_DEBUG_LAYOUT"))
    std::fprintf(stderr, "BEGIN %s path=%s top=%.1f w=%.1f pad=%.1f minH=%.1f\n",
                 frame.id.c_str(), frame.path.c_str(), frame.min.y, frame.width, frame.padding,
                 frame.minHeight);

  ImGui::PushStyleColor(ImGuiCol_ChildBg, frame.fill);
  ImGui::PushStyleColor(ImGuiCol_Border, frame.border);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, frame.radius);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, t.borderWidth);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(frame.padding, frame.padding));
  ImGui::BeginChild(frame.id.c_str(), ImVec2(frame.width, 0.0f),
                    ImGuiChildFlags_Border | ImGuiChildFlags_AutoResizeY |
                        ImGuiChildFlags_AlwaysUseWindowPadding,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  impl_->surfaces.back().contentTop = ImGui::GetCursorScreenPos().y;
  pushWidth(std::max(40.0f, frame.width - frame.padding * 2.0f));
  (void)ctx;
}

void ImGuiRenderer::endSurface() {
  if (impl_->surfaces.empty()) return;
  Impl::SurfaceFrame frame = impl_->surfaces.back();
  impl_->surfaces.pop_back();

  if (std::getenv("OPENUI_DEBUG_LAYOUT"))
    std::fprintf(stderr, "END   %s path=%s y=%.1f minH=%.1f\n", frame.id.c_str(),
                 frame.path.c_str(), ImGui::GetCursorScreenPos().y, frame.minHeight);
  if (frame.minHeight > 0.0f) {
    // Pad short surfaces up to the requested minimum so sibling cards line up.
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float used = ImGui::GetCursorScreenPos().y - frame.contentTop - spacing;
    const float pad = frame.minHeight - used - spacing;
    if (std::getenv("OPENUI_DEBUG_LAYOUT"))
      std::fprintf(stderr, "SURF %s minH=%.1f used=%.1f pad=%.1f top=%.1f y=%.1f\n",
                   frame.id.c_str(), frame.minHeight, used, pad, frame.contentTop,
                   ImGui::GetCursorScreenPos().y);
    if (pad > 0.0f) ImGui::Dummy(ImVec2(1.0f, pad));
  }

  ImGui::EndChild();

  popWidth();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  // EndChild already advanced the cursor past the surface and its item spacing, so the
  // next element starts on a clean line without a second gap.
}

// ─── Text + primitives ──────────────────────────────────────────────────────

void ImGuiRenderer::text(TextRole role, const std::string& value, const ImVec4& color) {
  if (value.empty()) return;
  pushFont(role);
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextUnformatted(value.c_str());
  ImGui::PopStyleColor();
  popFont();
}

void ImGuiRenderer::textWrapped(TextRole role, const std::string& value, const ImVec4& color) {
  if (value.empty()) return;
  pushFont(role);
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  // PushTextWrapPos takes a window-local X coordinate; a screen-space value would widen
  // the wrap box past the window and let long lines clip instead of wrapping.
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentWidth());
  ImGui::TextWrapped("%s", value.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  popFont();
}

void ImGuiRenderer::textLink(const std::string& value, const std::function<void()>& onClick) {
  if (value.empty()) return;
  const DesignTokens& t = tokens();
  pushFont(TextRole::Body);
  const ImVec2 size = ImGui::CalcTextSize(value.c_str());
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(("link##" + value).c_str(), ImVec2(size.x, size.y + 2.0f));
  const bool hovered = ImGui::IsItemHovered();
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->AddText(origin, col(hovered ? t.color.accentHover : t.color.accent), value.c_str());
  if (hovered) draw->AddLine(ImVec2(origin.x, origin.y + size.y + 1.0f),
                             ImVec2(origin.x + size.x, origin.y + size.y + 1.0f),
                             col(t.color.accentHover), 1.0f);
  const bool clicked = ImGui::IsItemClicked();
  popFont();
  if (clicked && onClick) onClick();
}

void ImGuiRenderer::caption(const std::string& value) {
  const DesignTokens& t = tokens();
  pushFont(TextRole::XSmall);
  ImGui::PushStyleColor(ImGuiCol_Text, t.color.textFaint);
  ImGui::TextUnformatted(value.c_str());
  ImGui::PopStyleColor();
  popFont();
}

void ImGuiRenderer::spacer(Space amount) {
  const float height = space(amount);
  if (height <= 0.0f) return;
  ImGui::Dummy(ImVec2(1.0f, height));
}

void ImGuiRenderer::divider(bool vertical) {
  const DesignTokens& t = tokens();
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  if (vertical) {
    const float height = ImGui::GetTextLineHeight();
    draw->AddLine(origin, ImVec2(origin.x, origin.y + height), col(t.color.divider), 1.0f);
    ImGui::Dummy(ImVec2(1.0f, height));
    return;
  }
  const float width = contentWidth();
  draw->AddLine(origin, ImVec2(origin.x + width, origin.y), col(t.color.divider), 1.0f);
  ImGui::Dummy(ImVec2(width, 1.0f));
}

void ImGuiRenderer::badge(const std::string& value, const ImVec4& fg, const ImVec4& bg,
                          float fontSize) {
  if (value.empty()) return;
  pushFont(TextRole::Small);
  const ImVec2 textSize = ImGui::CalcTextSize(value.c_str());
  const float padX = space(Space::S) - 1.0f;
  const float height = textSize.y + 6.0f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const float width = textSize.x + padX * 2.0f;
  drawRoundedRect(draw, origin, ImVec2(origin.x + width, origin.y + height),
                  height * 0.5f, col(bg));
  draw->AddText(ImVec2(origin.x + padX, origin.y + 3.0f), col(fg), value.c_str());
  ImGui::Dummy(ImVec2(width, height));
  popFont();
  (void)fontSize;
}

bool ImGuiRenderer::button(const std::string& label, const std::string& variant,
                           const std::string& type, const std::string& size,
                           const std::string& iconName, float width) {
  const DesignTokens& t = tokens();
  const Palette& c = t.color;
  const bool destructive = type == "destructive";
  const std::string tone = destructive ? "danger" : variant;
  const float height = size == "extra-small" ? 26.0f
                       : size == "small"     ? 30.0f
                       : size == "large"     ? 42.0f
                                             : 36.0f;
  const TextRole role = size == "large" ? TextRole::Large : TextRole::Body;
  const float padX = size == "extra-small" ? 8.0f : size == "small" ? 12.0f : 16.0f;

  ImVec4 fill;
  ImVec4 hover;
  ImVec4 active;
  ImVec4 textColor;
  ImVec4 borderColor(0, 0, 0, 0);
  if (variant == "secondary") {
    fill = c.surfaceAlt;
    hover = c.surfaceRaised;
    active = withAlpha(c.accent, 0.24f);
    textColor = c.text;
    borderColor = c.border;
  } else if (variant == "tertiary") {
    fill = ImVec4(0, 0, 0, 0);
    hover = withAlpha(c.text, 0.06f);
    active = withAlpha(c.text, 0.12f);
    textColor = c.textMuted;
  } else {
    fill = destructive ? c.danger : c.accent;
    hover = destructive ? mix(c.danger, ImVec4(1, 1, 1, 1), 0.14f) : c.accentHover;
    active = destructive ? mix(c.danger, ImVec4(0, 0, 0, 1), 0.12f) : c.accentActive;
    textColor = c.accentText;
  }

  const float fontHeight = lineHeight(role);
  float buttonWidth = width;
  if (buttonWidth <= 0.0f) {
    pushFont(role);
    buttonWidth = ImGui::CalcTextSize(label.c_str()).x + padX * 2.0f + (iconName.empty() ? 0.0f : 22.0f);
    popFont();
    buttonWidth = std::max(buttonWidth, 64.0f);
  }

  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius(Radius::S));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
  ImGui::PushStyleColor(ImGuiCol_Button, fill);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
  ImGui::PushStyleColor(ImGuiCol_Text, textColor);
  ImGui::PushStyleColor(ImGuiCol_Border, borderColor);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, variant == "secondary" ? 1.0f : 0.0f);
  pushFont(role);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(("##button:" + label).c_str(), ImVec2(buttonWidth, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool held = ImGui::IsItemActive();
  const bool clicked = ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const ImVec4 current = held ? active : (hovered ? hover : fill);
  drawRoundedRect(draw, origin, ImVec2(origin.x + buttonWidth, origin.y + height),
                  radius(Radius::S), col(current), col(borderColor), t.borderWidth);
  const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
  float textX = origin.x + (buttonWidth - textSize.x) * 0.5f;
  if (!iconName.empty()) {
    const float iconSizePx = fontHeight * 0.95f;
    const float total = iconSizePx + space(Space::XS) + textSize.x;
    textX = origin.x + (buttonWidth - total) * 0.5f;
    drawIcon(draw, resolveIconName(iconName), ImVec2(textX + iconSizePx * 0.5f,
                                                     origin.y + height * 0.5f),
             iconSizePx, col(textColor));
    textX += iconSizePx + space(Space::XS);
  }
  draw->AddText(ImVec2(textX, origin.y + (height - textSize.y) * 0.5f), col(textColor),
                label.c_str());
  popFont();
  ImGui::PopStyleVar();
  ImGui::PopStyleVar();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(5);
  return clicked;
}

bool ImGuiRenderer::iconOnlyButton(const std::string& id, const std::string& iconName,
                                   const std::string& variant, float size, bool circle) {
  const DesignTokens& t = tokens();
  const Palette& c = t.color;
  ImVec4 fill = ImVec4(0, 0, 0, 0);
  ImVec4 hover = withAlpha(c.text, 0.06f);
  ImVec4 textColor = c.textMuted;
  if (variant == "primary") {
    fill = c.accent;
    hover = c.accentHover;
    textColor = c.accentText;
  } else if (variant == "secondary") {
    fill = c.surfaceAlt;
    hover = c.surfaceRaised;
    textColor = c.text;
  }
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(id.c_str(), ImVec2(size, size));
  const bool hovered = ImGui::IsItemHovered();
  const bool held = ImGui::IsItemActive();
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const float rounding = circle ? size * 0.5f : radius(Radius::S);
  drawRoundedRect(draw, origin, ImVec2(origin.x + size, origin.y + size), rounding,
                  col(held ? mix(hover, c.accent, 0.15f) : (hovered ? hover : fill)),
                  variant == "secondary" ? col(mix(c.border, c.text, 0.25f)) : 0,
                  std::max(1.0f, t.borderWidth));
  drawIcon(draw, resolveIconName(iconName), ImVec2(origin.x + size * 0.5f, origin.y + size * 0.5f),
           size * 0.54f, col(textColor, 1.0f));
  return ImGui::IsItemClicked();
}

void ImGuiRenderer::tooltip(const std::string& text) {
  if (text.empty() || !ImGui::IsItemHovered()) return;
  const DesignTokens& t = tokens();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space(Space::S), space(Space::XS)));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, t.color.surfaceRaised);
  ImGui::PushStyleColor(ImGuiCol_Border, t.color.border);
  ImGui::BeginTooltip();
  pushFont(TextRole::Small);
  ImGui::PushStyleColor(ImGuiCol_Text, t.color.text);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopStyleColor();
  popFont();
  ImGui::EndTooltip();
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar();
}

void ImGuiRenderer::hoverHighlight(ImVec2 min, ImVec2 max, float rounding) {
  drawRoundedRect(ImGui::GetWindowDrawList(), min, max, rounding,
                  col(tokens().color.accentSoft));
}

void ImGuiRenderer::drawChevron(ImVec2 center, float size, bool expanded,
                                const ImVec4& color) {
  drawIcon(ImGui::GetWindowDrawList(), expanded ? "chevron-down" : "chevron-right", center, size,
           col(color));
}

// ─── Toasts ─────────────────────────────────────────────────────────────────

void ImGuiRenderer::toast(const std::string& message, ToastKind kind, float seconds) {
  if (message.empty()) return;
  Toast entry;
  entry.message = message;
  entry.kind = kind;
  entry.createdAt = ImGui::GetTime();
  entry.duration = seconds > 0.0f ? seconds : kToastLifetime;
  impl_->toasts.push_back(std::move(entry));
  if (impl_->toasts.size() > 5) impl_->toasts.erase(impl_->toasts.begin());
}

const std::vector<Toast>& ImGuiRenderer::toasts() const { return impl_->toasts; }

void ImGuiRenderer::clearToasts() { impl_->toasts.clear(); }

void ImGuiRenderer::drawToasts() {
  if (impl_->toasts.empty()) return;
  const DesignTokens& t = tokens();
  const double now = ImGui::GetTime();
  impl_->toasts.erase(std::remove_if(impl_->toasts.begin(), impl_->toasts.end(),
                                     [now](const Toast& entry) {
                                       return now - entry.createdAt > entry.duration;
                                     }),
                      impl_->toasts.end());
  if (impl_->toasts.empty()) return;

  ImDrawList* draw = ImGui::GetWindowDrawList();
  const ImVec2 windowPos = ImGui::GetWindowPos();
  const ImVec2 windowSize = ImGui::GetWindowSize();
  const float pad = space(Space::M);
  float y = windowPos.y + pad;
  const float maxWidth = std::min(360.0f, windowSize.x - pad * 2.0f);
  for (const auto& entry : impl_->toasts) {
    const float age = static_cast<float>(now - entry.createdAt);
    const float fadeIn = std::clamp(age / 0.16f, 0.0f, 1.0f);
    const float fadeOut = std::clamp((entry.duration - age) / 0.30f, 0.0f, 1.0f);
    const float alpha = std::min(fadeIn, fadeOut);
    pushFont(TextRole::Small);
    const ImVec2 textSize = ImGui::CalcTextSize(entry.message.c_str(), nullptr, false, maxWidth - 52.0f);
    const float height = std::max(34.0f, textSize.y + 18.0f);
    const float width = std::min(maxWidth, textSize.x + 56.0f);
    const ImVec2 min(windowPos.x + windowSize.x - width - pad, y);
    const ImVec2 max(min.x + width, min.y + height);
    ImVec4 accent = t.color.info;
    const char* icon = "info";
    if (entry.kind == ToastKind::Success) {
      accent = t.color.success;
      icon = "circle-check";
    } else if (entry.kind == ToastKind::Warning) {
      accent = t.color.warning;
      icon = "alert-triangle";
    } else if (entry.kind == ToastKind::Danger) {
      accent = t.color.danger;
      icon = "alert-circle";
    }
    drawShadow(draw, min, max, radius(Radius::M), alpha);
    drawRoundedRect(draw, min, max, radius(Radius::M), col(t.color.surfaceRaised, 0.98f * alpha),
                    col(withAlpha(accent, 0.45f * alpha)), 1.0f);
    draw->AddRectFilled(min, ImVec2(min.x + 3.0f, max.y), col(accent, alpha), radius(Radius::M),
                        ImDrawFlags_RoundCornersLeft);
    drawIcon(draw, icon, ImVec2(min.x + 22.0f, min.y + height * 0.5f), 15.0f, col(accent, alpha));
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                  ImVec2(min.x + 38.0f, min.y + (height - textSize.y) * 0.5f),
                  col(t.color.text, alpha), entry.message.c_str(), nullptr, maxWidth - 52.0f);
    popFont();
    y += height + space(Space::S);
  }
}

// ─── Actions ────────────────────────────────────────────────────────────────


namespace {

const ElementNode* findFormElement(const Value& value, const std::string& name) {
  if (value.isNull() || value.isInvalid()) return nullptr;
  if (value.tag() == Value::Tag::Array) {
    for (const auto& item : value.asArray())
      if (const ElementNode* found = findFormElement(item, name)) return found;
    return nullptr;
  }
  const ElementNode* element = asElement(value);
  if (!element) return nullptr;
  if (element->typeName == "Form" && propString(*element, "name") == name) return element;
  for (const auto& kv : element->props)
    if (const ElementNode* found = findFormElement(kv.second, name)) return found;
  return nullptr;
}

} // namespace

bool ImGuiRenderer::validateForm(const std::string& formName) {
  if (!impl_->runtime || formName.empty()) return true;
  const ElementNode* formElement = findFormElement(impl_->runtime->tree(), formName);
  if (!formElement) return true;
  FormState& state = form(formName);
  bool valid = true;
  std::vector<const ElementNode*> controls;
  if (const Value* fields = propOf(*formElement, "fields")) collectFields(*fields, controls);
  NodeCtx ctx;
  ctx.formName = formName;
  for (const ElementNode* control : controls) {
    if (!control) continue;
    const Value* inputValue = propOf(*control, "input");
    const ElementNode* input = inputValue ? asElement(*inputValue) : nullptr;
    if (!input) continue;
    const std::string fieldName = propString(*input, "name");
    if (fieldName.empty()) continue;
    const Value value = readBound(ctx, *input, "value", Value::null());
    const std::string error = validateField(*input, value);
    FormFieldState& fieldState = state.fields[fieldName];
    fieldState.value = value;
    fieldState.error = error;
    if (!error.empty()) valid = false;
  }
  state.submitted = true;
  return valid;
}

void ImGuiRenderer::triggerAction(const Value& plan, const std::string& label) {
  if (!impl_->runtime) return;
  impl_->triggers.push_back(Impl::PendingTrigger{plan, label, impl_->activeFormName});
}

bool ImGuiRenderer::typeInto(const std::string& statementId, const std::string& text) {
  if (!impl_->runtime) return false;
  const Located located = locateElement(impl_->runtime->tree(), statementId, nullptr, std::string());
  if (!located) return false;
  const ElementNode& element = *located.node;
  NodeCtx ctx;
  ctx.formName = located.formName;
  ctx.statementId = statementId;
  if (isBound(element, "value")) {
    const Value* value = propOf(element, "value");
    auto binding = value->asBinding();
    if (binding && store()) store()->set(binding->target, Value::string(text));
  } else {
    const std::string fieldName = propString(element, "name");
    if (fieldName.empty()) return false;
    if (!located.formName.empty())
      form(located.formName).fields[fieldName].value = Value::string(text);
    impl_->runtime->setFieldValue(located.formName, element.typeName, fieldName,
                                  Value::string(text));
  }
  impl_->runtime->render();
  return true;
}

void ImGuiRenderer::selectTab(const std::string& tabsIdPath, int index) {
  // Tabs keep their selection in the deferred measurement cache, keyed by the element's
  // stable id path; the same entry the Tabs widget writes when a tab is clicked. Mark it
  // as a user selection so the streaming follow-the-growth heuristic stops overriding it.
  setCachedMetric(tabsIdPath + ":tab", static_cast<float>(index));
  setCachedMetric(tabsIdPath + ":tab.user", 1.0f);
}

void ImGuiRenderer::click(const std::string& statementId) {
  std::string formName = impl_->activeFormName;
  if (impl_->runtime) {
    const Located located =
        locateElement(impl_->runtime->tree(), statementId, nullptr, std::string());
    if (located.form && !located.formName.empty()) {
      formName = located.formName;
      const std::string variant = propString(*located.node, "variant", "primary");
      if (variant == "primary" && !validateForm(located.formName)) {
        toast("Please fix the highlighted fields", ToastKind::Warning);
        return;
      }
      // The runtime resolves Buttons by statement id; a Form's fields are not part of the
      // Button walk, so form submissions run through the same action-plan entry point the
      // card blocks use (which carries the form name into the emitted event).
      const Value* action = propOf(*located.node, "action");
      impl_->triggers.push_back(Impl::PendingTrigger{
          action ? *action : Value::null(), propString(*located.node, "label", statementId),
          located.formName});
      return;
    }
  }
  impl_->clicks.emplace_back(statementId, formName);
}

// Applies queued bindings and clicks after traversal so no tree pointer is invalidated
// while widgets still hold it.
static void flushInteractions(ImGuiRenderer& renderer, ImGuiRenderer::Impl& impl) {
  if (impl.writes.empty() && impl.clicks.empty() && impl.triggers.empty()) return;
  openui::Runtime& runtime = renderer.runtime();
  for (auto& write : impl.writes) {
    if (!write.binding.empty()) {
      runtime.store().set(write.binding, write.value);
    } else if (!write.field.empty()) {
      runtime.setFieldValue(write.form, write.componentType, write.field, write.value);
    }
  }
  for (const auto& click : impl.clicks) {
    impl.activeFormName = click.second;
    runtime.click(click.first);
  }
  for (const auto& trigger : impl.triggers) {
    runtime.trigger(trigger.plan, trigger.label, trigger.form);
  }
  impl.activeFormName.clear();
  impl.writes.clear();
  impl.clicks.clear();
  impl.triggers.clear();
  runtime.settle();
}

// ─── Render ─────────────────────────────────────────────────────────────────

void ImGuiRenderer::renderTree(const Value& tree) {
  const float width = ImGui::GetContentRegionAvail().x;
  impl_->surfaceSeq = 0;
  pushWidth(width);
  NodeCtx root;
  root.idPath = "root";
  root.maxWidth = width;
  root.streaming = impl_->runtime ? (impl_->runtime->streaming() ||
                                    impl_->runtime->parseResult().meta.incomplete)
                                  : false;
  if (tree.isNull()) {
    text(TextRole::Small, "No program mounted.", tokens().color.textFaint);
  } else if (tree.tag() == Value::Tag::Element) {
    renderNode(tree, root, "root");
  } else {
    renderNode(tree, root, "0");
  }
  popWidth();
}

void ImGuiRenderer::render() {
  resetStats();
  if (!impl_->runtime) {
    text(TextRole::Small, "No runtime attached.", tokens().color.textFaint);
    drawToasts();
    return;
  }
  NodeCtx previous = impl_->current;
  renderTree(impl_->runtime->tree());
  impl_->current = previous;
  flushInteractions(*this, *impl_);
  drawToasts();
}

} // namespace openui::imgui_ui
