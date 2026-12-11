// openui_imgui — widgets_forms.cpp
// Form container, fields, inputs, selection controls, slider, date picker, buttons, chips,
// option cards and follow-up suggestions. All bindable props go through the runtime store.
#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

#include "openui_imgui/icons.hpp"
#include "openui_imgui/renderer.hpp"
#include "openui_imgui/theme.hpp"
#include "widget_helpers.hpp"

namespace openui::imgui_ui {
namespace {

using detail::asList;
using detail::asStrings;
using detail::enumProp;
using detail::formatNumber;
using detail::spaceFromName;

// ─── Field plumbing ─────────────────────────────────────────────────────────

struct FieldFrame {
  bool error = false;
  float paddingX = 10.0f;
  float paddingY = 7.0f;
};

void pushFieldStyle(const FieldFrame& frame) {
  const DesignTokens& t = tokens();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(frame.paddingX, frame.paddingY));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius(Radius::S));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, t.color.surfaceSunk);
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, t.color.surfaceAlt);
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, t.color.surfaceAlt);
  ImGui::PushStyleColor(ImGuiCol_Border, frame.error ? t.color.danger : t.color.border);
  ImGui::PushStyleColor(ImGuiCol_Text, t.color.text);
  ImGui::PushStyleColor(ImGuiCol_TextDisabled, t.color.textFaint);
}

void popFieldStyle() {
  ImGui::PopStyleColor(6);
  ImGui::PopStyleVar(3);
}

std::string fieldName(const ElementNode& element) { return propString(element, "name"); }

std::string fieldError(ImGuiRenderer& renderer, const NodeCtx& ctx,
                       const ElementNode& element) {
  const std::string name = fieldName(element);
  if (name.empty() || ctx.formName.empty()) return std::string();
  const FormFieldState* state = renderer.field(ctx.formName, name);
  return state ? state->error : std::string();
}

Value defaultValueOf(const ElementNode& element, const char* prop, const Value& fallback) {
  const Value* value = propOf(element, prop);
  if (value && !value->isNull()) return *value;
  return fallback;
}

void commitValue(ImGuiRenderer& renderer, const NodeCtx& ctx, const ElementNode& element,
                 const Value& value) {
  renderer.writeBound(ctx, element, "value", value);
}

// ─── Buttons ────────────────────────────────────────────────────────────────

void buttonWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::string label = propString(element, "label", "Button");
  const std::string variant = enumProp(element, "variant", "primary");
  const std::string type = enumProp(element, "type", "normal");
  const std::string size = enumProp(element, "size", "medium");
  if (renderer.button(label, variant, type, size)) {
    if (!ctx.statementId.empty()) renderer.click(ctx.statementId);
  }
}

void buttonsWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* buttonsValue = propOf(element, "buttons");
  if (!buttonsValue) return;
  const std::vector<Value> buttons = asList(*buttonsValue);
  if (buttons.empty()) return;
  const bool row = enumProp(element, "direction", "row") != "column";
  const float gap = space(Space::S);
  if (row) {
    const float startY = ImGui::GetCursorScreenPos().y;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    float x = start.x;
    float lineHeight = 0.0f;
    for (size_t index = 0; index < buttons.size(); index++) {
      ImGui::PushID(static_cast<int>(index));
      const float width = std::min(renderer.contentWidth(), detail::intrinsicWidth(renderer, buttons[index]));
      ImGui::SetCursorScreenPos(ImVec2(x, startY));
      renderer.pushWidth(std::max(64.0f, width));
      renderer.renderNode(buttons[index], ctx, "button." + std::to_string(index));
      renderer.popWidth();
      lineHeight = std::max(lineHeight, ImGui::GetItemRectSize().y);
      x += std::max(64.0f, width) + gap;
      ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, startY + lineHeight));
    ImGui::Dummy(ImVec2(renderer.contentWidth(), 0.0f));
    return;
  }
  for (size_t index = 0; index < buttons.size(); index++) {
    if (index > 0) renderer.spacer(Space::S);
    renderer.renderNode(buttons[index], ctx, "button." + std::to_string(index));
  }
}

void iconButtonWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::string name = propString(element, "name");
  std::string iconName;
  std::string iconCategory;
  if (const Value* iconValue = propOf(element, "icon")) {
    if (const ElementNode* icon = asElement(*iconValue)) {
      iconName = propString(*icon, "name");
      iconCategory = propString(*icon, "category");
    }
  }
  const std::string variant = enumProp(element, "variant", "tertiary");
  const std::string sizeName = enumProp(element, "size", "medium");
  const float size = sizeName == "extra-small" ? 24.0f
                     : sizeName == "small"   ? 28.0f
                     : sizeName == "large"   ? 40.0f
                                             : 32.0f;
  const bool circle = enumProp(element, "shape", "square") == "circle";
  const std::string id = "icon-button:" + (name.empty() ? std::string("action") : name);
  const std::string resolvedIcon = resolveIconName(iconName, iconCategory);
  if (renderer.iconOnlyButton(id, resolvedIcon, variant, size, circle)) {
    const Value* action = propOf(element, "action");
    if (action && openui::isActionPlan(*action)) renderer.triggerAction(*action, name);
    else if (!ctx.statementId.empty()) renderer.click(ctx.statementId);
  }
  if (!name.empty()) renderer.tooltip(name);
}

// ─── Inputs ─────────────────────────────────────────────────────────────────

void inputWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string name = fieldName(element);
  const std::string placeholder = propString(element, "placeholder");
  const std::string type = enumProp(element, "type", "text");
  const std::string error = fieldError(renderer, ctx, element);
  const Value current = renderer.readBound(ctx, element, "value", Value::string(""));
  std::string text = current.isNull() ? std::string() : displayText(current);

  pushFieldStyle(FieldFrame{!error.empty()});
  ImGui::SetNextItemWidth(renderer.contentWidth());
  if (!name.empty() && !ctx.formName.empty())
    ImGui::PushID((ctx.formName + "/" + name).c_str());
  else if (!name.empty())
    ImGui::PushID(name.c_str());

  bool changed = false;
  if (type == "password") {
    char buffer[512];
    std::snprintf(buffer, sizeof(buffer), "%s", text.c_str());
    if (ImGui::InputTextWithHint("##input", placeholder.c_str(), buffer, sizeof(buffer),
                                 ImGuiInputTextFlags_Password)) {
      text = buffer;
      changed = true;
    }
  } else {
    ImGuiInputTextFlags flags = 0;
    if (type == "number") flags |= ImGuiInputTextFlags_CharsDecimal;
    if (type == "email") flags |= ImGuiInputTextFlags_NoHorizontalScroll;
    if (ImGui::InputTextWithHint("##input", placeholder.c_str(), &text, flags)) changed = true;
  }
  if (!name.empty()) ImGui::PopID();
  popFieldStyle();
  if (changed) commitValue(renderer, ctx, element, Value::string(text));
  (void)t;
}

void textAreaWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::string name = fieldName(element);
  const std::string placeholder = propString(element, "placeholder");
  const int rows = std::max(2, static_cast<int>(propNumber(element, "rows", 4)));
  const std::string error = fieldError(renderer, ctx, element);
  const Value current = renderer.readBound(ctx, element, "value", Value::string(""));
  std::string text = current.isNull() ? std::string() : displayText(current);

  pushFieldStyle(FieldFrame{!error.empty(), 10.0f, 8.0f});
  ImGui::SetNextItemWidth(renderer.contentWidth());
  if (!name.empty()) ImGui::PushID(name.c_str());
  const ImVec2 size(renderer.contentWidth(), lineHeight(TextRole::Body) * static_cast<float>(rows) + 12.0f);
  bool changed = ImGui::InputTextMultiline("##textarea", &text, size);
  if (!name.empty()) ImGui::PopID();
  popFieldStyle();
  // Placeholder hint under the field when empty (InputTextMultiline has no hint).
  if (text.empty() && !placeholder.empty()) {
    const ImVec2 origin = ImGui::GetItemRectMin();
    renderer.drawList()->AddText(ImVec2(origin.x + 9.0f, origin.y + 8.0f),
                                 col(tokens().color.textFaint), placeholder.c_str());
  }
  if (changed) commitValue(renderer, ctx, element, Value::string(text));
}

// ─── Select ─────────────────────────────────────────────────────────────────

std::vector<std::pair<std::string, std::string>> selectOptions(const ElementNode& element) {
  std::vector<std::pair<std::string, std::string>> options;
  const Value* items = propOf(element, "items");
  if (!items) return options;
  for (const auto& item : asList(*items)) {
    const ElementNode* option = asElement(item);
    if (!option) continue;
    const std::string value =
        propString(*option, "value", propString(*option, "name", propString(*option, "label")));
    const std::string label = propString(*option, "label", value);
    options.emplace_back(value, label);
  }
  return options;
}

void selectWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string name = fieldName(element);
  const std::string placeholder = propString(element, "placeholder", "Select...");
  const std::string error = fieldError(renderer, ctx, element);
  const Value current = renderer.readBound(ctx, element, "value", Value::null());
  const std::string selectedValue = current.isNull() ? std::string() : displayText(current);
  const auto options = selectOptions(element);
  std::string display = placeholder;
  for (const auto& option : options)
    if (option.first == selectedValue) display = option.second;

  pushFieldStyle(FieldFrame{!error.empty()});
  ImGui::SetNextItemWidth(renderer.contentWidth());
  if (!name.empty()) ImGui::PushID(name.c_str());
  bool changed = false;
  if (ImGui::BeginCombo("##select", display.c_str())) {
    for (const auto& option : options) {
      const bool selected = option.first == selectedValue;
      if (ImGui::Selectable(option.second.c_str(), selected)) {
        commitValue(renderer, ctx, element, Value::string(option.first));
        changed = true;
      }
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  if (!name.empty()) ImGui::PopID();
  popFieldStyle();

  // Chevron on the right edge.
  const ImVec2 rectMin = ImGui::GetItemRectMin();
  const ImVec2 rectMax = ImGui::GetItemRectMax();
  drawIcon(renderer.drawList(), "chevron-down",
           ImVec2(rectMax.x - 14.0f, (rectMin.y + rectMax.y) * 0.5f), 12.0f, col(t.color.textMuted));
  (void)changed;
}

void selectItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  renderer.text(TextRole::Body, propString(element, "label", propString(element, "value")),
                tokens().color.text);
}

// ─── Checkboxes, radios, switches ───────────────────────────────────────────

bool checkboxRow(ImGuiRenderer& renderer, const std::string& id, bool checked,
                 const std::string& label, const std::string& description) {
  const DesignTokens& t = tokens();
  pushFont(TextRole::Body);
  const float labelHeight = lineHeight(TextRole::Body);
  popFont();
  pushFont(TextRole::Small);
  const float descriptionHeight = description.empty() ? 0.0f : lineHeight(TextRole::Small) + 2.0f;
  popFont();
  const float height = std::max(24.0f, labelHeight + descriptionHeight + 4.0f);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  ImGui::InvisibleButton(id.c_str(), ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  ImDrawList* draw = renderer.drawList();
  const float boxSize = 18.0f;
  const ImVec2 boxMin(origin.x, origin.y + 2.0f);
  const ImVec2 boxMax(boxMin.x + boxSize, boxMin.y + boxSize);
  drawRoundedRect(draw, boxMin, boxMax, 4.0f, col(checked ? t.color.accent : t.color.surfaceSunk),
                  col(checked ? t.color.accent : (hovered ? t.color.borderStrong : t.color.border)),
                  1.0f);
  if (checked) drawIcon(draw, "check", ImVec2((boxMin.x + boxMax.x) * 0.5f, (boxMin.y + boxMax.y) * 0.5f),
                        13.0f, col(t.color.accentText), 2.0f);
  const float textX = boxMax.x + space(Space::S);
  draw->AddText(font(TextRole::Body), lineHeight(TextRole::Body),
                ImVec2(textX, origin.y + 1.0f), col(t.color.text), label.c_str());
  if (!description.empty())
    draw->AddText(font(TextRole::Small), lineHeight(TextRole::Small),
                  ImVec2(textX, origin.y + labelHeight + 3.0f), col(t.color.textMuted),
                  description.c_str());
  return clicked;
}

bool radioRow(ImGuiRenderer& renderer, const std::string& id, bool checked,
              const std::string& label, const std::string& description) {
  const DesignTokens& t = tokens();
  const float labelHeight = lineHeight(TextRole::Body);
  const float descriptionHeight = description.empty() ? 0.0f : lineHeight(TextRole::Small) + 2.0f;
  const float height = std::max(24.0f, labelHeight + descriptionHeight + 4.0f);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  ImGui::InvisibleButton(id.c_str(), ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  ImDrawList* draw = renderer.drawList();
  const ImVec2 center(origin.x + 9.0f, origin.y + 10.0f);
  draw->AddCircle(center, 8.5f, col(checked ? t.color.accent
                                             : (hovered ? t.color.borderStrong : t.color.border)),
                  0, 1.5f);
  if (checked) draw->AddCircleFilled(center, 4.0f, col(t.color.accent));
  const float textX = origin.x + 24.0f;
  draw->AddText(font(TextRole::Body), lineHeight(TextRole::Body),
                ImVec2(textX, origin.y + 1.0f), col(t.color.text), label.c_str());
  if (!description.empty())
    draw->AddText(font(TextRole::Small), lineHeight(TextRole::Small),
                  ImVec2(textX, origin.y + labelHeight + 3.0f), col(t.color.textMuted),
                  description.c_str());
  return clicked;
}

bool switchRow(ImGuiRenderer& renderer, const std::string& id, const std::string& key,
               bool checked, const std::string& label, const std::string& description,
               bool disabled = false) {
  const DesignTokens& t = tokens();
  const float labelHeight = lineHeight(TextRole::Body);
  const float descriptionHeight = description.empty() ? 0.0f : lineHeight(TextRole::Small) + 2.0f;
  const float height = std::max(28.0f, labelHeight + descriptionHeight + 6.0f);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  ImGui::InvisibleButton(id.c_str(), ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered() && !disabled;
  const bool clicked = ImGui::IsItemClicked() && !disabled;

  float position = renderer.cachedMetric(key, checked ? 1.0f : 0.0f);
  position += ((checked ? 1.0f : 0.0f) - position) * 0.35f;
  renderer.setCachedMetric(key, position);

  ImDrawList* draw = renderer.drawList();
  const float trackW = t.toggleWidth;
  const float trackH = t.toggleHeight;
  const ImVec2 trackMin(origin.x + width - trackW, origin.y + (height - trackH) * 0.5f);
  const ImVec2 trackMax(trackMin.x + trackW, trackMin.y + trackH);
  const ImVec4 onTrack = disabled ? mix(t.color.surfaceSunk, t.color.accent, 0.35f) : t.color.accent;
  const ImVec4 track = mix(t.color.surfaceSunk, onTrack, position);
  drawRoundedRect(draw, trackMin, trackMax, trackH * 0.5f, col(track),
                  col(position > 0.5f ? track : (hovered ? t.color.borderStrong : t.color.border)),
                  1.0f);
  const float knobX = trackMin.x + 3.0f + position * (trackW - trackH);
  draw->AddCircleFilled(ImVec2(knobX + trackH * 0.5f - 3.0f, (trackMin.y + trackMax.y) * 0.5f),
                        (trackH - 6.0f) * 0.5f,
                        col(disabled ? t.color.textFaint : t.color.surface));

  // Label + description sit to the left of the track, matching SwitchItem.
  const float contentWidth = std::max(20.0f, width - trackW - space(Space::S));
  const float contentHeight = labelHeight + descriptionHeight;
  float textY = origin.y + (height - contentHeight) * 0.5f + 1.0f;
  draw->AddText(font(TextRole::Body), lineHeight(TextRole::Body), ImVec2(origin.x, textY),
                col(disabled ? t.color.textFaint : t.color.text), label.c_str());
  if (!description.empty()) {
    textY += labelHeight;
    draw->AddText(font(TextRole::Small), lineHeight(TextRole::Small), ImVec2(origin.x, textY),
                  col(disabled ? t.color.textFaint : t.color.textMuted), description.c_str());
  }
  (void)contentWidth;
  return clicked;
}

Value checkboxValue(const ElementNode& element, const std::string& name, bool fallback) {
  const Value* items = propOf(element, "items");
  if (!items) return Value::boolean(fallback);
  for (const auto& item : asList(*items)) {
    const ElementNode* entry = asElement(item);
    if (!entry) continue;
    if (propString(*entry, "name") == name)
      return Value::boolean(propBool(*entry, "defaultChecked", propBool(*entry, "value", fallback)));
  }
  return Value::boolean(fallback);
}

void checkBoxGroupWidget(ImGuiRenderer& renderer, const ElementNode& element,
                         const NodeCtx& ctx) {
  const std::string name = fieldName(element);
  const Value current = renderer.readBound(ctx, element, "value", Value::object({}));
  Value next = current.tag() == Value::Tag::Object ? current : Value::object({});
  bool changed = false;
  const std::string error = fieldError(renderer, ctx, element);

  const std::vector<Value> items = asList(propOf(element, "items") ? *propOf(element, "items")
                                                                   : Value::null());
  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    if (!item) continue;
    const std::string itemName = propString(*item, "name", propString(*item, "label"));
    const Value stored = next.hasKey(itemName) ? next.get(itemName)
                                               : checkboxValue(element, itemName, false);
    const bool checked = openui::toBoolean(stored);
    ImGui::PushID(static_cast<int>(index));
    if (checkboxRow(renderer, "checkbox:" + itemName, checked,
                    propString(*item, "label", detail::humanize(itemName)),
                    propString(*item, "description"))) {
      next.set(itemName, Value::boolean(!checked));
      changed = true;
    }
    ImGui::PopID();
  }
  if (changed) commitValue(renderer, ctx, element, next);
  if (!error.empty()) {
    drawIcon(renderer.drawList(), "alert-circle",
             ImVec2(ImGui::GetCursorScreenPos().x + 7.0f, ImGui::GetCursorScreenPos().y + 7.0f),
             12.0f, col(tokens().color.danger));
    ImGui::Dummy(ImVec2(15.0f, 14.0f));
    ImGui::SameLine(0.0f, 2.0f);
    renderer.text(TextRole::XSmall, error, tokens().color.danger);
  }
  (void)name;
}

void checkBoxItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::string name = propString(element, "name");
  const std::string label = propString(element, "label", detail::humanize(name));
  const bool checked = openui::toBoolean(renderer.readBound(
      ctx, element, "value", Value::boolean(propBool(element, "defaultChecked", false))));
  ImGui::PushID((ctx.idPath + ":cb").c_str());
  if (checkboxRow(renderer, "checkbox", checked, label, propString(element, "description")))
    commitValue(renderer, ctx, element, Value::boolean(!checked));
  ImGui::PopID();
}

void radioGroupWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value current = renderer.readBound(ctx, element, "value",
                                           defaultValueOf(element, "defaultValue", Value::null()));
  const std::string selected = current.isNull() ? std::string() : displayText(current);
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    if (!item) continue;
    const std::string value = propString(*item, "value", propString(*item, "label"));
    ImGui::PushID(static_cast<int>(index));
    if (radioRow(renderer, "radio:" + value, value == selected,
                 propString(*item, "label", value), propString(*item, "description"))) {
      commitValue(renderer, ctx, element, Value::string(value));
    }
    ImGui::PopID();
  }
}

void radioItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const std::string label = propString(element, "label", propString(element, "value"));
  radioRow(renderer, "radio-item:" + label, propBool(element, "value", false), label,
           propString(element, "description"));
}

void switchGroupWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const Value current = renderer.readBound(ctx, element, "value", Value::object({}));
  Value next = current.tag() == Value::Tag::Object ? current : Value::object({});
  bool changed = false;
  const std::string variant = enumProp(element, "variant", "clear");
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  if (items.empty()) return;

  // "card" draws a bordered surface, "sunk" a recessed one; "clear" is bare rows.
  const bool framed = variant == "card" || variant == "sunk";
  if (framed) {
    SurfaceOptions options;
    options.padding = space(Space::M);
    options.radius = radius(Radius::M);
    options.fill = variant == "sunk" ? t.color.surfaceSunk : t.color.surfaceAlt;
    renderer.beginSurface(ctx, options);
  }
  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    if (!item) continue;
    if (index > 0) ImGui::Dummy(ImVec2(1.0f, 5.0f));
    const std::string itemName = propString(*item, "name", propString(*item, "label"));
    const bool checked = openui::toBoolean(
        next.hasKey(itemName) ? next.get(itemName) : checkboxValue(element, itemName, false));
    const bool disabled = propBool(*item, "disabled", false);
    ImGui::PushID(static_cast<int>(index));
    if (switchRow(renderer, "switch:" + itemName, ctx.idPath + ":sw:" + itemName, checked,
                  propString(*item, "label", detail::humanize(itemName)),
                  propString(*item, "description"), disabled)) {
      next.set(itemName, Value::boolean(!checked));
      changed = true;
    }
    ImGui::PopID();
  }
  if (framed) renderer.endSurface();
  if (changed) commitValue(renderer, ctx, element, next);
}

void switchItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::string name = propString(element, "name");
  const std::string label = propString(element, "label", detail::humanize(name));
  const bool checked = openui::toBoolean(renderer.readBound(
      ctx, element, "value", Value::boolean(propBool(element, "defaultChecked", false))));
  ImGui::PushID((ctx.idPath + ":sw").c_str());
  if (switchRow(renderer, "switch", ctx.idPath + ":sw", checked, label,
                propString(element, "description"), propBool(element, "disabled", false)))
    commitValue(renderer, ctx, element, Value::boolean(!checked));
  ImGui::PopID();
}

// ─── Slider ─────────────────────────────────────────────────────────────────

void sliderWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string variant = enumProp(element, "variant", "continuous");
  const double minimum = propNumber(element, "min", 0.0);
  const double maximum = propNumber(element, "max", 100.0);
  const double step = propNumber(element, "step", 0.0);
  const bool discrete = variant == "discrete" || step > 0.0;
  const std::string label = propString(element, "label");

  const Value stored = renderer.readBound(
      ctx, element, "value",
      defaultValueOf(element, "defaultValue", Value::array({Value::number(minimum)})));
  const std::vector<double> values = detail::asNumbers(stored);
  const double lower = std::min(minimum, maximum);
  const double upper = std::max(minimum, maximum);
  double value = std::clamp(values.empty() ? minimum : values.front(), lower, upper);

  // Header row: the label (when the program supplies one) on the left, the current value
  // always on the right. A slider bound to state reads as a control even without a label,
  // so the numeric readout is never dropped.
  {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const std::string shown = formatNumber(value, discrete && step >= 1.0 ? 0 : 1);
    if (!label.empty()) renderer.text(TextRole::SmallBold, label, t.color.textMuted);
    pushFont(TextRole::SmallBold);
    const float shownWidth = ImGui::CalcTextSize(shown.c_str()).x;
    popFont();
    ImGui::SetCursorScreenPos(
        ImVec2(origin.x + std::max(0.0f, renderer.contentWidth() - shownWidth), origin.y));
    renderer.text(TextRole::SmallBold, shown, t.color.text);
    ImGui::SetCursorScreenPos(
        ImVec2(origin.x, origin.y + lineHeight(TextRole::SmallBold) + 2.0f));
  }

  const float height = 26.0f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const float trackY = origin.y + height * 0.5f;
  const float trackLeft = origin.x + 8.0f;
  const float trackRight = origin.x + width - 8.0f;
  ImGui::InvisibleButton("slider", ImVec2(width, height));
  const bool active = ImGui::IsItemActive();
  const bool hovered = ImGui::IsItemHovered();
  bool changed = false;
  if (active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    const float mouseX = ImGui::GetIO().MousePos.x;
    const float fraction =
        std::clamp((mouseX - trackLeft) / std::max(1.0f, trackRight - trackLeft), 0.0f, 1.0f);
    double next = minimum + static_cast<double>(fraction) * (maximum - minimum);
    if (discrete && step > 0.0)
      next = minimum + std::round((next - minimum) / step) * step;
    next = std::clamp(next, std::min(minimum, maximum), std::max(minimum, maximum));
    if (std::fabs(next - value) > 1e-9) {
      value = next;
      changed = true;
    }
  }

  ImDrawList* draw = renderer.drawList();
  const float fraction =
      static_cast<float>((value - minimum) / ((maximum - minimum) == 0.0 ? 1.0 : (maximum - minimum)));
  draw->AddRectFilled(ImVec2(trackLeft, trackY - 2.0f), ImVec2(trackRight, trackY + 2.0f),
                      col(t.color.surfaceSunk), 2.0f);
  draw->AddRectFilled(ImVec2(trackLeft, trackY - 2.0f),
                      ImVec2(trackLeft + (trackRight - trackLeft) * fraction, trackY + 2.0f),
                      col(t.color.accent), 2.0f);
  if (discrete && step > 0.0 && step < (maximum - minimum)) {
    const int ticks = static_cast<int>(std::floor((maximum - minimum) / step));
    if (ticks > 0 && ticks <= 40) {
      for (int i = 0; i <= ticks; i++) {
        const float x = trackLeft + (trackRight - trackLeft) * static_cast<float>(i) /
                                        static_cast<float>(ticks);
        draw->AddCircleFilled(ImVec2(x, trackY), 1.6f, col(t.color.borderStrong));
      }
    }
  }
  const float thumbX = trackLeft + (trackRight - trackLeft) * fraction;
  draw->AddCircleFilled(ImVec2(thumbX, trackY), hovered || active ? 9.0f : 8.0f,
                        col(t.color.surfaceRaised));
  draw->AddCircleFilled(ImVec2(thumbX, trackY), 6.0f, col(t.color.accent));
  draw->AddCircle(ImVec2(thumbX, trackY), 8.0f, col(t.color.accent, 0.5f), 0, 1.0f);

  if (changed) {
    commitValue(renderer, ctx, element,
                Value::array({Value::number(value)}));
  }
}

// ─── DatePicker ─────────────────────────────────────────────────────────────

int64_t daysFromCivil(int year, int month, int day) {
  year -= month <= 2;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
  const unsigned dayOfYear =
      static_cast<unsigned>((153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1);
  const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(dayOfEra) - 719468;
}

void civilFromDays(int64_t days, int& year, int& month, int& day) {
  days += 719468;
  const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  const unsigned dayOfEra = static_cast<unsigned>(days - era * 146097);
  const unsigned yearOfEra =
      (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
  const int y = static_cast<int>(yearOfEra) + static_cast<int>(era) * 400;
  const unsigned dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
  const unsigned mp = (5 * dayOfYear + 2) / 153;
  day = static_cast<int>(dayOfYear - (153 * mp + 2) / 5 + 1);
  month = static_cast<int>(mp + (mp < 10 ? 3 : -9));
  year = y + (month <= 2 ? 1 : 0);
}

std::string formatDate(int year, int month, int day) {
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", year, month, day);
  return buffer;
}

bool parseDate(const std::string& text, int& year, int& month, int& day) {
  if (text.size() < 10) return false;
  if (std::sscanf(text.c_str(), "%d-%d-%d", &year, &month, &day) != 3) return false;
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

int64_t todayDays() {
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &now);
#else
  gmtime_r(&now, &tm);
#endif
  return daysFromCivil(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

const char* kMonthNames[] = {"January", "February", "March",     "April",   "May",      "June",
                             "July",    "August",   "September", "October", "November", "December"};

void datePickerWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string mode = enumProp(element, "mode", "single");
  const bool range = mode == "range";
  const std::string error = fieldError(renderer, ctx, element);
  const Value stored = renderer.readBound(ctx, element, "value", Value::null());

  std::string startText;
  std::string endText;
  if (stored.tag() == Value::Tag::Array && !stored.asArray().empty()) {
    startText = displayText(stored.asArray()[0]);
    if (stored.asArray().size() > 1) endText = displayText(stored.asArray()[1]);
  } else if (!stored.isNull()) {
    startText = displayText(stored);
  }

  int startYear = 0, startMonth = 0, startDay = 0;
  const bool hasStart = parseDate(startText, startYear, startMonth, startDay);
  int endYear = 0, endMonth = 0, endDay = 0;
  const bool hasEnd = parseDate(endText, endYear, endMonth, endDay);

  // Field surface with calendar icon and formatted value.
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const float height = lineHeight(TextRole::Body) + 14.0f;
  ImGui::InvisibleButton("date-field", ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  ImDrawList* draw = renderer.drawList();
  drawRoundedRect(draw, origin, ImVec2(origin.x + width, origin.y + height), radius(Radius::S),
                  col(t.color.surfaceSunk),
                  col(error.empty() ? (hovered ? t.color.borderStrong : t.color.border)
                                    : t.color.danger),
                  1.0f);
  drawIcon(draw, "calendar", ImVec2(origin.x + 14.0f, origin.y + height * 0.5f), 14.0f,
           col(t.color.textMuted));
  std::string display;
  if (hasStart && hasEnd) display = startText + "  ->  " + endText;
  else if (hasStart) display = range ? startText + "  ->  pick end" : startText;
  else display = "Select a date";
  draw->AddText(ImVec2(origin.x + 28.0f, origin.y + (height - lineHeight(TextRole::Body)) * 0.5f),
                col(hasStart ? t.color.text : t.color.textFaint), display.c_str());

  if (clicked) ImGui::OpenPopup(("date-popup##" + ctx.idPath).c_str());

  // Calendar popup.
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space(Space::M), space(Space::M)));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, t.color.surfaceRaised);
  ImGui::PushStyleColor(ImGuiCol_Border, t.color.border);
  if (ImGui::BeginPopup(("date-popup##" + ctx.idPath).c_str())) {
    const int64_t base = hasStart ? daysFromCivil(startYear, startMonth, startDay) : todayDays();
    int baseYear = 0, baseMonth = 0, baseDay = 0;
    civilFromDays(base, baseYear, baseMonth, baseDay);
    const std::string monthKey = ctx.idPath + ":month";
    int64_t monthIndex = static_cast<int64_t>(renderer.cachedMetric(
        monthKey, static_cast<float>(baseYear * 12 + (baseMonth - 1))));
    int shownYear = static_cast<int>(monthIndex / 12);
    int shownMonth = static_cast<int>(monthIndex % 12) + 1;
    if (shownMonth < 1 || shownMonth > 12) shownMonth = baseMonth;

    const float calendarWidth = 244.0f;
    // Month navigation.
    if (ImGui::Button("<##prev", ImVec2(26.0f, 24.0f))) monthIndex--;
    ImGui::SameLine();
    ImGui::TextUnformatted((std::string(kMonthNames[shownMonth - 1]) + " " +
                            std::to_string(shownYear))
                               .c_str());
    ImGui::SameLine(calendarWidth - 26.0f);
    if (ImGui::Button(">##next", ImVec2(26.0f, 24.0f))) monthIndex++;
    shownYear = static_cast<int>(monthIndex / 12);
    shownMonth = static_cast<int>(monthIndex % 12) + 1;
    if (shownMonth < 1) {
      shownMonth += 12;
      shownYear -= 1;
    }
    renderer.setCachedMetric(monthKey, static_cast<float>(monthIndex));

    // Weekday header.
    static const char* weekdays[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
    pushFont(TextRole::XSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, t.color.textFaint);
    const ImVec2 weekStart = ImGui::GetCursorScreenPos();
    for (int day = 0; day < 7; day++) {
      const ImVec2 cell(weekStart.x + static_cast<float>(day) * 32.0f, weekStart.y);
      renderer.drawList()->AddText(font(TextRole::XSmall), lineHeight(TextRole::XSmall),
                                   ImVec2(cell.x + 9.0f, cell.y), col(t.color.textFaint),
                                   weekdays[day]);
    }
    ImGui::PopStyleColor();
    popFont();
    ImGui::SetCursorScreenPos(ImVec2(weekStart.x, weekStart.y + lineHeight(TextRole::XSmall) + 4.0f));

    const int64_t firstDay = daysFromCivil(shownYear, shownMonth, 1);
    const int weekday = static_cast<int>((firstDay + 4) % 7); // 1970-01-01 was Thursday
    const int daysInMonth = static_cast<int>(daysFromCivil(
                                shownMonth == 12 ? shownYear + 1 : shownYear,
                                shownMonth == 12 ? 1 : shownMonth + 1, 1) - firstDay);
    const int64_t today = todayDays();
    int64_t selectedStart = hasStart ? daysFromCivil(startYear, startMonth, startDay) : -1;
    int64_t selectedEnd = hasEnd ? daysFromCivil(endYear, endMonth, endDay) : -1;
    const float pendingMetric =
        renderer.cachedMetric(ctx.idPath + ":pending", -1.0f);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 2.0f));
    int column = 0;
    for (int i = 0; i < weekday; i++) {
      ImGui::Dummy(ImVec2(30.0f, 26.0f));
      ImGui::SameLine(0.0f, 2.0f);
      column++;
    }
    for (int day = 1; day <= daysInMonth; day++) {
      const int64_t cell = daysFromCivil(shownYear, shownMonth, day);
      const bool isToday = cell == today;
      const bool isStart = cell == selectedStart;
      const bool isEnd = cell == selectedEnd;
      const bool inRange = selectedStart >= 0 && selectedEnd >= 0 && cell > selectedStart &&
                           cell < selectedEnd;
      const bool isPending = static_cast<int64_t>(pendingMetric) == cell;
      ImGui::PushID(day);
      ImGui::InvisibleButton("day", ImVec2(30.0f, 26.0f));
      const bool dayHovered = ImGui::IsItemHovered();
      const bool dayClicked = ImGui::IsItemClicked();
      const ImVec2 cellMin = ImGui::GetItemRectMin();
      const ImVec2 cellMax = ImGui::GetItemRectMax();
      if (isStart || isEnd || isPending)
        renderer.drawList()->AddRectFilled(cellMin, cellMax, col(t.color.accent), 5.0f);
      else if (inRange)
        renderer.drawList()->AddRectFilled(cellMin, cellMax, col(t.color.accentSoft), 5.0f);
      else if (dayHovered)
        renderer.drawList()->AddRectFilled(cellMin, cellMax, col(t.color.surfaceAlt), 5.0f);
      const ImVec4 textColor = (isStart || isEnd || isPending) ? t.color.accentText
                                : isToday ? t.color.accent
                                          : t.color.text;
      const std::string dayText = std::to_string(day);
      pushFont(TextRole::Small);
      const ImVec2 daySize = ImGui::CalcTextSize(dayText.c_str());
      renderer.drawList()->AddText(
          ImVec2(cellMin.x + (30.0f - daySize.x) * 0.5f, cellMin.y + (26.0f - daySize.y) * 0.5f),
          col(textColor), dayText.c_str());
      popFont();
      if (dayClicked) {
        const std::string iso = formatDate(shownYear, shownMonth, day);
        if (range) {
          if (selectedStart >= 0 && selectedEnd < 0 && cell != selectedStart) {
            const std::string startIso = formatDate(startYear, startMonth, startDay);
            std::vector<Value> pair;
            if (cell >= selectedStart) {
              pair = {Value::string(startIso), Value::string(iso)};
            } else {
              pair = {Value::string(iso), Value::string(startIso)};
            }
            commitValue(renderer, ctx, element, Value::array(std::move(pair)));
            renderer.setCachedMetric(ctx.idPath + ":pending", -1.0f);
          } else {
            commitValue(renderer, ctx, element, Value::array({Value::string(iso)}));
            renderer.setCachedMetric(ctx.idPath + ":pending", static_cast<float>(cell));
          }
        } else {
          commitValue(renderer, ctx, element, Value::string(iso));
        }
        ImGui::CloseCurrentPopup();
      }
      ImGui::PopID();
      column++;
      if (column % 7 != 0) ImGui::SameLine(0.0f, 2.0f);
    }
    ImGui::PopStyleVar();
    ImGui::EndPopup();
  }
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar();
}

// ─── Chips and option cards ─────────────────────────────────────────────────

std::vector<std::string> selectedValues(const Value& value, bool multiple) {
  std::vector<std::string> out;
  if (value.tag() == Value::Tag::Array) {
    for (const auto& item : value.asArray()) out.push_back(displayText(item));
  } else if (!value.isNull()) {
    out.push_back(displayText(value));
  }
  if (!multiple && out.size() > 1) out.resize(1);
  return out;
}

void chipsWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const bool multiple = enumProp(element, "type", "multiple") == "multiple";
  const Value current = renderer.readBound(ctx, element, "value",
                                           defaultValueOf(element, "defaultValue", Value::null()));
  std::vector<std::string> selected = selectedValues(current, multiple);
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float gap = space(Space::XS) + 2.0f;
  const float maxX = start.x + renderer.contentWidth();
  pushFont(TextRole::Small);
  const float height = ImGui::GetTextLineHeight() + 10.0f;
  float x = start.x;
  float y = start.y;
  bool changed = false;
  std::vector<std::string> next = selected;

  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    if (!item) continue;
    const std::string value = propString(*item, "value", propString(*item, "label"));
    const std::string label = propString(*item, "label", value);
    const bool disabled = propBool(*item, "disabled", false);
    const bool active = std::find(selected.begin(), selected.end(), value) != selected.end();
    std::string chipIcon;
    std::string chipCategory;
    if (const Value* icon = propOf(*item, "icon")) {
      if (const ElementNode* iconNode = asElement(*icon)) {
        chipIcon = propString(*iconNode, "name");
        chipCategory = propString(*iconNode, "category");
      }
    }
    const bool hasIcon = !chipIcon.empty() || !chipCategory.empty();
    const ImVec2 labelSize = ImGui::CalcTextSize(label.c_str());
    // Reserve a check slot when the chip is selected so the tick never lands on the label.
    const float checkWidth = active ? 17.0f : 0.0f;
    const float chipWidth = labelSize.x + 24.0f + (hasIcon ? 18.0f : 0.0f) + checkWidth;
    if (x > start.x && x + chipWidth > maxX) {
      x = start.x;
      y += height + gap;
    }
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(static_cast<int>(index));
    ImGui::InvisibleButton("chip", ImVec2(chipWidth, height));
    const bool hovered = ImGui::IsItemHovered() && !disabled;
    const bool clicked = ImGui::IsItemClicked() && !disabled;
    ImDrawList* draw = renderer.drawList();
    const ImVec4 fill = active ? t.color.accentSoft
                               : (hovered ? t.color.surfaceAlt : t.color.surfaceSunk);
    drawRoundedRect(draw, ImVec2(x, y), ImVec2(x + chipWidth, y + height), height * 0.5f,
                    col(fill), col(active ? t.color.accent : t.color.border), 1.0f);
    const ImVec4 color = disabled ? t.color.textFaint : (active ? t.color.accent : t.color.text);
    if (hasIcon)
      drawIcon(draw, resolveIconName(chipIcon, chipCategory), ImVec2(x + 15.0f, y + height * 0.5f),
               13.0f, col(color));
    draw->AddText(ImVec2(x + 12.0f + (hasIcon ? 18.0f : 0.0f), y + (height - labelSize.y) * 0.5f),
                  col(color), label.c_str());
    if (active)
      drawIcon(draw, "check", ImVec2(x + chipWidth - 11.0f, y + height * 0.5f), 10.0f,
               col(t.color.accent), 1.6f);
    ImGui::PopID();
    if (clicked) {
      changed = true;
      if (multiple) {
        auto it = std::find(next.begin(), next.end(), value);
        if (it == next.end()) next.push_back(value);
        else next.erase(it);
      } else {
        next.assign(1, value);
      }
    }
    x += chipWidth + gap;
  }
  popFont();
  ImGui::SetCursorScreenPos(ImVec2(start.x, y + height));
  ImGui::Dummy(ImVec2(renderer.contentWidth(), 0.0f));
  if (changed) {
    if (multiple) {
      std::vector<Value> values;
      for (const auto& value : next) values.push_back(Value::string(value));
      commitValue(renderer, ctx, element, Value::array(std::move(values)));
    } else {
      commitValue(renderer, ctx, element,
                  next.empty() ? Value::null() : Value::string(next.front()));
    }
  }
}

void chipItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const std::string label = propString(element, "label", propString(element, "value"));
  renderer.badge(label, tokens().color.accent, tokens().color.accentSoft);
}

void optionCardsWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const bool multiple = enumProp(element, "type", "single") == "multiple";
  const Value current = renderer.readBound(ctx, element, "value",
                                           defaultValueOf(element, "defaultValue", Value::null()));
  std::vector<std::string> selected = selectedValues(current, multiple);
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  if (items.empty()) return;
  const int columns = std::min(2, static_cast<int>(items.size()));
  const float gap = space(Space::S);
  const float cellWidth =
      (renderer.contentWidth() - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
  const ImVec2 start = ImGui::GetCursorScreenPos();
  float y = start.y;
  bool changed = false;
  std::vector<std::string> next = selected;

  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    if (!item) continue;
    const std::string value = propString(*item, "value", propString(*item, "title"));
    const bool disabled = propBool(*item, "disabled", false);
    const bool active = std::find(selected.begin(), selected.end(), value) != selected.end();
    const int column = static_cast<int>(index) % columns;
    if (column == 0 && index > 0) y += 84.0f + gap;
    const ImVec2 cell(start.x + static_cast<float>(column) * (cellWidth + gap), y);

    ImGui::SetCursorScreenPos(cell);
    ImGui::PushID(static_cast<int>(index));
    ImGui::InvisibleButton("option", ImVec2(cellWidth, 84.0f));
    const bool hovered = ImGui::IsItemHovered() && !disabled;
    const bool clicked = ImGui::IsItemClicked() && !disabled;
    const DesignTokens& t = tokens();
    const ImVec4 fill = active ? t.color.accentSoft
                               : (hovered ? t.color.surfaceAlt : t.color.surfaceSunk);
    drawRoundedRect(renderer.drawList(), cell, ImVec2(cell.x + cellWidth, cell.y + 84.0f),
                    radius(Radius::M), col(fill),
                    col(active ? t.color.accent : t.color.border), active ? 1.6f : 1.0f);
    float textX = cell.x + space(Space::M);
    const float textWidth = cellWidth - space(Space::M) * 2.0f;
    if (const Value* top = propOf(*item, "topContent")) {
      if (top->tag() == Value::Tag::Element) {
        const ElementNode* topElement = asElement(*top);
        std::string iconName;
        std::string category;
        if (topElement && topElement->typeName == "Icon") {
          iconName = propString(*topElement, "name");
          category = propString(*topElement, "category");
        } else if (topElement && topElement->typeName == "Image") {
          detail::drawImagePlaceholder(
              renderer.drawList(),
              ImVec2(textX, cell.y + space(Space::M) - 2.0f),
              ImVec2(textX + 24.0f, cell.y + space(Space::M) + 22.0f), std::string(), "image",
              radius(Radius::XS));
          textX += 32.0f;
        }
        if (topElement && topElement->typeName == "Icon") {
          drawIcon(renderer.drawList(), resolveIconName(iconName, category),
                   ImVec2(textX + 9.0f, cell.y + space(Space::M) + 8.0f), 18.0f,
                   col(active ? t.color.accent : t.color.textMuted));
          textX += 26.0f;
        }
      }
    }
    pushFont(TextRole::BodyBold);
    renderer.drawList()->AddText(ImVec2(textX, cell.y + space(Space::M)), col(t.color.text),
                                 propString(*item, "title").c_str());
    popFont();
    const std::string subtitle = propString(*item, "subtitle");
    if (!subtitle.empty()) {
      renderer.drawList()->AddText(font(TextRole::Small), lineHeight(TextRole::Small),
                                   ImVec2(textX, cell.y + space(Space::M) + 21.0f),
                                   col(t.color.textMuted), subtitle.c_str());
    }
    if (active) {
      drawIcon(renderer.drawList(), "circle-check",
               ImVec2(cell.x + cellWidth - 16.0f, cell.y + 14.0f), 14.0f, col(t.color.accent));
    }
    (void)textWidth;
    if (clicked) {
      changed = true;
      if (multiple) {
        auto it = std::find(next.begin(), next.end(), value);
        if (it == next.end()) next.push_back(value);
        else next.erase(it);
      } else {
        next.assign(1, value);
      }
    }
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(ImVec2(start.x, y + 84.0f));
  ImGui::Dummy(ImVec2(renderer.contentWidth(), 0.0f));
  if (changed) {
    if (multiple) {
      std::vector<Value> values;
      for (const auto& value : next) values.push_back(Value::string(value));
      commitValue(renderer, ctx, element, Value::array(std::move(values)));
    } else {
      commitValue(renderer, ctx, element,
                  next.empty() ? Value::null() : Value::string(next.front()));
    }
  }
}

void optionCardWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  renderer.text(TextRole::BodyBold, propString(element, "title"), t.color.text);
  const std::string subtitle = propString(element, "subtitle");
  if (!subtitle.empty()) renderer.text(TextRole::Small, subtitle, t.color.textMuted);
}

// ─── Follow-ups ─────────────────────────────────────────────────────────────

void followUpItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  const std::string text = propString(element, "text");
  if (text.empty()) return;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const float height = lineHeight(TextRole::Body) + 14.0f;
  ImGui::InvisibleButton(("followup:" + text).c_str(), ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  ImDrawList* draw = renderer.drawList();
  drawRoundedRect(draw, origin, ImVec2(origin.x + width, origin.y + height), radius(Radius::S),
                  col(hovered ? t.color.surfaceAlt : t.color.surfaceSunk), col(t.color.border),
                  1.0f);
  pushFont(TextRole::Body);
  draw->AddText(ImVec2(origin.x + 12.0f, origin.y + (height - lineHeight(TextRole::Body)) * 0.5f),
                col(t.color.text), text.c_str());
  popFont();
  drawIcon(draw, "arrow-right", ImVec2(origin.x + width - 16.0f, origin.y + height * 0.5f), 14.0f,
           col(hovered ? t.color.accent : t.color.textMuted));
  if (clicked) renderer.sendToAssistant(text);
}

void followUpBlockWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  renderer.spacer(Space::XS);
  for (size_t index = 0; index < items.size(); index++) {
    if (index > 0) renderer.spacer(Space::XS);
    renderer.renderNode(items[index], ctx, "followup." + std::to_string(index));
  }
}

// ─── Form ───────────────────────────────────────────────────────────────────

void formControlWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string label = propString(element, "label");
  const Value* inputValue = propOf(element, "input");
  const ElementNode* input = inputValue ? asElement(*inputValue) : nullptr;
  if (!label.empty()) {
    renderer.text(TextRole::SmallBold, label, t.color.textMuted);
    renderer.spacer(Space::XS);
  }
  if (inputValue) renderer.renderNode(*inputValue, ctx, "input");

  std::string error;
  if (input) error = fieldError(renderer, ctx, *input);
  const std::string hint = propString(element, "hint");
  if (!error.empty()) {
    renderer.spacer(Space::XS);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    drawIcon(renderer.drawList(), "alert-circle", ImVec2(origin.x + 6.0f, origin.y + 7.0f), 12.0f,
             col(t.color.danger));
    ImGui::Dummy(ImVec2(14.0f, 14.0f));
    ImGui::SameLine(0.0f, 3.0f);
    renderer.text(TextRole::XSmall, error, t.color.danger);
  } else if (!hint.empty()) {
    renderer.spacer(Space::XS);
    renderer.text(TextRole::XSmall, hint, t.color.textFaint);
  }
}

void formWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string name = propString(element, "name");
  NodeCtx formCtx = ctx;
  formCtx.formName = name;

  SurfaceOptions options;
  options.padding = space(Space::L);
  options.radius = radius(Radius::L);
  options.fill = t.color.surfaceAlt;
  renderer.beginSurface(ctx, options);
  renderer.pushWidth(renderer.contentWidth());

  const Value* fields = propOf(element, "fields");
  if (fields) {
    const std::vector<Value> items = asList(*fields);
    for (size_t index = 0; index < items.size(); index++) {
      if (index > 0) renderer.spacer(Space::M);
      renderer.renderNode(items[index], formCtx, "field." + std::to_string(index));
    }
  }
  const Value* buttons = propOf(element, "buttons");
  if (buttons && !buttons->isNull()) {
    renderer.spacer(Space::L);
    renderer.renderNode(*buttons, formCtx, "buttons");
  }
  renderer.popWidth();
  renderer.endSurface();
}

} // namespace

namespace detail {

void registerFormWidgets(ImGuiRenderer& renderer) {
  renderer.registerComponent("Form", formWidget, "forms");
  renderer.registerComponent("FormControl", formControlWidget, "forms");
  renderer.registerComponent("Input", inputWidget, "forms");
  renderer.registerComponent("TextArea", textAreaWidget, "forms");
  renderer.registerComponent("Select", selectWidget, "forms");
  renderer.registerComponent("SelectItem", selectItemWidget, "forms");
  renderer.registerComponent("CheckBoxGroup", checkBoxGroupWidget, "forms");
  renderer.registerComponent("CheckBoxItem", checkBoxItemWidget, "forms");
  renderer.registerComponent("RadioGroup", radioGroupWidget, "forms");
  renderer.registerComponent("RadioItem", radioItemWidget, "forms");
  renderer.registerComponent("SwitchGroup", switchGroupWidget, "forms");
  renderer.registerComponent("SwitchItem", switchItemWidget, "forms");
  renderer.registerComponent("Slider", sliderWidget, "forms");
  renderer.registerComponent("DatePicker", datePickerWidget, "forms");
  renderer.registerComponent("Button", buttonWidget, "buttons");
  renderer.registerComponent("Buttons", buttonsWidget, "buttons");
  renderer.registerComponent("IconButton", iconButtonWidget, "buttons");
  renderer.registerComponent("Chips", chipsWidget, "forms");
  renderer.registerComponent("ChipItem", chipItemWidget, "forms");
  renderer.registerComponent("OptionCards", optionCardsWidget, "forms");
  renderer.registerComponent("OptionCard", optionCardWidget, "forms");
  renderer.registerComponent("FollowUpBlock", followUpBlockWidget, "chat");
  renderer.registerComponent("FollowUpItem", followUpItemWidget, "chat");
  for (const char* name : {"SelectItem", "CheckBoxItem", "RadioItem", "SwitchItem", "ChipItem",
                           "OptionCard"})
    renderer.markDataDescriptor(name);
}

} // namespace detail
} // namespace openui::imgui_ui
