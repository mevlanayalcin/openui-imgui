// openui_imgui — widgets_layout.cpp
// Layout + container widgets: Stack (row/column flex with gap/align/justify/wrap), Card,
// CardHeader, Tabs, Accordion, SectionBlock, Modal, Carousel, Separator and the five card
// block families.
#include <imgui.h>

#include <algorithm>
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
using detail::elementList;
using detail::enumProp;
using detail::intrinsicWidth;
using detail::makeElement;
using detail::spaceFromName;

constexpr float kGridTargetCell = 260.0f;
constexpr float kGridMinCell = 180.0f;
constexpr float kCarouselCell = 288.0f;

// Controls that keep their natural width inside a row (pills, tags, buttons, icons) instead
// of sharing the row evenly. Everything else — cards, charts, fields, tables — is a
// flexible column that receives an equal share of the leftover space.
bool compactRowChild(const ElementNode& element) {
  const std::string& type = element.typeName;
  return type == "Button" || type == "IconButton" || type == "Chips" || type == "TagBlock" ||
         type == "Tag" || type == "Icon" || type == "Text" || type == "BoldText" ||
         type == "Label" || type == "TextContent" || type == "IconText";
}

// Renders one flex cell constrained to `width` at an explicit screen position.
void renderCellAt(ImGuiRenderer& renderer, const NodeCtx& parent, const Value& value, float x,
                  float y, float width, const std::string& slot, float minHeight = 0.0f) {
  ImGui::SetCursorScreenPos(ImVec2(x, y));
  renderer.pushWidth(width);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::BeginChild(("cell:" + slot).c_str(), ImVec2(width, 0.0f), ImGuiChildFlags_AutoResizeY,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  const float top = ImGui::GetCursorScreenPos().y;
  // A card fills the cell through its own surface; anything else is padded with a dummy so
  // the row still measures one straight bottom edge.
  renderer.pushRowCellHeight(minHeight);
  renderer.renderNode(value, parent, slot);
  renderer.popRowCellHeight();
  if (minHeight > 0.0f) {
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float pad = minHeight - (ImGui::GetCursorScreenPos().y - top - spacing) - spacing;
    if (pad > 0.0f) ImGui::Dummy(ImVec2(1.0f, pad));
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  renderer.popWidth();
}

void stackWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* childrenValue = propOf(element, "children");
  if (!childrenValue) return;
  const std::vector<Value> items = asList(*childrenValue);
  if (items.empty()) return;

  const std::string direction = enumProp(element, "direction", "column");
  const float gap = space(spaceFromName(propString(element, "gap", "m")));
  const std::string align = enumProp(element, "align", "stretch");
  const std::string justify = enumProp(element, "justify", "start");
  const bool wrap = propBool(element, "wrap", false);
  const float available = renderer.contentWidth();

  if (direction == "row") {
    const int count = static_cast<int>(items.size());
    const std::string rowHeightKey = ctx.idPath + ":stack.row.h";

    std::vector<float> widths(items.size(), 0.0f);
    float compactTotal = 0.0f;
    int flexible = 0;
    bool allCompact = true;
    for (int index = 0; index < count; index++) {
      const ElementNode* child = asElement(items[static_cast<size_t>(index)]);
      if (child && compactRowChild(*child)) {
        const float width = std::min(available, intrinsicWidth(renderer, *child));
        widths[static_cast<size_t>(index)] = width;
        compactTotal += width;
      } else {
        flexible++;
        allCompact = false;
      }
    }

    // A row of controls that already fits keeps its natural widths; one that does not, and
    // any row whose flexible columns would fall below a readable width, becomes a grid.
    bool grid = false;
    const float naturalTotal = compactTotal + gap * static_cast<float>(std::max(0, count - 1));
    if (allCompact) {
      grid = naturalTotal > available + 0.5f;
    } else {
      const float remaining = available - compactTotal - gap * static_cast<float>(count - 1);
      const float flexibleWidth = flexible > 0 ? remaining / static_cast<float>(flexible) : 0.0f;
      grid = flexible > 0 && flexibleWidth < kGridMinCell && wrap;
    }

    if (grid) {
      const int columns = std::clamp(
          static_cast<int>(std::floor((available + gap) / (kGridTargetCell + gap))), 1, count);
      detail::renderCellGrid(renderer, ctx, items, columns, gap, "stack");
      return;
    }

    if (!allCompact) {
      const float remaining =
          std::max(0.0f, available - compactTotal - gap * static_cast<float>(count - 1));
      const float flexibleWidth = flexible > 0 ? remaining / static_cast<float>(flexible) : 0.0f;
      for (size_t index = 0; index < widths.size(); index++)
        if (widths[index] <= 0.0f) widths[index] = std::max(1.0f, flexibleWidth);
    }

    float total = gap * static_cast<float>(std::max(0, count - 1));
    for (float width : widths) total += width;
    const float leftover = std::max(0.0f, available - total);
    float offset = 0.0f;
    float extraGap = 0.0f;
    if (allCompact) {
      if (justify == "center") {
        offset = leftover * 0.5f;
      } else if (justify == "end") {
        offset = leftover;
      } else if (justify == "between" && count > 1) {
        extraGap = leftover / static_cast<float>(count - 1);
      } else if (justify == "around" && count > 0) {
        extraGap = leftover / static_cast<float>(count);
        offset = extraGap * 0.5f;
      } else if (justify == "evenly" && count > 0) {
        extraGap = leftover / static_cast<float>(count + 1);
        offset = extraGap;
      }
    }

    // Equal cell heights: cards in one visual line share a single bottom edge, and a
    // wrapped row equalises within each line. The previous frame's settled height for a
    // line is used as a floor, so the row locks in on frame two and never oscillates.
    std::vector<int> lineOf(items.size(), 0);
    int lineCount = 1;
    {
      float cursor = offset;
      int cellsInLine = 0;
      for (int index = 0; index < count; index++) {
        const float width = widths[static_cast<size_t>(index)];
        if (wrap && cellsInLine > 0 && cursor + width > available + 0.5f) {
          lineCount++;
          cursor = offset;
          cellsInLine = 0;
        }
        lineOf[static_cast<size_t>(index)] = lineCount - 1;
        cursor += width + gap + extraGap;
        cellsInLine++;
      }
    }
    // `stretch` locks cards to a shared height; `center`/`end` need the line's height too so
    // each control can settle on the same baseline. Both read the previous frame's line
    // height, which keeps the layout stable instead of oscillating within one frame.
    const bool crossAlign = align == "center" || align == "end";
    const bool measureLine = align == "stretch" || crossAlign;
    std::vector<float> lineFloor(static_cast<size_t>(lineCount), 0.0f);
    std::vector<float> lineSettled(static_cast<size_t>(lineCount), 0.0f);
    if (measureLine)
      for (int line = 0; line < lineCount; line++) {
        lineFloor[static_cast<size_t>(line)] =
            renderer.cachedMetric(rowHeightKey + "." + std::to_string(line), 0.0f);
        lineSettled[static_cast<size_t>(line)] = lineFloor[static_cast<size_t>(line)];
      }

    // Cells anchor to the top of their line unless the program asks for a cross-axis
    // alignment: `start` (and `stretch`, where matching heights make the point moot) keeps
    // the top edge, while `center` and `end` settle each control on the line's measured
    // height. The previous frame's cell height drives the offset so a row of mixed-height
    // controls (label + button vs. label + select) shares one baseline.
    const ImVec2 start = ImGui::GetCursorScreenPos();
    float y = start.y;
    float x = start.x + offset;
    int renderedLine = 0;
    for (size_t index = 0; index < items.size(); index++) {
      const float width = widths[index];
      const int line = lineOf[index];
      if (line != renderedLine) {
        y += lineSettled[static_cast<size_t>(renderedLine)] + gap;
        x = start.x + offset;
        renderedLine = line;
      }
      const std::string cellKey = rowHeightKey + ".cell." + std::to_string(index);
      const float cellHeight = renderer.cachedMetric(cellKey, 0.0f);
      const float lineHeightNow = lineSettled[static_cast<size_t>(line)];
      float cellY = y;
      if (crossAlign && cellHeight > 0.0f && lineHeightNow > cellHeight)
        cellY += align == "center" ? (lineHeightNow - cellHeight) * 0.5f
                                   : (lineHeightNow - cellHeight);
      // Only `stretch` forces every cell to the shared height; `center`/`end` keep each
      // cell's natural height and shift it inside the line instead.
      const float cellMin = align == "stretch" ? lineFloor[static_cast<size_t>(line)] : 0.0f;
      renderCellAt(renderer, ctx, items[index], x, cellY, width, "row." + std::to_string(index),
                   cellMin);
      const float measured = ImGui::GetItemRectSize().y;
      renderer.setCachedMetric(cellKey, measured);
      lineSettled[static_cast<size_t>(line)] =
          std::max(lineSettled[static_cast<size_t>(line)], measured);
      x += width + gap + extraGap;
    }
    if (measureLine)
      for (int line = 0; line < lineCount; line++) {
        renderer.setCachedMetric(rowHeightKey + "." + std::to_string(line),
                                 lineSettled[static_cast<size_t>(line)]);
      }
    ImGui::SetCursorScreenPos(
        ImVec2(start.x, y + lineSettled[static_cast<size_t>(renderedLine)]));
    ImGui::Dummy(ImVec2(available, 0.0f));
    return;
  }

  // Column: children stack vertically; align controls the cross axis.
  const float baseX = ImGui::GetCursorPosX();
  for (size_t index = 0; index < items.size(); index++) {
    if (index > 0) ImGui::Dummy(ImVec2(1.0f, gap - ImGui::GetStyle().ItemSpacing.y));
    float width = available;
    float offset = 0.0f;
    if (align == "center" || align == "end") {
      width = intrinsicWidth(renderer, items[index]);
      if (align == "center") offset = (available - width) * 0.5f;
      else if (align == "end") offset = available - width;
      renderer.pushWidth(width);
      ImGui::SetCursorPosX(baseX + offset);
    }
    renderer.renderNode(items[index], ctx, "col." + std::to_string(index));
    if (align == "center" || align == "end") {
      renderer.popWidth();
      ImGui::SetCursorPosX(baseX);
    }
  }
}

// ─── Card surfaces ──────────────────────────────────────────────────────────

void renderSources(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* sources = propOf(element, "sources");
  if (!sources || sources->tag() != Value::Tag::Array || sources->asArray().empty()) return;
  renderer.spacer(Space::M);
  renderer.divider();
  renderer.spacer(Space::S);
  renderer.caption("SOURCES");
  int index = 1;
  for (const auto& entry : sources->asArray()) {
    const ElementNode* source = asElement(entry);
    std::string title;
    std::string url;
    if (source) {
      title = propString(*source, "title", propString(*source, "sourceName"));
      url = propString(*source, "url");
    } else {
      title = displayText(entry);
    }
    if (title.empty()) title = url;
    if (title.empty()) continue;
    ImGui::PushID(index);
    const std::string label = "[" + std::to_string(index) + "] " + title;
    renderer.textLink(label, [&renderer, url]() {
      if (!url.empty()) renderer.openExternal(url);
    });
    ImGui::PopID();
    index++;
  }
  (void)ctx;
}

void cardWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  SurfaceOptions options;
  options.padding = space(Space::L);
  options.radius = radius(Radius::L);
  renderer.beginSurface(ctx, options);
  if (const Value* children = propOf(element, "children"))
    renderer.renderChildren(*children, ctx, Space::M);
  renderSources(renderer, element, ctx);
  renderer.endSurface();
}

void cardHeaderWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const std::string title = propString(element, "title");
  const std::string subtitle = propString(element, "subtitle");
  if (!title.empty()) renderer.textWrapped(TextRole::H3, title, tokens().color.text);
  if (!subtitle.empty()) {
    renderer.spacer(Space::XS);
    renderer.textWrapped(TextRole::Small, subtitle, tokens().color.textMuted);
  }
}

// ─── Tabs ───────────────────────────────────────────────────────────────────

// Stable key for a collapsible item's open flag. A statement id is unique within the
// document, which lets a container drive the same state its item widgets read.
std::string collapsibleKey(const ElementNode& element) {
  if (element.statementId && !element.statementId->empty())
    return "collapsible@" + *element.statementId;
  const std::string value = propString(element, "value");
  if (!value.empty()) return "collapsible#" + value;
  return "collapsible$" + element.typeName;
}

// Serialized content length, used the way the React renderer uses JSON.stringify(content)
// length to detect which tab/section is currently being written by the stream.
double contentSize(const Value* content) {
  if (!content || content->isNull()) return 0.0;
  return static_cast<double>(jsonSerialize(*content).size());
}

void tabItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::string trigger = propString(element, "trigger");
  if (!trigger.empty()) renderer.text(TextRole::BodyBold, trigger, tokens().color.text);
  if (const Value* content = propOf(element, "content"))
    renderer.renderChildren(*content, ctx, Space::M);
}

void tabsWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<const ElementNode*> tabs = elementList(*itemsValue);
  if (tabs.empty()) return;

  const std::string key = ctx.idPath + ":tab";
  const int count = static_cast<int>(tabs.size());
  int selected = std::clamp(static_cast<int>(renderer.cachedMetric(key, 0.0f)), 0, count - 1);
  const bool userSelected = renderer.cachedMetric(ctx.idPath + ":tab.user", 0.0f) > 0.5f;
  const bool baseline = renderer.cachedMetric(ctx.idPath + ":tab.baseline", 0.0f) > 0.5f;

  // While the stream is live, follow the tab whose content is currently growing. The
  // first frame with a baseline established is skipped: on a static response every tab
  // has "grown" from zero, and after the stream a resolving Query can grow a tab without
  // the model writing into it.
  int candidate = -1;
  for (int index = 0; index < count; index++) {
    const std::string sizeKey = ctx.idPath + ":tab.size." + std::to_string(index);
    const double size = contentSize(propOf(*tabs[static_cast<size_t>(index)], "content"));
    const double previous = static_cast<double>(renderer.cachedMetric(sizeKey, 0.0f));
    if (baseline && size > previous + 0.5) candidate = index;
    renderer.setCachedMetric(sizeKey, static_cast<float>(size));
  }
  if (!baseline) {
    renderer.setCachedMetric(ctx.idPath + ":tab.baseline", 1.0f);
  } else if (!userSelected && ctx.streaming && candidate >= 0) {
    selected = candidate;
    renderer.setCachedMetric(key, static_cast<float>(selected));
  }

  const DesignTokens& t = tokens();
  ImDrawList* draw = renderer.drawList();
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float height = lineHeight(TextRole::BodyBold) + 12.0f;
  float x = start.x;
  for (size_t index = 0; index < tabs.size(); index++) {
    const std::string label = propString(*tabs[index], "trigger", "Tab");
    pushFont(TextRole::BodyBold);
    const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
    const float tabWidth = textSize.x + space(Space::L);
    ImGui::SetCursorScreenPos(ImVec2(x, start.y));
    ImGui::PushID(static_cast<int>(index));
    ImGui::InvisibleButton("tab", ImVec2(tabWidth, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();
    const bool active = static_cast<int>(index) == selected;
    draw->AddText(ImVec2(x + space(Space::S), start.y + (height - textSize.y) * 0.5f + 1.0f),
                  col(active ? t.color.text : (hovered ? t.color.text : t.color.textMuted)),
                  label.c_str());
    if (active)
      draw->AddRectFilled(ImVec2(x + space(Space::S), start.y + height - 2.0f),
                          ImVec2(x + tabWidth - space(Space::S), start.y + height),
                          col(t.color.accent), 1.0f);
    ImGui::PopID();
    popFont();
    if (clicked) {
      selected = static_cast<int>(index);
      renderer.setCachedMetric(key, static_cast<float>(selected));
      renderer.setCachedMetric(ctx.idPath + ":tab.user", 1.0f);
    }
    x += tabWidth;
  }
  ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + height + 2.0f));
  draw->AddLine(ImVec2(start.x, start.y + height + 1.0f), ImVec2(start.x + renderer.contentWidth(),
                                                               start.y + height + 1.0f),
                col(t.color.divider), 1.0f);
  renderer.spacer(Space::M);

  const ElementNode& active = *tabs[static_cast<size_t>(selected)];
  if (const Value* content = propOf(active, "content"))
    renderer.renderChildren(*content, ctx, Space::M);
}

// ─── Accordion / SectionBlock ───────────────────────────────────────────────

// Draws one collapsible header and reports whether it was clicked. Open/closed state is
// owned by the caller so containers can implement single-open and streaming auto-open.
bool collapsibleHeader(ImGuiRenderer& renderer, const std::string& title, bool open) {
  const DesignTokens& t = tokens();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const float height = lineHeight(TextRole::BodyBold) + 14.0f;
  ImGui::InvisibleButton("header", ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  if (hovered) renderer.hoverHighlight(origin, ImVec2(origin.x + width, origin.y + height),
                                       radius(Radius::S));
  ImDrawList* draw = renderer.drawList();
  renderer.drawChevron(ImVec2(origin.x + 10.0f, origin.y + height * 0.5f), 14.0f, open,
                       t.color.textMuted);
  pushFont(TextRole::BodyBold);
  draw->AddText(ImVec2(origin.x + 24.0f, origin.y + (height - ImGui::GetTextLineHeight()) * 0.5f),
                col(t.color.text), title.c_str());
  popFont();
  return clicked;
}

void collapsibleItemWidget(ImGuiRenderer& renderer, const ElementNode& element,
                           const NodeCtx& ctx, Space contentGap) {
  const std::string trigger = propString(element, "trigger", "Section");
  const std::string key = collapsibleKey(element);
  bool open = renderer.cachedMetric(key, 0.0f) > 0.5f;
  if (collapsibleHeader(renderer, trigger, open)) {
    open = !open;
    renderer.setCachedMetric(key, open ? 1.0f : 0.0f);
    // A frame stamp lets the owning container notice this click in the same frame.
    renderer.setCachedMetric(key + ".frame", static_cast<float>(ImGui::GetFrameCount()));
  }
  if (!open) return;
  renderer.spacer(Space::S);
  if (const Value* content = propOf(element, "content"))
    renderer.renderChildren(*content, ctx, contentGap);
}

void accordionItemWidget(ImGuiRenderer& renderer, const ElementNode& element,
                         const NodeCtx& ctx) {
  collapsibleItemWidget(renderer, element, ctx, Space::S);
}

void accordionWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  if (items.empty()) return;

  const std::string base = ctx.idPath + ":acc";
  const int count = static_cast<int>(items.size());
  bool userSelected = renderer.cachedMetric(base + ".user", 0.0f) > 0.5f;
  const int previousCount = static_cast<int>(renderer.cachedMetric(base + ".count", -1.0f));

  std::vector<std::string> keys;
  keys.reserve(items.size());
  bool anyOpen = false;
  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    keys.push_back(item ? collapsibleKey(*item)
                        : "collapsible$missing." + std::to_string(index));
    anyOpen = anyOpen || renderer.cachedMetric(keys.back(), 0.0f) > 0.5f;
  }

  // Static responses open their first section; a stream opens each newest section as it
  // arrives (React: single-open accordion, auto-open the last item while not interacted).
  if (!userSelected) {
    if (previousCount < 0) {
      if (!anyOpen) renderer.setCachedMetric(keys.front(), 1.0f);
    } else if (count > previousCount) {
      for (int index = 0; index + 1 < count; index++)
        renderer.setCachedMetric(keys[static_cast<size_t>(index)], 0.0f);
      renderer.setCachedMetric(keys.back(), 1.0f);
    }
  }

  SurfaceOptions options;
  options.padding = space(Space::S);
  options.radius = radius(Radius::M);
  renderer.beginSurface(ctx, options);
  const int currentFrame = static_cast<int>(ImGui::GetFrameCount());
  for (size_t index = 0; index < items.size(); index++) {
    ImGui::PushID(static_cast<int>(index));
    renderer.renderNode(items[index], ctx, "acc." + std::to_string(index));
    ImGui::PopID();
    if (static_cast<int>(renderer.cachedMetric(keys[index] + ".frame", -1.0f)) == currentFrame) {
      userSelected = true;
      const bool isOpen = renderer.cachedMetric(keys[index], 0.0f) > 0.5f;
      for (size_t other = 0; other < keys.size(); other++)
        if (other != index || !isOpen) renderer.setCachedMetric(keys[other], 0.0f);
    }
    if (index + 1 < items.size()) renderer.divider();
  }
  renderer.endSurface();

  renderer.setCachedMetric(base + ".user", userSelected ? 1.0f : 0.0f);
  renderer.setCachedMetric(base + ".count", static_cast<float>(count));
}

void sectionItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  collapsibleItemWidget(renderer, element, ctx, Space::M);
}

void sectionBlockWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* sectionsValue = propOf(element, "sections");
  if (!sectionsValue) return;
  const std::vector<Value> sections = asList(*sectionsValue);
  if (sections.empty()) return;
  const bool foldable = propBool(element, "isFoldable", true);

  const std::string base = ctx.idPath + ":sections";
  const int count = static_cast<int>(sections.size());
  bool userSelected = renderer.cachedMetric(base + ".user", 0.0f) > 0.5f;
  const int previousCount = static_cast<int>(renderer.cachedMetric(base + ".count", -1.0f));
  const bool wasStreaming = renderer.cachedMetric(base + ".streaming", 0.0f) > 0.5f;

  std::vector<std::string> keys;
  keys.reserve(sections.size());
  bool anyOpen = false;
  for (size_t index = 0; index < sections.size(); index++) {
    const ElementNode* section = asElement(sections[index]);
    keys.push_back(section ? collapsibleKey(*section)
                           : "collapsible$missing." + std::to_string(index));
    anyOpen = anyOpen || renderer.cachedMetric(keys.back(), 0.0f) > 0.5f;
  }

  if (foldable && !userSelected) {
    if (ctx.streaming && count > 0 && (previousCount < 0 || count > previousCount)) {
      // Multiple sections stay open; follow the newest one as the stream writes it.
      renderer.setCachedMetric(keys.back(), 1.0f);
    } else if (previousCount < 0 || count > previousCount) {
      if (!anyOpen) renderer.setCachedMetric(keys.front(), 1.0f);
    }
    if (wasStreaming && !ctx.streaming) {
      // Streaming finished: collapse back to the first section.
      for (const auto& key : keys) renderer.setCachedMetric(key, 0.0f);
      renderer.setCachedMetric(keys.front(), 1.0f);
    }
  }

  const int currentFrame = static_cast<int>(ImGui::GetFrameCount());
  for (size_t index = 0; index < sections.size(); index++) {
    if (!foldable) {
      ImGui::PushID(static_cast<int>(index));
      if (const ElementNode* section = asElement(sections[index])) {
        renderer.text(TextRole::BodyBold, propString(*section, "trigger"), tokens().color.text);
        renderer.spacer(Space::S);
        if (const Value* content = propOf(*section, "content"))
          renderer.renderChildren(*content, ctx, Space::M);
      }
      ImGui::PopID();
      continue;
    }
    SurfaceOptions options;
    options.padding = space(Space::S);
    options.radius = radius(Radius::M);
    options.fill = tokens().color.surfaceAlt;
    renderer.beginSurface(ctx, options);
    ImGui::PushID(static_cast<int>(index));
    renderer.renderNode(sections[index], ctx, "section." + std::to_string(index));
    ImGui::PopID();
    renderer.endSurface();
    if (static_cast<int>(renderer.cachedMetric(keys[index] + ".frame", -1.0f)) == currentFrame)
      userSelected = true;
  }

  renderer.setCachedMetric(base + ".user", userSelected ? 1.0f : 0.0f);
  renderer.setCachedMetric(base + ".count", static_cast<float>(count));
  renderer.setCachedMetric(base + ".streaming", ctx.streaming ? 1.0f : 0.0f);
}

// ─── Modal ──────────────────────────────────────────────────────────────────

void modalWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const bool bound = renderer.isBound(element, "open");
  const bool literal = propBool(element, "open", false);
  const bool open = bound ? openui::toBoolean(renderer.readBound(ctx, element, "open",
                                                                 Value::boolean(false)))
                          : literal;
  if (!open) {
    if (bound) {
      // Keep the modal closed; no layout space is consumed.
    }
    return;
  }

  const std::string size = enumProp(element, "size", "md");
  const float width = size == "sm" ? 400.0f : size == "lg" ? 680.0f : 520.0f;
  const std::string popupId = "modal##" + ctx.idPath;

  ImGui::OpenPopup(popupId.c_str());
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space(Space::L), space(Space::L)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, radius(Radius::L));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, t.color.surface);
  ImGui::PushStyleColor(ImGuiCol_Border, t.color.border);
  ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, 900.0f));
  bool close = false;
  if (ImGui::BeginPopupModal(popupId.c_str(), nullptr,
                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
    // Header.
    const std::string title = propString(element, "title");
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float titleHeight = std::max(lineHeight(TextRole::H3), 30.0f);
    if (!title.empty())
      renderer.textWrapped(TextRole::H3, title, t.color.text);
    else
      ImGui::Dummy(ImVec2(1.0f, titleHeight));
    const float closeSize = 26.0f;
    ImGui::SetCursorScreenPos(
        ImVec2(origin.x + width - space(Space::L) * 2.0f - closeSize, origin.y));
    if (renderer.iconOnlyButton("modal-close", "x", "tertiary", closeSize, true)) close = true;
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + titleHeight));
    renderer.spacer(Space::S);
    renderer.divider();
    renderer.spacer(Space::M);

    renderer.pushWidth(width - space(Space::L) * 2.0f);
    if (const Value* children = propOf(element, "children"))
      renderer.renderChildren(*children, ctx, Space::M);
    renderer.popWidth();

    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) close = true;
    ImGui::EndPopup();
  }
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(2);

  if (close) {
    if (bound) {
      renderer.writeBound(ctx, element, "open", Value::boolean(false));
    }
    ImGui::CloseCurrentPopup();
  }
}

// ─── Carousel ───────────────────────────────────────────────────────────────

void carouselWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const Value* childrenValue = propOf(element, "children");
  if (!childrenValue) return;
  const std::vector<Value> slides = asList(*childrenValue);
  if (slides.empty()) return;

  const std::string variant = enumProp(element, "variant", "card");
  const float gap = space(Space::M);
  const float stripHeight = 236.0f;
  const std::string scrollKey = ctx.idPath + ":scroll";
  const std::string targetKey = ctx.idPath + ":target";

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::BeginChild("carousel", ImVec2(0.0f, stripHeight), ImGuiChildFlags_None,
                    ImGuiWindowFlags_HorizontalScrollbar);
  const float target = renderer.cachedMetric(targetKey, -1.0f);
  if (target >= 0.0f) {
    ImGui::SetScrollX(target);
    renderer.setCachedMetric(targetKey, -1.0f);
  }
  for (size_t index = 0; index < slides.size(); index++) {
    if (index > 0) ImGui::SameLine(0.0f, gap);
    ImGui::PushID(static_cast<int>(index));
    renderer.pushWidth(kCarouselCell);
    ImGui::BeginChild("slide", ImVec2(kCarouselCell, 0.0f), ImGuiChildFlags_AutoResizeY,
                      ImGuiWindowFlags_NoScrollbar);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (variant == "sunk") {
      SurfaceOptions options;
      options.fill = t.color.surfaceSunk;
      options.padding = space(Space::M);
      options.radius = radius(Radius::M);
      renderer.beginSurface(ctx, options);
      renderer.renderNode(slides[index], ctx, "slide." + std::to_string(index));
      renderer.endSurface();
    } else {
      renderer.renderNode(slides[index], ctx, "slide." + std::to_string(index));
    }
    ImGui::PopStyleVar();
    ImGui::EndChild();
    renderer.popWidth();
    ImGui::PopID();
  }
  renderer.setCachedMetric(scrollKey, ImGui::GetScrollX());
  ImGui::EndChild();
  ImGui::PopStyleVar(2);

  const float scroll = renderer.cachedMetric(scrollKey, 0.0f);
  const int pages = static_cast<int>(slides.size());
  const int currentPage =
      std::clamp(static_cast<int>(std::round(scroll / (kCarouselCell + gap))), 0, pages - 1);

  renderer.spacer(Space::S);
  const ImVec2 rowOrigin = ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos(ImVec2(rowOrigin.x, rowOrigin.y + 2.0f));
  if (renderer.iconOnlyButton("prev", "chevron-left", "tertiary", 22.0f, true)) {
    renderer.setCachedMetric(targetKey, std::max(0.0f, scroll - kCarouselCell - gap));
  }
  ImGui::SameLine(0.0f, space(Space::S));
  for (int page = 0; page < pages; page++) {
    ImGui::PushID(1000 + page);
    ImGui::SetCursorScreenPos(
        ImVec2(rowOrigin.x + 30.0f + static_cast<float>(page) * 16.0f, rowOrigin.y + 9.0f));
    ImGui::InvisibleButton("dot", ImVec2(12.0f, 12.0f));
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked())
      renderer.setCachedMetric(targetKey, static_cast<float>(page) * (kCarouselCell + gap));
    ImDrawList* draw = renderer.drawList();
    const ImVec2 dot = ImGui::GetItemRectMin();
    draw->AddCircleFilled(ImVec2(dot.x + 5.0f, dot.y + 5.0f), page == currentPage ? 4.0f : 3.0f,
                          col(page == currentPage ? t.color.accent
                                                  : (hovered ? t.color.textMuted
                                                             : t.color.borderStrong)));
    ImGui::PopID();
  }
  ImGui::SetCursorScreenPos(
      ImVec2(rowOrigin.x + 30.0f + static_cast<float>(pages) * 16.0f + space(Space::S),
             rowOrigin.y));
  if (renderer.iconOnlyButton("next", "chevron-right", "tertiary", 22.0f, true)) {
    const float maxScroll = std::max(0.0f, static_cast<float>(pages - 1) * (kCarouselCell + gap));
    renderer.setCachedMetric(targetKey, std::min(maxScroll, scroll + kCarouselCell + gap));
  }
  ImGui::SetCursorScreenPos(ImVec2(rowOrigin.x, rowOrigin.y + 30.0f));
  ImGui::Dummy(ImVec2(1.0f, 0.0f));
}

void separatorWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const std::string orientation = enumProp(element, "orientation", "horizontal");
  renderer.spacer(Space::XS);
  renderer.divider(orientation == "vertical");
  renderer.spacer(Space::XS);
}

// ─── Card blocks ────────────────────────────────────────────────────────────

float blockGap(const ElementNode& element) {
  const Value* gap = propOf(element, "gap");
  if (!gap || gap->isNull()) return space(Space::M);
  if (gap->tag() == Value::Tag::Number) return std::max(0.0f, static_cast<float>(gap->asNumber()));
  return space(spaceFromName(displayText(*gap), Space::M));
}

void cardBlockWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx,
                     int maxColumns) {
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  if (items.empty()) return;
  const std::string layout = enumProp(element, "layout", "grid");
  const float gap = blockGap(element);

  // The block's action applies to every card (React: onItemClick per card), not to the
  // block as a whole, and it is inert while the response is still streaming.
  const Value* action = propOf(element, "action");
  detail::CellDecorator decorate;
  if (action && !ctx.streaming) {
    decorate = [&renderer, action, &items](int index, ImVec2 min, ImVec2 max) {
      // A nested control (composite card footer button, link, ...) keeps priority.
      const bool childHovered = ImGui::IsAnyItemHovered();
      ImGui::SetCursorScreenPos(min);
      ImGui::InvisibleButton("card-action", ImVec2(max.x - min.x, max.y - min.y));
      const bool hovered = ImGui::IsItemHovered();
      if (hovered && !childHovered)
        renderer.drawList()->AddRect(min, max, col(tokens().color.accent, 0.35f),
                                     radius(Radius::M), 0, 1.0f);
      if (hovered && ImGui::IsItemClicked() && !childHovered) {
        std::string label = "Card " + std::to_string(index + 1);
        if (index >= 0 && index < static_cast<int>(items.size())) {
          if (const ElementNode* item = asElement(items[static_cast<size_t>(index)])) {
            const std::string id = propString(*item, "id");
            label = id.empty() ? item->typeName : id;
          }
        }
        renderer.triggerAction(*action, label);
      }
    };
  }

  if (layout == "carousel") {
    detail::renderCellStrip(renderer, ctx, items, kCarouselCell, gap, 264.0f, "cards", decorate);
  } else {
    const bool responsive = propBool(element, "responsive", true);
    int columns = responsive ? std::min(maxColumns, static_cast<int>(items.size()))
                             : static_cast<int>(items.size());
    detail::renderCellGrid(renderer, ctx, items, columns, gap, "cards", decorate);
  }
}

// Shared card surface for item widgets.
void itemSurfaceBegin(ImGuiRenderer& renderer, const NodeCtx& ctx, bool sunk = false) {
  SurfaceOptions options;
  options.padding = space(Space::M);
  options.radius = radius(Radius::M);
  options.fill = sunk ? tokens().color.surfaceSunk : tokens().color.surfaceAlt;
  renderer.beginSurface(ctx, options);
}

void renderFooter(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* footer = propOf(element, "footer");
  if (!footer || footer->tag() != Value::Tag::Object) return;
  const Value* price = footer->find("price");
  const Value* button = footer->find("button");
  if ((!price || price->isNull()) && (!button || button->isNull())) return;
  renderer.spacer(Space::S);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  if (price && !price->isNull()) {
    const float width = std::min(renderer.contentWidth() * 0.55f, intrinsicWidth(renderer, *price));
    renderer.pushWidth(width);
    renderer.renderNode(*price, ctx, "price");
    renderer.popWidth();
  }
  if (button && !button->isNull()) {
    const float buttonWidth = 120.0f;
    ImGui::SetCursorScreenPos(
        ImVec2(origin.x + renderer.contentWidth() - buttonWidth, origin.y));
    renderer.pushWidth(buttonWidth);
    renderer.renderNode(*button, ctx, "button");
    renderer.popWidth();
  }
  ImGui::SetCursorScreenPos(
      ImVec2(origin.x, std::max(ImGui::GetItemRectMax().y, origin.y) + 0.0f));
}

void snippetCardItemWidget(ImGuiRenderer& renderer, const ElementNode& element,
                           const NodeCtx& ctx) {
  itemSurfaceBegin(renderer, ctx);
  const Value* lhs = propOf(element, "lhs");
  const Value* rhs = propOf(element, "rhs");
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  if (lhs && !lhs->isNull()) {
    float rhsWidth = 0.0f;
    if (rhs && !rhs->isNull())
      rhsWidth = std::min(renderer.contentWidth() * 0.55f, intrinsicWidth(renderer, *rhs));
    renderer.pushWidth(std::max(60.0f, renderer.contentWidth() - rhsWidth - space(Space::S)));
    renderer.renderNode(*lhs, ctx, "lhs");
    renderer.popWidth();
  }
  float lhsHeight = ImGui::GetItemRectMax().y - origin.y;
  if (rhs && !rhs->isNull()) {
    const float rhsWidth = std::min(renderer.contentWidth() * 0.55f, intrinsicWidth(renderer, *rhs));
    ImGui::SetCursorScreenPos(ImVec2(origin.x + renderer.contentWidth() - rhsWidth, origin.y));
    renderer.pushWidth(rhsWidth);
    renderer.renderNode(*rhs, ctx, "rhs");
    renderer.popWidth();
    lhsHeight = std::max(lhsHeight, ImGui::GetItemRectMax().y - origin.y);
  }
  ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + lhsHeight));
  ImGui::Dummy(ImVec2(1.0f, 0.0f));
  renderer.endSurface();
}

void overviewCardItemWidget(ImGuiRenderer& renderer, const ElementNode& element,
                            const NodeCtx& ctx) {
  itemSurfaceBegin(renderer, ctx);
  if (const Value* top = propOf(element, "top")) {
    if (!top->isNull()) renderer.renderNode(*top, ctx, "top");
  }
  if (const Value* bottom = propOf(element, "bottom")) {
    if (!bottom->isNull()) {
      renderer.spacer(Space::S);
      renderer.renderNode(*bottom, ctx, "bottom");
    }
  }
  renderer.endSurface();
}

void contextCardItemWidget(ImGuiRenderer& renderer, const ElementNode& element,
                           const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string background = propString(element, "bgImageSrc");
  const bool gray = propString(element, "bgColor") == "gray";
  SurfaceOptions options;
  options.padding = space(Space::M);
  options.radius = radius(Radius::M);
  options.fill = gray ? t.color.surfaceSunk : t.color.surfaceAlt;
  renderer.beginSurface(ctx, options);

  if (!background.empty())
    detail::imageFromProvider(renderer, background, propString(element, "bgImageAlt"), 110.0f,
                              "image", radius(Radius::M));

  const Value* title = propOf(element, "title");
  if (title) {
    if (title->tag() == Value::Tag::Element) {
      renderer.renderNode(*title, ctx, "title");
    } else if (!title->isNull()) {
      renderer.textWrapped(TextRole::Large, displayText(*title), t.color.text);
    }
  }
  const std::string body = propString(element, "body");
  if (!body.empty()) {
    renderer.spacer(Space::XS);
    renderer.renderNode(makeElement("MarkDownRenderer", {{"textMarkdown", Value::string(body)}}),
                        ctx, "body");
  }
  renderer.endSurface();
}

void compositeCardItemWidget(ImGuiRenderer& renderer, const ElementNode& element,
                             const NodeCtx& ctx) {
  itemSurfaceBegin(renderer, ctx);
  if (const Value* header = propOf(element, "header")) {
    if (!header->isNull()) renderer.renderNode(*header, ctx, "header");
  }
  if (const Value* body = propOf(element, "body")) {
    const std::vector<Value> items = asList(*body);
    if (!items.empty()) {
      renderer.spacer(Space::S);
      for (size_t index = 0; index < items.size(); index++) {
        if (index > 0) renderer.spacer(Space::S);
        renderer.renderNode(items[index], ctx, "body." + std::to_string(index));
      }
    }
  }
  renderFooter(renderer, element, ctx);
  renderer.endSurface();
}

void visualCardItemWidget(ImGuiRenderer& renderer, const ElementNode& element,
                          const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  SurfaceOptions options;
  options.padding = space(Space::M);
  options.radius = radius(Radius::M);
  options.fill = t.color.surfaceAlt;
  renderer.beginSurface(ctx, options);

  detail::imageFromProvider(renderer, propString(element, "bgImageSrc"),
                            propString(element, "bgImageAlt"), 132.0f, "image",
                            radius(Radius::M));

  // Tag overlay on the image.
  const Value* tag = propOf(element, "tag");
  if (tag && !tag->isNull()) {
    renderer.spacer(Space::XS);
    if (tag->tag() == Value::Tag::Element) renderer.renderNode(*tag, ctx, "tag");
  }
  if (const Value* body = propOf(element, "body")) {
    renderer.spacer(Space::XS);
    renderer.renderNode(*body, ctx, "body");
  }
  renderer.endSurface();
}

// ─── Registration ───────────────────────────────────────────────────────────

void registerCardBlock(ImGuiRenderer& renderer, const std::string& blockName,
                       const std::string& itemName, int columns,
                       ComponentHandler itemHandler) {
  renderer.registerComponent(
      blockName,
      [columns](ImGuiRenderer& r, const ElementNode& element, const NodeCtx& ctx) {
        cardBlockWidget(r, element, ctx, columns);
      },
      "cards");
  renderer.registerComponent(itemName, std::move(itemHandler), "cards");
}

} // namespace

namespace detail {

void registerLayoutWidgets(ImGuiRenderer& renderer) {
  renderer.registerComponent("Stack", stackWidget, "layout");
  renderer.registerComponent("Card", cardWidget, "content");
  renderer.registerComponent("CardHeader", cardHeaderWidget, "content");
  renderer.registerComponent("Tabs", tabsWidget, "layout");
  renderer.registerComponent("TabItem", tabItemWidget, "layout");
  renderer.registerComponent("Accordion", accordionWidget, "layout");
  renderer.registerComponent("AccordionItem", accordionItemWidget, "layout");
  renderer.registerComponent("SectionBlock", sectionBlockWidget, "layout");
  renderer.registerComponent("SectionItem", sectionItemWidget, "layout");
  renderer.registerComponent("Modal", modalWidget, "layout");
  renderer.registerComponent("Carousel", carouselWidget, "layout");
  renderer.registerComponent("Separator", separatorWidget, "layout");
  renderer.markDataDescriptor("TabItem");

  registerCardBlock(renderer, "SnippetCardBlock", "SnippetCardItem", 3, snippetCardItemWidget);
  registerCardBlock(renderer, "OverviewCardBlock", "OverviewCardItem", 3,
                    overviewCardItemWidget);
  registerCardBlock(renderer, "ContextCardBlock", "ContextCardItem", 2, contextCardItemWidget);
  registerCardBlock(renderer, "CompositeCardBlock", "CompositeCardItem", 2,
                    compositeCardItemWidget);
  registerCardBlock(renderer, "VisualCardBlock", "VisualCardItem", 3, visualCardItemWidget);
}

} // namespace detail
} // namespace openui::imgui_ui
