// openui_imgui — widget_helpers.hpp (internal)
// Small shared utilities for the widget modules: list coercion, tone colours, number
// formatting, intrinsic-width measurement, grid/strip cells and procedural imagery.
#pragma once

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "openui_imgui/icons.hpp"
#include "openui_imgui/renderer.hpp"

namespace openui::imgui_ui::detail {

inline std::vector<Value> asList(const Value& value) {
  std::vector<Value> out;
  if (value.tag() == Value::Tag::Array) {
    out.reserve(value.asArray().size());
    for (const auto& item : value.asArray()) out.push_back(item);
  } else if (value.tag() == Value::Tag::Element || value.tag() == Value::Tag::Object) {
    out.push_back(value);
  }
  return out;
}

inline std::vector<const ElementNode*> elementList(const Value& value) {
  std::vector<const ElementNode*> out;
  for (const auto& item : asList(value))
    if (const ElementNode* element = asElement(item)) out.push_back(element);
  return out;
}

inline std::vector<double> asNumbers(const Value& value) {
  std::vector<double> out;
  if (value.tag() != Value::Tag::Array) {
    if (value.tag() == Value::Tag::Number || value.tag() == Value::Tag::String)
      out.push_back(openui::toNumber(value));
    return out;
  }
  for (const auto& item : value.asArray()) {
    if (item.tag() == Value::Tag::Array) {
      for (const auto& nested : item.asArray()) out.push_back(openui::toNumber(nested));
    } else {
      out.push_back(openui::toNumber(item));
    }
  }
  return out;
}

inline std::vector<std::string> asStrings(const Value& value) {
  std::vector<std::string> out;
  if (value.tag() != Value::Tag::Array) {
    if (!value.isNull()) out.push_back(displayText(value));
    return out;
  }
  for (const auto& item : value.asArray()) out.push_back(displayText(item));
  return out;
}

inline Space spaceFromName(const std::string& name, Space fallback = Space::M) {
  if (name == "none") return Space::None;
  if (name == "xs") return Space::XS;
  if (name == "s") return Space::S;
  if (name == "m") return Space::M;
  if (name == "l") return Space::L;
  if (name == "xl") return Space::XL;
  if (name == "2xl") return Space::XXL;
  return fallback;
}

// Builds an ad-hoc element so a widget can reuse another component's renderer.
inline Value makeElement(const std::string& type,
                         std::vector<std::pair<std::string, Value>> props) {
  auto node = std::make_shared<ElementNode>();
  node->typeName = type;
  node->props = std::move(props);
  node->hasDynamicProps = false;
  return Value::element(node);
}

inline std::string enumProp(const ElementNode& element, const std::string& name,
                            const std::string& fallback) {
  const std::string value = propString(element, name, fallback);
  return value.empty() ? fallback : value;
}

inline ImVec4 toneColor(const std::string& tone) {
  const Palette& c = tokens().color;
  if (tone == "success") return c.success;
  if (tone == "warning") return c.warning;
  if (tone == "danger" || tone == "error") return c.danger;
  if (tone == "info") return c.info;
  if (tone == "inverted") return c.textInverse;
  return c.textMuted;
}

inline ImVec4 toneSoft(const std::string& tone) {
  const Palette& c = tokens().color;
  if (tone == "success") return c.successSoft;
  if (tone == "warning") return c.warningSoft;
  if (tone == "danger" || tone == "error") return c.dangerSoft;
  if (tone == "info") return c.infoSoft;
  return c.neutralSoft;
}

// Thousands-separated number with up to `decimals` fractional digits.
inline std::string formatNumber(double value, int decimals = 2) {
  if (!std::isfinite(value)) return "--";
  const bool negative = value < 0.0;
  double absolute = std::fabs(value);
  std::string rounded;
  {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", std::max(0, decimals), absolute);
    rounded = buffer;
  }
  // Drop trailing zeros but keep at least one fractional digit when present.
  if (rounded.find('.') != std::string::npos) {
    while (!rounded.empty() && rounded.back() == '0') rounded.pop_back();
    if (!rounded.empty() && rounded.back() == '.') rounded.pop_back();
  }
  std::string integerPart = rounded;
  std::string fraction;
  const size_t dot = rounded.find('.');
  if (dot != std::string::npos) {
    integerPart = rounded.substr(0, dot);
    fraction = rounded.substr(dot);
  }
  std::string grouped;
  int count = 0;
  for (size_t i = integerPart.size(); i-- > 0;) {
    grouped.push_back(integerPart[i]);
    if (++count % 3 == 0 && i > 0) grouped.push_back(',');
  }
  std::reverse(grouped.begin(), grouped.end());
  return (negative ? "-" : "") + grouped + fraction;
}

inline std::string formatCompact(double value) {
  const double absolute = std::fabs(value);
  if (absolute >= 1e9) return formatNumber(value / 1e9, 1) + "B";
  if (absolute >= 1e6) return formatNumber(value / 1e6, 1) + "M";
  if (absolute >= 1e3) return formatNumber(value / 1e3, 1) + "K";
  return formatNumber(value, absolute < 10.0 ? 1 : 0);
}

// "email-alerts" -> "Email alerts", "api_access" -> "API Access"; used when a data
// descriptor only carries a field name.
inline std::string humanize(const std::string& text) {
  // Field names spell well-known initialisms in lower case ("sso_enabled"); they read as
  // labels only when the token keeps its capitals.
  static const char* const kAcronyms[] = {"api", "sso", "url", "sql",
                                          "cpu", "gpu", "sla", "id"};
  std::string out;
  out.reserve(text.size());
  size_t index = 0;
  while (index < text.size()) {
    const char c = text[index];
    if (c == '-' || c == '_' || c == ' ') {
      index++;
      continue;
    }
    size_t end = index;
    while (end < text.size() && text[end] != '-' && text[end] != '_' && text[end] != ' ') end++;
    std::string token = text.substr(index, end - index);
    index = end;
    if (!out.empty()) out.push_back(' ');
    std::string lowered;
    lowered.reserve(token.size());
    for (char letter : token)
      lowered.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(letter))));
    bool acronym = false;
    for (const char* candidate : kAcronyms)
      if (lowered == candidate) acronym = true;
    if (acronym) {
      for (char& letter : token)
        letter = static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));
    } else {
      token[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(token[0])));
    }
    out += token;
  }
  return out;
}

// Intrinsic width used by Stack alignment and wrapping decisions.
inline float intrinsicWidth(ImGuiRenderer& renderer, const ElementNode& element) {
  const float available = renderer.contentWidth();
  const std::string& type = element.typeName;
  const DesignTokens& t = tokens();
  if (type == "Text" || type == "BoldText" || type == "Label" || type == "TextContent" ||
      type == "InlineHeader" || type == "Tag" || type == "MetricIndicatorInline" ||
      type == "MetricIndicatorWithStrikethrough") {
    const std::string value = propString(element, "value", propString(element, "text"));
    pushFont(TextRole::Body);
    const float width = ImGui::CalcTextSize(value.c_str()).x + space(Space::S) * 2.0f;
    popFont();
    // A paragraph keeps a readable measure instead of collapsing to one long line.
    if (type == "TextContent") return std::min(available, std::max(240.0f, std::min(width, 420.0f)));
    return std::min(available, width);
  }
  if (type == "IconText") {
    const std::string title = propString(element, "title");
    const std::string subtitle = propString(element, "subtitle");
    pushFont(TextRole::Body);
    float width = ImGui::CalcTextSize(title.c_str()).x;
    popFont();
    pushFont(TextRole::Small);
    width = std::max(width, ImGui::CalcTextSize(subtitle.c_str()).x);
    popFont();
    return std::min(available, width + 32.0f + space(Space::S) * 2.0f);
  }
  if (type == "TagBlock") {
    float width = 0.0f;
    if (const Value* tags = propOf(element, "tags")) {
      pushFont(TextRole::Small);
      for (const auto& tag : asStrings(*tags))
        width += ImGui::CalcTextSize(tag.c_str()).x + 14.0f + space(Space::XS) + 2.0f;
      popFont();
    }
    return std::min(available, width);
  }
  if (type == "Chips") {
    float width = 0.0f;
    if (const Value* items = propOf(element, "items")) {
      pushFont(TextRole::Small);
      for (const auto& item : asList(*items)) {
        const ElementNode* chip = asElement(item);
        if (!chip) continue;
        width += ImGui::CalcTextSize(propString(*chip, "label", propString(*chip, "value")).c_str()).x +
                 24.0f + space(Space::XS) + 2.0f;
      }
      popFont();
    }
    return std::min(available, width);
  }
  if (type == "Button" || type == "FollowUpItem") {
    const std::string label = propString(element, "label", propString(element, "text"));
    pushFont(TextRole::Body);
    const float width = ImGui::CalcTextSize(label.c_str()).x + space(Space::L) * 2.0f;
    popFont();
    return std::min(available, width);
  }
  if (type == "Icon") {
    return propNumber(element, "size", 20.0) + space(Space::S);
  }
  if (type == "IconButton") {
    // IconButton sizes are enum strings, not pixels, so propNumber() would always miss.
    const std::string size = enumProp(element, "size", "medium");
    const float box = size == "extra-small" ? 24.0f
                      : size == "small"   ? 28.0f
                      : size == "large"   ? 40.0f
                                          : 32.0f;
    return box + 6.0f;
  }
  if (type == "Image" || type == "ImageBlock" || type == "ImageText" || type == "ImageTextLarge" ||
      type == "VisualCardItem") {
    return std::min(available, static_cast<float>(propNumber(element, "imageSize", 160.0)));
  }
  if (type == "BarChart" || type == "LineChart" || type == "AreaChart" || type == "RadarChart" ||
      type == "HorizontalBarChart" || type == "ScatterChart" || type == "PieChart" ||
      type == "RadialChart" || type == "SingleStackedBarChart") {
    return std::min(available, 320.0f);
  }
  if (type == "Carousel" || type == "Stack" || type == "Table" || type == "Form" ||
      type == "EditableTable" || type == "Modal") {
    return available;
  }
  (void)t;
  return available;
}

inline float intrinsicWidth(ImGuiRenderer& renderer, const Value& value) {
  if (const ElementNode* element = asElement(value)) return intrinsicWidth(renderer, *element);
  if (value.tag() == Value::Tag::Array) return renderer.contentWidth();
  return renderer.contentWidth();
}

// Optional per-cell decorator: receives the item index and the cell rectangle after the
// item has been laid out, so a container can add a card-wide click target.
using CellDecorator = std::function<void(int, ImVec2, ImVec2)>;

// Renders `items` as a grid of equal-width cells (last line can be short).
inline void renderCellGrid(ImGuiRenderer& renderer, const NodeCtx& parent,
                           const std::vector<Value>& items, int columns, float gap,
                           const std::string& slotPrefix,
                           const CellDecorator& decorate = CellDecorator()) {
  if (items.empty()) return;
  const float total = renderer.contentWidth();
  const int count = static_cast<int>(items.size());
  const int perLine = std::max(1, std::min(columns, count));
  const float cellWidth = std::max(40.0f, (total - gap * static_cast<float>(perLine - 1)) /
                                             static_cast<float>(perLine));
  const ImVec2 start = ImGui::GetCursorScreenPos();
  float y = start.y;
  for (int index = 0; index < count; index += perLine) {
    const int lineCount = std::min(perLine, count - index);
    float lineHeight = 0.0f;
    float x = start.x;
    for (int cell = 0; cell < lineCount; cell++) {
      ImGui::SetCursorScreenPos(ImVec2(x, y));
      ImGui::PushID(index + cell);
      renderer.pushWidth(cellWidth);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
      ImGui::BeginChild("cell", ImVec2(cellWidth, 0.0f), ImGuiChildFlags_AutoResizeY,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
      const ImVec2 cellMin = ImGui::GetCursorScreenPos();
      renderer.renderNode(items[static_cast<size_t>(index + cell)], parent,
                          slotPrefix + "." + std::to_string(index + cell));
      if (decorate)
        decorate(index + cell, cellMin,
                 ImVec2(cellMin.x + cellWidth, ImGui::GetCursorScreenPos().y));
      ImGui::EndChild();
      ImGui::PopStyleVar(2);
      renderer.popWidth();
      lineHeight = std::max(lineHeight, ImGui::GetItemRectSize().y);
      ImGui::PopID();
      x += cellWidth + gap;
    }
    y += lineHeight + gap;
  }
  ImGui::SetCursorScreenPos(ImVec2(start.x, y - gap));
  ImGui::Dummy(ImVec2(total, 0.0f));
}

// Renders a horizontal, scrollable strip of fixed-width cells (carousel variants).
inline void renderCellStrip(ImGuiRenderer& renderer, const NodeCtx& parent,
                            const std::vector<Value>& items, float cellWidth, float gap,
                            float height, const std::string& slotPrefix,
                            const CellDecorator& decorate = CellDecorator()) {
  if (items.empty()) return;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::BeginChild("strip", ImVec2(0.0f, height), ImGuiChildFlags_None,
                    ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoBackground);
  for (size_t index = 0; index < items.size(); index++) {
    if (index > 0) ImGui::SameLine(0.0f, gap);
    ImGui::PushID(static_cast<int>(index));
    renderer.pushWidth(cellWidth);
    ImGui::BeginChild("slide", ImVec2(cellWidth, 0.0f), ImGuiChildFlags_AutoResizeY,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const ImVec2 cellMin = ImGui::GetCursorScreenPos();
    renderer.renderNode(items[index], parent, slotPrefix + "." + std::to_string(index));
    if (decorate)
      decorate(static_cast<int>(index), cellMin,
               ImVec2(cellMin.x + cellWidth, ImGui::GetCursorScreenPos().y));
    ImGui::PopStyleVar();
    ImGui::EndChild();
    renderer.popWidth();
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
}

// Procedural imagery: a soft gradient card with a wireframe motif, used whenever no GPU
// texture is bound (offline models, missing URLs, or the headless test).
inline void drawImagePlaceholder(ImDrawList* draw, ImVec2 min, ImVec2 max,
                                 const std::string& caption, const std::string& iconName,
                                 float rounding = -1.0f) {
  const DesignTokens& t = tokens();
  const float radiusPx = rounding >= 0.0f ? rounding : radius(Radius::M);
  const float width = max.x - min.x;
  const float height = max.y - min.y;
  if (width <= 1.0f || height <= 1.0f) return;

  // Deterministic hue from the caption so repeated cards stay distinguishable.
  uint32_t hash = 2166136261u;
  for (char c : caption) hash = (hash ^ static_cast<uint32_t>(static_cast<unsigned char>(c))) * 16777619u;
  const int variant = static_cast<int>(hash % 5u);
  const ImVec4 accents[kSeriesColors] = {
      t.color.series[0], t.color.series[1], t.color.series[2],
      t.color.series[3], t.color.series[4], t.color.series[5],
      t.color.series[6], t.color.series[7]};
  const ImVec4 base = accents[variant % kSeriesColors];
  const ImVec4 top = mix(t.color.surfaceAlt, base, 0.22f);
  const ImVec4 bottom = mix(t.color.surfaceSunk, base, 0.06f);

  draw->AddRectFilledMultiColor(min, max, col(top), col(top), col(bottom), col(bottom));
  // Diagonal sheen.
  draw->PushClipRect(min, max, true);
  draw->AddTriangleFilled(ImVec2(min.x, min.y), ImVec2(min.x + width * 0.55f, min.y),
                          ImVec2(min.x, min.y + height * 0.9f), col(base, 0.10f));
  // Wireframe motif.
  const ImU32 line = col(base, 0.45f);
  const int lines = 5;
  for (int i = 1; i <= lines; i++) {
    const float position = static_cast<float>(i) / static_cast<float>(lines + 1);
    draw->AddLine(ImVec2(min.x + width * position * 0.8f, min.y),
                  ImVec2(min.x + width * position * 1.3f - width * 0.2f, max.y), line, 1.0f);
  }
  const ImVec2 center(min.x + width * 0.5f, min.y + height * 0.45f);
  const float iconSizePx = std::min(width, height) * 0.28f;
  draw->AddCircleFilled(center, iconSizePx * 0.85f, col(t.color.surfaceRaised, 0.55f));
  draw->AddCircle(center, iconSizePx * 0.85f, col(base, 0.6f), 0, 1.0f);
  drawIcon(draw, resolveIconName(iconName.empty() ? "image" : iconName), center, iconSizePx,
           col(t.color.textMuted, 0.95f));
  draw->PopClipRect();
  draw->AddRect(min, max, col(base, 0.35f), radiusPx, 0, 1.0f);
  if (!caption.empty()) {
    pushFont(TextRole::XSmall);
    const ImVec2 textSize = ImGui::CalcTextSize(caption.c_str());
    const ImVec2 textPos(min.x + 8.0f, max.y - textSize.y - 6.0f);
    draw->AddRectFilled(ImVec2(textPos.x - 4.0f, textPos.y - 2.0f),
                        ImVec2(textPos.x + textSize.x + 4.0f, textPos.y + textSize.y + 2.0f),
                        col(t.color.canvas, 0.55f), 4.0f);
    draw->AddText(textPos, col(t.color.text, 0.9f), caption.c_str());
    popFont();
  }
}

// Reserves `height` pixels and draws a procedural image preview inside.
inline void imagePlaceholder(ImGuiRenderer& renderer, float height, const std::string& caption,
                             const std::string& iconName) {
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  drawImagePlaceholder(ImGui::GetWindowDrawList(), origin,
                       ImVec2(origin.x + width, origin.y + height), caption, iconName);
  ImGui::Dummy(ImVec2(width, height));
}

// Reserves `height` pixels and paints `src` through the host texture provider, falling
// back to the procedural preview offline. Used by card backgrounds as well as images.
inline bool imageFromProvider(ImGuiRenderer& renderer, const std::string& src,
                              const std::string& caption, float height,
                              const std::string& iconName = "image",
                              float rounding = -1.0f) {
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  TextureInfo texture;
  const bool bound = renderer.textureFor(src, texture) && texture.id != 0;
  if (bound) {
    renderer.drawList()->AddImage(texture.id, origin,
                                  ImVec2(origin.x + width, origin.y + height), texture.uv0,
                                  texture.uv1);
  } else {
    drawImagePlaceholder(ImGui::GetWindowDrawList(), origin,
                         ImVec2(origin.x + width, origin.y + height), caption, iconName, rounding);
  }
  ImGui::Dummy(ImVec2(width, height));
  return bound;
}

} // namespace openui::imgui_ui::detail
