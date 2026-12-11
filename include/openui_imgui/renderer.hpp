// openui_imgui — renderer.hpp
// Renders an OpenUI Lang tree with Dear ImGui + ImPlot: a component registry, reactive
// two-way `$state` bindings, form validation, action dispatch, progressive streaming
// reveal, and toast notifications.
#pragma once

#include <imgui.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "openui_imgui/theme.hpp"
#include "openui_lang/evaluator.hpp"
#include "openui_lang/schema.hpp"
#include "openui_lang/value.hpp"

namespace openui::imgui_ui {

using openui::ElementNode;
using openui::Value;

// ─── Small prop helpers ─────────────────────────────────────────────────────

const Value* propOf(const ElementNode& element, const std::string& name);
std::string propString(const ElementNode& element, const std::string& name,
                       const std::string& fallback = std::string());
double propNumber(const ElementNode& element, const std::string& name, double fallback = 0.0);
bool propBool(const ElementNode& element, const std::string& name, bool fallback = false);
// ECMAScript-style string form of any value (numbers keep their JS formatting).
std::string displayText(const Value& value);
// Binding target (`$name`) when `value` is a two-way binding, else "".
std::string bindingTarget(const Value& value);
const ElementNode* asElement(const Value& value);

// ─── Toasts ─────────────────────────────────────────────────────────────────

enum class ToastKind { Info, Success, Warning, Danger };

struct Toast {
  std::string message;
  ToastKind kind = ToastKind::Info;
  double createdAt = 0.0;
  float duration = 3.0f;
};

// ─── Node context ───────────────────────────────────────────────────────────

// Identity + scope for one element. `idPath` is stable across frames (statement id and
// child indices), which keeps ImGui IDs, tab selections and chart hover state stable
// while a program streams.
struct NodeCtx {
  std::string idPath = "root";
  std::string statementId;
  std::string formName;
  bool streaming = false;
  int depth = 0;
  float maxWidth = 0.0f;
};

class ImGuiRenderer;

// Draws one element. The renderer has already pushed the element's stable ImGui ID.
using ComponentHandler = std::function<void(ImGuiRenderer&, const ElementNode&, const NodeCtx&)>;

// ─── Surface options (cards, popovers, code blocks) ─────────────────────────

struct SurfaceOptions {
  ImVec4 fill = ImVec4(0, 0, 0, 0);
  ImVec4 border = ImVec4(0, 0, 0, 0);
  float radius = -1.0f;   // < 0 -> Radius::L
  float padding = -1.0f;  // < 0 -> Space::L
  float width = 0.0f;     // 0 -> current content width
  float minHeight = 0.0f;
  bool shadow = false;
  bool sink = false; // recessed (sunk) surface instead of raised
};

// Host-provided texture resolution for Image components. Returning false keeps the
// procedural placeholder (offline / headless).
struct TextureInfo {
  ImTextureID id = 0;
  ImVec2 size = ImVec2(0, 0);
  ImVec2 uv0 = ImVec2(0, 0);
  ImVec2 uv1 = ImVec2(1, 1);
};
using TextureProvider = std::function<bool(const std::string& src, TextureInfo& out)>;

// Form field catalogue shared by the form widgets.
struct FormFieldState {
  Value value;
  std::string error;
  bool touched = false;
};

struct FormState {
  std::string name;
  std::map<std::string, FormFieldState> fields;
  bool submitted = false;
};

// ─── Renderer ───────────────────────────────────────────────────────────────

class ImGuiRenderer {
public:
  ImGuiRenderer();
  explicit ImGuiRenderer(const openui::LibrarySpec& spec);
  ~ImGuiRenderer();

  ImGuiRenderer(const ImGuiRenderer&) = delete;
  ImGuiRenderer& operator=(const ImGuiRenderer&) = delete;

  // ── Library + runtime ──
  void setLibrary(const openui::LibrarySpec& spec);
  const openui::LibrarySpec& library() const;
  openui::Runtime& runtime();
  bool hasRuntime() const;
  // Mounts `program` on the owned (or attached) runtime. Returns false when parsing
  // produced errors that prevented a root element.
  bool mountProgram(const std::string& program);
  bool updateProgram(const std::string& program, bool streaming);
  // Hosts that own a Runtime may attach it instead of using mountProgram().
  void attachRuntime(openui::Runtime& runtime);
  void detachRuntime();

  // ── Registry ──
  void registerComponent(const std::string& name, ComponentHandler handler,
                         const std::string& category = "general");
  bool hasComponent(const std::string& name) const;
  // A data descriptor is a registered component whose element is consumed by its parent
  // (a Series inside BarChart, a Col inside Table, ...) rather than drawn standalone.
  void markDataDescriptor(const std::string& name);
  bool isDataDescriptor(const std::string& name) const;
  void unregisterComponent(const std::string& name);
  std::vector<std::string> registeredComponents() const;
  std::string componentCategory(const std::string& name) const;
  void registerStandardComponents();

  // ── Rendering ──
  // Draws the mounted tree at the current cursor position.
  void render();
  // Draws an arbitrary evaluated tree (used by hosts and tests).
  void renderTree(const Value& tree);
  // Drawn by render(); public so hosts can paint toasts in their own overlay.
  void drawToasts();
  // Draws the stack of transient action feedback (also used for clipboard copies).
  void toast(const std::string& message, ToastKind kind = ToastKind::Info,
             float seconds = 3.0f);
  const std::vector<Toast>& toasts() const;
  void clearToasts();

  // ── Interaction (also driven by the coverage test) ──
  void click(const std::string& statementId);
  // Runs an action plan carried by a card block, list row or icon button.
  void triggerAction(const Value& plan, const std::string& label = std::string());
  bool typeInto(const std::string& statementId, const std::string& text);
  // Programmatic tab selection: pass the Tabs element's NodeCtx::idPath.
  void selectTab(const std::string& tabsIdPath, int index);

  // ── Callbacks ──
  void onToAssistant(std::function<void(const std::string&)> handler);
  void onOpenUrl(std::function<void(const std::string&)> handler);
  void onCustomAction(std::function<void(const std::string&, const Value&)> handler);
  void onActionEvent(std::function<void(const openui::ActionEvent&)> handler);
  // Widget-triggered navigation/message shortcuts (source links, follow-up items).
  void openExternal(const std::string& url);
  void sendToAssistant(const std::string& message);

  // ── Images ──
  void setTextureProvider(TextureProvider provider);
  // Resolves `src` through the provider; false means "draw the procedural placeholder".
  bool textureFor(const std::string& src, TextureInfo& out) const;

  // ── Streaming UX ──
  void setStreamingReveal(bool enabled);
  void setRevealDuration(float seconds);
  bool streamingReveal() const;

  // ── Theming ──
  void setThemeMode(ThemeMode mode);
  ThemeMode themeMode() const;

  // ── Prop bindings shared by the widgets ──
  // Current value of a bindable prop: the store behind a `$binding`, else the form-scoped
  // field, else the literal prop value, else `fallback`.
  Value readBound(const NodeCtx& ctx, const ElementNode& element, const std::string& prop,
                  const Value& fallback = Value::null());
  bool isBound(const ElementNode& element, const std::string& prop) const;
  // Writes a bindable prop (binding target, form field, or page-level field) and schedules
  // a re-render after the current frame.
  void writeBound(const NodeCtx& ctx, const ElementNode& element, const std::string& prop,
                  const Value& value);
  openui::Store* store();

  // ── Forms ──
  FormState& form(const std::string& name);
  FormFieldState* field(const std::string& formName, const std::string& fieldName);
  void setFieldError(const std::string& formName, const std::string& fieldName,
                     const std::string& error);
  void clearFieldError(const std::string& formName, const std::string& fieldName);
  // Validates one field element's `rules` prop against `value`; returns the message.
  std::string validateField(const ElementNode& fieldElement, const Value& value) const;
  // Validates every field of the named Form and stores per-field errors; true when valid.
  bool validateForm(const std::string& formName);

  // ── Layout helpers ──
  float contentWidth() const;
  void pushWidth(float width);
  void popWidth();
  // Deferred measurement cache: last frame's height of a row/cell, keyed by idPath.
  float cachedMetric(const std::string& key, float fallback = 0.0f) const;
  void setCachedMetric(const std::string& key, float value);
  // Height a row cell settled on last frame. The first surface opened inside the cell pads
  // itself to that height so sibling cards share one bottom edge.
  void pushRowCellHeight(float height);
  void popRowCellHeight();

  // ── Children traversal (used by every container widget) ──
  void renderNode(const Value& value, const NodeCtx& parent, const std::string& slot);
  void renderChildren(const Value& children, const NodeCtx& parent, Space gap = Space::M);

  // ── Surfaces + primitives shared by the widgets ──
  void beginSurface(const NodeCtx& ctx, const SurfaceOptions& options);
  void endSurface();
  ImDrawList* drawList() const;

  void text(TextRole role, const std::string& value, const ImVec4& color);
  void textWrapped(TextRole role, const std::string& value, const ImVec4& color);
  void textLink(const std::string& value, const std::function<void()>& onClick);
  // A muted section label in small caps style (used by EntityList/Form header rows).
  void caption(const std::string& value);
  void spacer(Space amount);
  void divider(bool vertical = false);
  void badge(const std::string& value, const ImVec4& fg, const ImVec4& bg,
             float fontSize = 0.0f);
  // Primary/secondary/tertiary button matching the OpenUI Button variants.
  bool button(const std::string& label, const std::string& variant, const std::string& type,
              const std::string& size, const std::string& iconName = std::string(),
              float width = 0.0f);
  bool iconOnlyButton(const std::string& id, const std::string& iconName,
                      const std::string& variant, float size, bool circle);
  void tooltip(const std::string& text);
  void hoverHighlight(ImVec2 min, ImVec2 max, float rounding);
  void drawChevron(ImVec2 center, float size, bool expanded, const ImVec4& color);

  // ── Stats (used by the coverage test) ──
  int renderedElements() const;
  int unresolvedElements() const;
  // Element types visited by the last traversal (including data-only descriptors such as
  // Series or Col that a parent chart/table consumes instead of drawing directly).
  const std::map<std::string, int>& seenComponents() const;
  int parseErrorCount() const;
  void resetStats();

  struct Impl;

private:
  std::unique_ptr<Impl> impl_;
};

// ─── Standard library ───────────────────────────────────────────────────────

// The 82 `openuiLibrary` components with their exact positional prop order and bindable
// flags, plus generated signatures/descriptions for the prompt builder.
openui::LibrarySpec standardLibrary();
// The 84 `openuiChatLibrary` components (chat root is Card: no Stack, no Modal).
openui::LibrarySpec chatLibrary();
// Union of both: the 86-component library used by this renderer (root = Stack).
openui::LibrarySpec fullStandardLibrary();
// Prompt options (examples, additional rules) matching the React library.
openui::PromptOptions standardPromptOptions();

// ─── Widget registration (one module per component family) ──────────────────
namespace detail {
void registerLayoutWidgets(ImGuiRenderer& renderer);
void registerContentWidgets(ImGuiRenderer& renderer);
void registerFormWidgets(ImGuiRenderer& renderer);
void registerDataWidgets(ImGuiRenderer& renderer);
void registerChartWidgets(ImGuiRenderer& renderer);
} // namespace detail

} // namespace openui::imgui_ui
