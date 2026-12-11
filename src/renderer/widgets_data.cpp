// openui_imgui — widgets_data.cpp
// Table (sortable columns with formatted numbers), EditableTable (inline cell editing),
// ListBlock, EntityList and Steps.
#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <numeric>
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
using detail::makeElement;

struct ColumnData {
  std::string label;
  std::string type;
  std::vector<Value> values;
};

ColumnData readColumn(const ElementNode& column) {
  ColumnData data;
  data.label = propString(column, "label", propString(column, "header"));
  data.type = enumProp(column, "type", "string");
  if (const Value* values = propOf(column, "data")) data.values = asList(*values);
  return data;
}

std::string cellText(const Value& value, const std::string& type) {
  if (value.tag() == Value::Tag::Number) {
    const double number = value.asNumber();
    if (type == "number") {
      return std::fabs(number) >= 1000.0 ? formatNumber(number, 0) : formatNumber(number, 2);
    }
    return formatNumber(number, 2);
  }
  return displayText(value);
}

// ISO date `days` from today, used by the editable-table quick date menu.
std::string isoDateOffset(int days) {
  std::time_t now = std::time(nullptr);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &now);
#else
  localtime_r(&now, &tm);
#endif
  tm.tm_mday += days;
  std::mktime(&tm);
  char buffer[16] = {0};
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", &tm);
  return buffer;
}

bool looksLikeIsoDate(const std::string& text) {
  if (text.size() != 10 || text[4] != '-' || text[7] != '-') return false;
  for (size_t i = 0; i < text.size(); i++) {
    if (i == 4 || i == 7) continue;
    if (!std::isdigit(static_cast<unsigned char>(text[i]))) return false;
  }
  return true;
}

// ─── Table ──────────────────────────────────────────────────────────────────

// A header label that follows its column's alignment (numeric columns are right aligned,
// exactly like their values) and toggles sorting when clicked.
bool tableHeaderCell(const ColumnData& column, bool sorted, bool descending) {
  const DesignTokens& t = tokens();
  const bool numeric = column.type == "number";
  const float height = ImGui::GetTextLineHeight() + 5.0f;
  const float available = std::max(8.0f, ImGui::GetContentRegionAvail().x);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::PushID(column.label.c_str());
  ImGui::InvisibleButton("##header", ImVec2(available, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  ImDrawList* draw = ImGui::GetWindowDrawList();
  if (hovered)
    draw->AddRectFilled(origin, ImVec2(origin.x + available, origin.y + height),
                        col(t.color.text, 0.05f), radius(Radius::XS));
  pushFont(TextRole::SmallBold);
  const ImVec2 textSize = ImGui::CalcTextSize(column.label.c_str());
  float x = numeric ? origin.x + std::max(0.0f, available - textSize.x) : origin.x;
  const float y = origin.y + (height - textSize.y) * 0.5f;
  if (sorted) {
    const float midY = origin.y + height * 0.5f;
    const float direction = descending ? 1.0f : -1.0f;
    float caretX = numeric ? x - 13.0f : x + textSize.x + 5.0f;
    if (numeric && caretX < origin.x) caretX = x + textSize.x + 5.0f;
    if (caretX + 8.0f <= origin.x + available) {
      draw->AddTriangleFilled(ImVec2(caretX + 4.0f, midY + direction * 3.0f),
                              ImVec2(caretX, midY - direction * 2.0f),
                              ImVec2(caretX + 8.0f, midY - direction * 2.0f),
                              col(t.color.accent));
      if (!numeric) x = std::min(x, origin.x);
    }
  }
  draw->AddText(ImVec2(x, y), col(hovered ? t.color.text : t.color.textMuted),
                column.label.c_str());
  popFont();
  ImGui::PopID();
  return clicked;
}

// Severity keywords read as status text in a table cell; returning false keeps the
// cell's normal text colour.
bool severityTone(const std::string& text, ImVec4& out) {
  const DesignTokens& t = tokens();
  std::string lower;
  lower.reserve(text.size());
  for (char c : text)
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  for (const char* word : {"critical", "sev-1", "sev1", "sev-2", "failing", "failure",
                           "blocked", "breach", "outage", "down"}) {
    if (lower.find(word) != std::string::npos) {
      out = t.color.danger;
      return true;
    }
  }
  for (const char* word : {"degraded", "warning", "at risk", "investigating", "elevated"}) {
    if (lower.find(word) != std::string::npos) {
      out = t.color.warning;
      return true;
    }
  }
  if (lower == "healthy" || lower == "resolved" || lower == "operational") {
    out = t.color.success;
    return true;
  }
  return false;
}

bool isErrorColumn(const ColumnData& column) {
  if (column.type != "number") return false;
  std::string lower;
  for (char c : column.label)
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  return lower.find("error") != std::string::npos || lower.find('%') != std::string::npos;
}

// Numeric columns keep their preferred sort direction; both kinds stretch.
ImGuiTableColumnFlags columnFlags(const ColumnData& column) {
  return column.type == "number"
             ? ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_PreferSortDescending
             : ImGuiTableColumnFlags_WidthStretch;
}

void tableWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const Value* columnsValue = propOf(element, "columns");
  if (!columnsValue) return;
  std::vector<ColumnData> columns;
  for (const auto& item : asList(*columnsValue)) {
    if (const ElementNode* column = asElement(item)) columns.push_back(readColumn(*column));
  }
  if (columns.empty()) return;

  size_t rowCount = 0;
  for (const auto& column : columns) rowCount = std::max(rowCount, column.values.size());

  if (rowCount == 0) {
    renderer.text(TextRole::Small, "No data", t.color.textFaint);
    return;
  }

  // Paginate at ten rows per page (React DEFAULT_PAGE_SIZE); sorting applies first so
  // each page shows a contiguous slice of the ordered result.
  const int pageSize = 10;
  const int totalPages =
      std::max(1, static_cast<int>((rowCount + static_cast<size_t>(pageSize) - 1) /
                                   static_cast<size_t>(pageSize)));
  const std::string pageKey = ctx.idPath + ":table.page";
  int page = std::clamp(static_cast<int>(renderer.cachedMetric(pageKey, 0.0f)), 0,
                        totalPages - 1);
  const size_t firstRow = static_cast<size_t>(page) * static_cast<size_t>(pageSize);
  const size_t lastRow = std::min(rowCount, firstRow + static_cast<size_t>(pageSize));

  const std::string sortKey = ctx.idPath + ":table.sort";
  int sortColumn = static_cast<int>(renderer.cachedMetric(sortKey, -1.0f));
  if (sortColumn < 0 || sortColumn >= static_cast<int>(columns.size())) sortColumn = -1;
  bool sortDescending = renderer.cachedMetric(sortKey + ".desc", 0.0f) > 0.5f;
  int requestedColumn = -1;
  bool requestedDescending = false;

  // The table lives on a padded card surface so headers and numbers are inset like every
  // other panel instead of hugging the surrounding card edge.
  SurfaceOptions options;
  options.padding = space(Space::M);
  options.radius = radius(Radius::M);
  options.fill = t.color.surfaceAlt;
  renderer.beginSurface(ctx, options);

  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(space(Space::S), 5.0f));
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX;
  if (ImGui::BeginTable("table", static_cast<int>(columns.size()), flags)) {
    // Explicit stretch weights: ImGui's content-proportional default lets a short numeric
    // column swallow the row, which strands "Error rate %" hundreds of pixels away from
    // "p99 (ms)". Text columns carry the slack; metric columns stay near their headers.
    float weightSum = 0.0f;
    std::vector<float> weights(columns.size(), 1.0f);
    for (size_t index = 0; index < columns.size(); index++) {
      weights[index] = columns[index].type == "number" ? 0.55f : 1.0f;
      weightSum += weights[index];
    }
    if (weightSum <= 0.0f) {
      std::fill(weights.begin(), weights.end(), 1.0f);
      weightSum = static_cast<float>(columns.size());
    }
    for (size_t index = 0; index < columns.size(); index++)
      ImGui::TableSetupColumn(columns[index].label.c_str(),
                              columnFlags(columns[index]), weights[index]);

    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (size_t index = 0; index < columns.size(); index++) {
      ImGui::TableSetColumnIndex(static_cast<int>(index));
      const bool sorted = static_cast<int>(index) == sortColumn;
      if (tableHeaderCell(columns[index], sorted, sortDescending)) {
        requestedColumn = static_cast<int>(index);
        requestedDescending = sorted ? !sortDescending : columns[index].type == "number";
      }
    }
    if (requestedColumn >= 0) {
      sortColumn = requestedColumn;
      sortDescending = requestedDescending;
    }

    std::vector<size_t> order(rowCount);
    std::iota(order.begin(), order.end(), size_t{0});
    if (sortColumn >= 0) {
      const ColumnData& column = columns[static_cast<size_t>(sortColumn)];
      std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const Value left = a < column.values.size() ? column.values[a] : Value::null();
        const Value right = b < column.values.size() ? column.values[b] : Value::null();
        if (column.type == "number" || (left.tag() == Value::Tag::Number &&
                                        right.tag() == Value::Tag::Number)) {
          return openui::toNumber(left) < openui::toNumber(right);
        }
        return displayText(left) < displayText(right);
      });
      if (sortDescending) std::reverse(order.begin(), order.end());
    }

    for (size_t visible = firstRow; visible < lastRow; visible++) {
      const size_t row = order[visible];
      ImGui::TableNextRow();
      ImGui::PushID(static_cast<int>(row));
      for (size_t columnIndex = 0; columnIndex < columns.size(); columnIndex++) {
        ImGui::TableSetColumnIndex(static_cast<int>(columnIndex));
        const ColumnData& column = columns[columnIndex];
        if (row >= column.values.size()) continue;
        const Value& cell = column.values[row];
        if (cell.tag() == Value::Tag::Element) {
          ImGui::PushID(static_cast<int>(columnIndex));
          renderer.renderNode(cell, ctx, "cell." + std::to_string(row) + "." +
                                              std::to_string(columnIndex));
          ImGui::PopID();
          continue;
        }
        const std::string text = cellText(cell, column.type);
        ImVec4 color = t.color.text;
        if (column.type == "number") {
          if (isErrorColumn(column)) {
            const double value = openui::toNumber(cell);
            if (value >= 1.0) color = t.color.danger;
            else if (value >= 0.1) color = t.color.warning;
          }
          pushFont(TextRole::Mono);
          const float width = ImGui::CalcTextSize(text.c_str()).x;
          const float available = ImGui::GetContentRegionAvail().x;
          ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, available - width));
          ImGui::PushStyleColor(ImGuiCol_Text, color);
          ImGui::TextUnformatted(text.c_str());
          ImGui::PopStyleColor();
          popFont();
        } else {
          ImVec4 tone;
          if (severityTone(text, tone)) color = tone;
          ImGui::PushStyleColor(ImGuiCol_Text, color);
          ImGui::TextUnformatted(text.c_str());
          ImGui::PopStyleColor();
        }
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::PopStyleVar();

  if (requestedColumn >= 0) {
    renderer.setCachedMetric(sortKey, static_cast<float>(sortColumn));
    renderer.setCachedMetric(sortKey + ".desc", sortDescending ? 1.0f : 0.0f);
  }

  if (totalPages > 1) {
    renderer.spacer(Space::XS);
    const ImVec2 footer = ImGui::GetCursorScreenPos();
    const float controlsWidth = 132.0f;
    ImGui::SetCursorScreenPos(
        ImVec2(footer.x + renderer.contentWidth() - controlsWidth, footer.y + 2.0f));
    ImGui::PushID("table-pager");
    const bool canPrev = page > 0;
    if (!canPrev) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.35f);
    if (renderer.iconOnlyButton("prev", "chevron-left", "tertiary", 22.0f, true) && canPrev)
      renderer.setCachedMetric(pageKey, static_cast<float>(page - 1));
    if (!canPrev) ImGui::PopStyleVar();
    ImGui::SameLine(0.0f, space(Space::XS));
    ImGui::PushStyleColor(ImGuiCol_Text, t.color.textMuted);
    ImGui::Text("%d / %d", page + 1, totalPages);
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, space(Space::XS));
    const bool canNext = page + 1 < totalPages;
    if (!canNext) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.35f);
    if (renderer.iconOnlyButton("next", "chevron-right", "tertiary", 22.0f, true) && canNext)
      renderer.setCachedMetric(pageKey, static_cast<float>(page + 1));
    if (!canNext) ImGui::PopStyleVar();
    ImGui::PopID();
    ImGui::SetCursorScreenPos(ImVec2(footer.x, footer.y + 30.0f));
    ImGui::Dummy(ImVec2(1.0f, 0.0f));
  }

  renderer.endSurface();
}

void colWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  renderer.text(TextRole::Small, propString(element, "label"), tokens().color.textMuted);
}

// ─── EditableTable ──────────────────────────────────────────────────────────

struct EditColumn {
  std::string type;
  std::string key;
  std::string header;
  std::vector<std::pair<std::string, std::string>> options;
};

struct EditRow {
  std::string id;
  std::vector<std::string> values;
};

std::vector<EditColumn> readEditColumns(const ElementNode& element) {
  std::vector<EditColumn> columns;
  const Value* value = propOf(element, "columns");
  if (!value) return columns;
  for (const auto& item : asList(*value)) {
    const ElementNode* node = asElement(item);
    if (!node) continue;
    EditColumn column;
    column.type = enumProp(*node, "type", "text");
    column.key = propString(*node, "key");
    column.header = propString(*node, "header", column.key);
    if (const Value* options = propOf(*node, "options")) {
      for (const auto& option : asList(*options)) {
        const ElementNode* optionNode = asElement(option);
        if (!optionNode) continue;
        column.options.emplace_back(propString(*optionNode, "value"),
                                    propString(*optionNode, "label",
                                               propString(*optionNode, "value")));
      }
    }
    columns.push_back(std::move(column));
  }
  return columns;
}

std::vector<EditRow> readEditRows(const ElementNode& element) {
  std::vector<EditRow> rows;
  const Value* value = propOf(element, "data");
  if (!value) return rows;
  for (const auto& item : asList(*value)) {
    const ElementNode* node = asElement(item);
    if (!node) continue;
    EditRow row;
    row.id = propString(*node, "id");
    if (const Value* values = propOf(*node, "values")) {
      for (const auto& cell : asList(*values)) row.values.push_back(displayText(cell));
    }
    rows.push_back(std::move(row));
  }
  return rows;
}

void editableTableWidget(ImGuiRenderer& renderer, const ElementNode& element,
                         const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string name = propString(element, "name", "editable");
  const std::vector<EditColumn> columns = readEditColumns(element);
  if (columns.empty()) return;
  const std::vector<EditRow> rows = readEditRows(element);

  FormState& state = renderer.form("table:" + name);
  const std::string draftPrefix = "draft:";
  auto draftKey = [&](size_t row, size_t column) {
    return draftPrefix + std::to_string(row) + ":" + std::to_string(column);
  };
  auto cellValue = [&](size_t row, size_t column) -> std::string {
    auto it = state.fields.find(draftKey(row, column));
    if (it != state.fields.end()) return displayText(it->second.value);
    if (row < rows.size() && column < rows[row].values.size()) return rows[row].values[column];
    return std::string();
  };

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("editable-frame", ImVec2(renderer.contentWidth(), 0.0f),
                    ImGuiChildFlags_AutoResizeY,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(space(Space::S), 5.0f));
  const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                ImGuiTableFlags_SizingStretchProp;
  if (ImGui::BeginTable("editable", static_cast<int>(columns.size()), flags)) {
    for (const auto& column : columns) ImGui::TableSetupColumn(column.header.c_str());
    ImGui::TableHeadersRow();

    for (size_t row = 0; row < rows.size(); row++) {
      ImGui::TableNextRow();
      ImGui::PushID(static_cast<int>(row));
      for (size_t columnIndex = 0; columnIndex < columns.size(); columnIndex++) {
        ImGui::TableSetColumnIndex(static_cast<int>(columnIndex));
        const EditColumn& column = columns[columnIndex];
        std::string text = cellValue(row, columnIndex);
        ImGui::PushID(static_cast<int>(columnIndex));
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 4.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, radius(Radius::XS));
        const bool invalid =
            (column.type == "date-single" && !text.empty() && !looksLikeIsoDate(text)) ||
            (column.type == "url" && !text.empty() && text.rfind("http://", 0) != 0 &&
             text.rfind("https://", 0) != 0);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, t.color.surfaceSunk);
        ImGui::PushStyleColor(ImGuiCol_Border, invalid ? t.color.danger : t.color.border);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        bool changed = false;
        if (column.type == "select" && !column.options.empty()) {
          std::string display = text;
          for (const auto& option : column.options)
            if (option.first == text) display = option.second;
          if (ImGui::BeginCombo("##cell", display.c_str())) {
            for (const auto& option : column.options) {
              if (ImGui::Selectable(option.second.c_str(), option.first == text)) {
                text = option.first;
                changed = true;
              }
            }
            ImGui::EndCombo();
          }
        } else if (column.type == "date-single") {
          ImGui::SetNextItemWidth(-28.0f);
          if (ImGui::InputTextWithHint("##cell", "YYYY-MM-DD", &text)) changed = true;
          ImGui::SameLine(0.0f, 2.0f);
          if (renderer.iconOnlyButton("date-pick", "calendar", "tertiary", 18.0f, false))
            ImGui::OpenPopup("##date-menu");
          if (ImGui::BeginPopup("##date-menu")) {
            const struct {
              const char* label;
              int days;
            } quick[] = {{"Today", 0}, {"Tomorrow", 1}, {"In a week", 7}, {"In two weeks", 14}};
            for (const auto& entry : quick) {
              if (ImGui::Selectable(entry.label)) {
                text = isoDateOffset(entry.days);
                changed = true;
              }
            }
            ImGui::EndPopup();
          }
        } else if (column.type == "url") {
          ImGui::SetNextItemWidth(-28.0f);
          if (ImGui::InputTextWithHint("##cell", "https://", &text)) changed = true;
          ImGui::SameLine(0.0f, 2.0f);
          if (renderer.iconOnlyButton("url-open", "external-link", "tertiary", 18.0f, false) &&
              !text.empty())
            renderer.openExternal(text);
        } else {
          ImGuiInputTextFlags inputFlags = ImGuiInputTextFlags_None;
          if (column.type == "number") inputFlags |= ImGuiInputTextFlags_CharsScientific;
          if (ImGui::InputText("##cell", &text, inputFlags)) changed = true;
        }
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
        if (changed) {
          FormFieldState& field = state.fields[draftKey(row, columnIndex)];
          field.value = Value::string(text);
          field.touched = true;
        }
        ImGui::PopID();
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::PopStyleVar();
  ImGui::EndChild();
  ImGui::PopStyleVar();

  renderer.spacer(Space::S);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  if (renderer.button("Save changes", "primary", "normal", "small")) {
    std::vector<Value> payload;
    for (size_t row = 0; row < rows.size(); row++) {
      std::vector<Value> values;
      for (size_t column = 0; column < columns.size(); column++) {
        const std::string text = cellValue(row, column);
        if (columns[column].type == "number") values.push_back(Value::number(openui::jsToNumber(text)));
        else values.push_back(Value::string(text));
      }
      payload.push_back(Value::object({{"id", Value::string(rows[row].id)},
                                       {"values", Value::array(std::move(values))}}));
    }
    Value object = Value::object({});
    object.set("rows", Value::array(std::move(payload)));
    if (!ctx.formName.empty()) renderer.form(ctx.formName).fields[name].value = object;
    openui::Store* store = renderer.store();
    if (store) {
      if (!ctx.formName.empty()) {
        Value formValue = store->get(ctx.formName);
        if (formValue.tag() != Value::Tag::Object) formValue = Value::object({});
        formValue.set(name, object);
        store->set(ctx.formName, formValue);
      } else {
        store->set(name, object);
      }
    }
    renderer.toast("Table saved", ToastKind::Success);
  }
  ImGui::SameLine(0.0f, space(Space::S));
  if (renderer.button("Reset", "tertiary", "normal", "small")) {
    for (size_t row = 0; row < rows.size(); row++)
      for (size_t column = 0; column < columns.size(); column++)
        state.fields.erase(draftKey(row, column));
    renderer.toast("Table reset", ToastKind::Info);
  }
  ImGui::SetCursorScreenPos(ImVec2(origin.x, ImGui::GetItemRectMax().y));
  (void)t;
}

// ─── ListBlock ──────────────────────────────────────────────────────────────

void listItemBody(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx,
                  int index, const std::string& variant, bool compact) {
  const DesignTokens& t = tokens();
  const std::string title = propString(element, "title");
  const std::string subtitle = propString(element, "subtitle");
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const float rowHeight = compact ? 34.0f : 46.0f;

  ImGui::PushID(index);
  ImGui::InvisibleButton("list-row", ImVec2(width, rowHeight));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  ImDrawList* draw = renderer.drawList();
  if (hovered) draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + rowHeight),
                                   col(t.color.surfaceAlt), radius(Radius::S));

  float textX = origin.x + 4.0f;
  if (variant == "image") {
    const float thumb = rowHeight - 10.0f;
    detail::drawImagePlaceholder(draw, ImVec2(origin.x + 2.0f, origin.y + 5.0f),
                                  ImVec2(origin.x + 2.0f + thumb, origin.y + 5.0f + thumb),
                                  std::string(), "image", radius(Radius::XS));
    textX = origin.x + thumb + 14.0f;
  } else {
    const ImVec2 badgeCenter(origin.x + 14.0f, origin.y + rowHeight * 0.5f);
    draw->AddCircleFilled(badgeCenter, 11.0f, col(t.color.accentSoft));
    const std::string number = std::to_string(index + 1);
    pushFont(TextRole::SmallBold);
    const ImVec2 numberSize = ImGui::CalcTextSize(number.c_str());
    draw->AddText(ImVec2(badgeCenter.x - numberSize.x * 0.5f,
                         badgeCenter.y - numberSize.y * 0.5f),
                  col(t.color.accent), number.c_str());
    popFont();
    textX = origin.x + 34.0f;
  }

  pushFont(TextRole::Body);
  const float titleHeight = lineHeight(TextRole::Body);
  draw->AddText(ImVec2(textX, origin.y + (compact ? (rowHeight - titleHeight) * 0.5f : 8.0f)),
                col(t.color.text), title.c_str());
  popFont();
  if (!subtitle.empty())
    draw->AddText(font(TextRole::Small), lineHeight(TextRole::Small),
                  ImVec2(textX, origin.y + 8.0f + titleHeight + 1.0f), col(t.color.textMuted),
                  subtitle.c_str());

  const std::string actionLabel = propString(element, "actionLabel");
  if (!actionLabel.empty() && !compact) {
    pushFont(TextRole::SmallBold);
    const float labelWidth = ImGui::CalcTextSize(actionLabel.c_str()).x;
    popFont();
    draw->AddText(ImVec2(origin.x + width - labelWidth - 18.0f,
                         origin.y + (rowHeight - lineHeight(TextRole::SmallBold)) * 0.5f),
                  col(hovered ? t.color.accent : t.color.textMuted), actionLabel.c_str());
    drawIcon(draw, "chevron-right",
             ImVec2(origin.x + width - 8.0f, origin.y + rowHeight * 0.5f), 12.0f,
             col(hovered ? t.color.accent : t.color.textFaint));
  }

  if (clicked) {
    const Value* action = propOf(element, "action");
    if (action && openui::isActionPlan(*action)) renderer.triggerAction(*action, title);
    else if (!actionLabel.empty()) renderer.sendToAssistant(actionLabel);
  }
  ImGui::PopID();
  (void)ctx;
}

void listItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  listItemBody(renderer, element, ctx, 0, "number", false);
}

void listBlockWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  const std::string variant = enumProp(element, "variant", "number");
  const bool compact = enumProp(element, "size", "default") == "small";
  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    if (!item) continue;
    listItemBody(renderer, *item, ctx, static_cast<int>(index), variant, compact);
  }
}

// ─── EntityList ─────────────────────────────────────────────────────────────

struct EntityRow {
  std::string left;
  std::string right;
  bool numeric = false;
};

// Numeric rows carry currency and unit suffixes as plain strings ("$9682", "-$1200.50"), so
// the thousands separators are inserted textually: everything before the first digit (sign,
// currency symbol) and everything after the integer run (fraction, unit) is kept verbatim.
std::string groupThousands(const std::string& text) {
  const size_t firstDigit = text.find_first_of("0123456789");
  if (firstDigit == std::string::npos) return text;
  size_t integerEnd = firstDigit;
  while (integerEnd < text.size() && std::isdigit(static_cast<unsigned char>(text[integerEnd])))
    integerEnd++;
  if (integerEnd - firstDigit < 4) return text; // nothing to group below a thousand
  std::string grouped;
  int digits = 0;
  for (size_t index = integerEnd; index-- > firstDigit;) {
    grouped.push_back(text[index]);
    if (++digits % 3 == 0 && index > firstDigit) grouped.push_back(',');
  }
  std::reverse(grouped.begin(), grouped.end());
  return text.substr(0, firstDigit) + grouped + text.substr(integerEnd);
}

EntityRow readEntityRow(const Value& value) {
  EntityRow row;
  const ElementNode* node = asElement(value);
  if (node) {
    row.left = propString(*node, "left");
    row.right = propString(*node, "right");
    row.numeric = enumProp(*node, "rightVariant", "text") == "number";
  } else if (value.tag() == Value::Tag::Object) {
    row.left = displayText(value.get("left"));
    row.right = displayText(value.get("right"));
    row.numeric = displayText(value.get("rightVariant")) == "number";
  } else {
    row.left = displayText(value);
  }
  if (row.numeric) row.right = groupThousands(row.right);
  return row;
}

void entityRow(ImGuiRenderer& renderer, const EntityRow& row, bool emphasized, bool numericMono) {
  const DesignTokens& t = tokens();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const float height = lineHeight(TextRole::Body) + 8.0f;
  ImDrawList* draw = renderer.drawList();
  pushFont(emphasized ? TextRole::BodyBold : TextRole::Body);
  const float textHeight = lineHeight(emphasized ? TextRole::BodyBold : TextRole::Body);
  draw->AddText(ImVec2(origin.x, origin.y + (height - textHeight) * 0.5f),
                col(emphasized ? t.color.text : t.color.textMuted), row.left.c_str());
  popFont();
  pushFont(numericMono || row.numeric ? TextRole::Mono : (emphasized ? TextRole::BodyBold : TextRole::Body));
  const float rightFontSize = ImGui::GetFontSize();
  const ImVec2 rightSize = ImGui::CalcTextSize(row.right.c_str());
  draw->AddText(ImGui::GetFont(), rightFontSize,
                ImVec2(origin.x + width - rightSize.x, origin.y + (height - rightSize.y) * 0.5f),
                col(emphasized ? t.color.text : t.color.text), row.right.c_str());
  popFont();
  ImGui::Dummy(ImVec2(width, height));
}

void entityListWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  const std::string size = enumProp(element, "size", "default");
  const bool small = size == "small";
  const Value* rows = propOf(element, "rows");
  const Value* header = propOf(element, "header");
  const Value* footer = propOf(element, "footer");

  if (!small && header && !header->isNull()) {
    entityRow(renderer, readEntityRow(*header), true, false);
    renderer.divider();
  }
  if (rows) {
    for (const auto& value : asList(*rows)) entityRow(renderer, readEntityRow(value), false, small);
  }
  if (!small && footer && !footer->isNull()) {
    renderer.divider();
    entityRow(renderer, readEntityRow(*footer), true, false);
  }
  (void)t;
}

// ─── Steps ──────────────────────────────────────────────────────────────────

void stepsWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const Value* itemsValue = propOf(element, "items");
  if (!itemsValue) return;
  const std::vector<Value> items = asList(*itemsValue);
  if (items.empty()) return;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  float y = origin.y;
  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    if (!item) continue;
    ImGui::PushID(static_cast<int>(index));
    const std::string title = propString(*item, "title");
    const bool last = index + 1 == items.size();
    const float startY = y;
    // Title line.
    const ImVec2 rowOrigin(origin.x, y);
    const float circleSize = 22.0f;
    ImDrawList* draw = renderer.drawList();
    draw->AddCircleFilled(ImVec2(rowOrigin.x + circleSize * 0.5f, rowOrigin.y + circleSize * 0.5f),
                          circleSize * 0.5f, col(t.color.accentSoft));
    const std::string number = std::to_string(index + 1);
    pushFont(TextRole::SmallBold);
    const ImVec2 numberSize = ImGui::CalcTextSize(number.c_str());
    draw->AddText(ImVec2(rowOrigin.x + circleSize * 0.5f - numberSize.x * 0.5f,
                         rowOrigin.y + circleSize * 0.5f - numberSize.y * 0.5f),
                  col(t.color.accent), number.c_str());
    popFont();
    renderer.pushWidth(renderer.contentWidth() - circleSize - space(Space::M));
    ImGui::SetCursorScreenPos(ImVec2(rowOrigin.x + circleSize + space(Space::M), rowOrigin.y + 1.0f));
    renderer.textWrapped(TextRole::BodyBold, title, t.color.text);
    const Value* details = propOf(*item, "details");
    if (details && !details->isNull()) {
      const std::string text = displayText(*details);
      if (!text.empty())
        renderer.renderNode(
            makeElement("MarkDownRenderer", {{"textMarkdown", Value::string(text)}}), ctx,
            "details." + std::to_string(index));
    }
    renderer.popWidth();
    const float contentBottom = ImGui::GetCursorScreenPos().y;
    ImGui::SetCursorScreenPos(ImVec2(rowOrigin.x, contentBottom));
    const float endY = std::max(contentBottom, startY + circleSize);
    if (!last)
      draw->AddLine(ImVec2(rowOrigin.x + circleSize * 0.5f, startY + circleSize + 2.0f),
                    ImVec2(rowOrigin.x + circleSize * 0.5f, endY + space(Space::M) - 2.0f),
                    col(t.color.border), 1.5f);
    y = endY + space(Space::M);
    ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
    ImGui::PopID();
  }
  ImGui::Dummy(ImVec2(renderer.contentWidth(), 0.0f));
  (void)ctx;
}

void stepsItemWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  renderer.text(TextRole::BodyBold, propString(element, "title"), tokens().color.text);
  const std::string details = propString(element, "details");
  if (!details.empty()) renderer.textWrapped(TextRole::Small, details, tokens().color.textMuted);
}

} // namespace

namespace detail {

void registerDataWidgets(ImGuiRenderer& renderer) {
  renderer.registerComponent("Table", tableWidget, "tables");
  renderer.registerComponent("Col", colWidget, "tables");
  renderer.registerComponent("EditableTable", editableTableWidget, "tables");
  renderer.registerComponent("ListBlock", listBlockWidget, "data");
  renderer.registerComponent("ListItem", listItemWidget, "data");
  renderer.registerComponent("EntityList", entityListWidget, "data");
  renderer.registerComponent("Steps", stepsWidget, "layout");
  renderer.registerComponent("StepsItem", stepsItemWidget, "layout");
  for (const char* name : {"Col", "ListItem", "StepsItem"}) renderer.markDataDescriptor(name);
}

} // namespace detail
} // namespace openui::imgui_ui
