// openui_imgui — widgets_charts.cpp
// GPU charts on ImPlot: bar (grouped/stacked/horizontal), line, area, pie/donut, radial,
// radar (custom polar draw), single stacked bar and scatter — plus the data descriptors
// (Series, Slice, ScatterSeries, Point) that feed them.
#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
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
using detail::asNumbers;
using detail::asStrings;
using detail::enumProp;
using detail::formatCompact;
using detail::formatNumber;
using detail::toneColor;

constexpr float kDefaultHeight = 220.0f;

struct SeriesData {
  std::string name;
  std::vector<double> values;
};

std::vector<SeriesData> readSeries(const ElementNode& element) {
  std::vector<SeriesData> series;
  const Value* value = propOf(element, "series");
  if (!value) return series;
  for (const auto& item : asList(*value)) {
    const ElementNode* node = asElement(item);
    if (node) {
      SeriesData entry;
      entry.name = propString(*node, "category",
                              propString(*node, "name", "Series " + std::to_string(series.size() + 1)));
      if (const Value* values = propOf(*node, "values")) entry.values = asNumbers(*values);
      series.push_back(std::move(entry));
      continue;
    }
    if (item.tag() == Value::Tag::Object) {
      SeriesData entry;
      entry.name = displayText(item.get("category"));
      if (entry.name.empty()) entry.name = displayText(item.get("name"));
      entry.values = asNumbers(item.get("values"));
      series.push_back(std::move(entry));
    }
  }
  return series;
}

std::vector<std::string> readLabels(const ElementNode& element) {
  const Value* value = propOf(element, "labels");
  return value ? asStrings(*value) : std::vector<std::string>();
}

float chartHeight(const ElementNode& element, float fallback = kDefaultHeight) {
  const double height = propNumber(element, "height", fallback);
  return std::max(120.0f, static_cast<float>(height));
}

void pushSeriesColors(int index) {
  ImPlot::PushStyleColor(ImPlotCol_Fill, seriesColor(index));
  ImPlot::PushStyleColor(ImPlotCol_Line, seriesColor(index));
  ImPlot::PushStyleColor(ImPlotCol_MarkerFill, seriesColor(index));
  ImPlot::PushStyleColor(ImPlotCol_MarkerOutline, seriesColor(index));
}

void popSeriesColors() { ImPlot::PopStyleColor(4); }

// Chart shell: rounded surface + plot area. `body` draws inside BeginPlot.
template <typename Body>
void chartShell(ImGuiRenderer& renderer, const NodeCtx& ctx, const char* id, float height,
                ImPlotFlags flags, Body body) {
  SurfaceOptions options;
  options.padding = space(Space::S);
  options.radius = radius(Radius::M);
  options.fill = tokens().color.surface;
  renderer.beginSurface(ctx, options);
  renderer.pushWidth(renderer.contentWidth());
  if (ImPlot::BeginPlot(id, ImVec2(renderer.contentWidth(), height), flags)) {
    body();
    ImPlot::EndPlot();
  }
  renderer.popWidth();
  renderer.endSurface();
}

// ─── Bars ───────────────────────────────────────────────────────────────────

void barChartWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx,
                    bool horizontal) {
  const std::vector<std::string> labels = readLabels(element);
  const std::vector<SeriesData> series = readSeries(element);
  if (labels.empty() || series.empty()) return;
  const bool stacked = enumProp(element, "variant", "grouped") == "stacked";
  const std::string xLabel = propString(element, "xLabel");
  const std::string yLabel = propString(element, "yLabel");
  const float height = chartHeight(element, horizontal ? 240.0f : kDefaultHeight);

  std::vector<const char*> names;
  names.reserve(series.size());
  for (const auto& entry : series) names.push_back(entry.name.c_str());
  std::vector<double> values;
  values.reserve(series.size() * labels.size());
  for (size_t item = 0; item < labels.size(); item++) {
    for (size_t group = 0; group < series.size(); group++) {
      values.push_back(item < series[group].values.size() ? series[group].values[item] : 0.0);
    }
  }
  std::vector<const char*> labelPointers;
  labelPointers.reserve(labels.size());
  for (const auto& label : labels) labelPointers.push_back(label.c_str());

  chartShell(renderer, ctx, "##bars", height, ImPlotFlags_None, [&] {
    if (horizontal) {
      ImPlot::SetupAxes(yLabel.empty() ? nullptr : yLabel.c_str(),
                        xLabel.empty() ? nullptr : xLabel.c_str(), ImPlotAxisFlags_AutoFit,
                        ImPlotAxisFlags_AutoFit);
      ImPlot::SetupAxisTicks(ImAxis_Y1, 0, static_cast<double>(labels.size()) - 1.0,
                             static_cast<int>(labels.size()), labelPointers.data(), true);
    } else {
      ImPlot::SetupAxes(xLabel.empty() ? nullptr : xLabel.c_str(),
                        yLabel.empty() ? nullptr : yLabel.c_str(), ImPlotAxisFlags_AutoFit,
                        ImPlotAxisFlags_AutoFit);
      ImPlot::SetupAxisTicks(ImAxis_X1, 0, static_cast<double>(labels.size()) - 1.0,
                             static_cast<int>(labels.size()), labelPointers.data(), true);
    }
    if (series.size() > 1)
      ImPlot::SetupLegend(ImPlotLocation_North, ImPlotLegendFlags_Horizontal |
                                                    ImPlotLegendFlags_NoButtons);
    ImPlot::PushColormap(seriesColormapName());
    ImPlotBarGroupsFlags flags = ImPlotBarGroupsFlags_None;
    if (horizontal) flags |= ImPlotBarGroupsFlags_Horizontal;
    if (stacked) flags |= ImPlotBarGroupsFlags_Stacked;
    ImPlot::PlotBarGroups(names.data(), values.data(), static_cast<int>(series.size()),
                          static_cast<int>(labels.size()), 0.72, 0.0, flags);
    ImPlot::PopColormap();
  });
}

void horizontalBarChartWidget(ImGuiRenderer& renderer, const ElementNode& element,
                              const NodeCtx& ctx) {
  barChartWidget(renderer, element, ctx, true);
}

// ─── Lines and areas ────────────────────────────────────────────────────────

// Catmull-Rom resampling used for the "natural" line/area variants.
std::vector<double> smooth(const std::vector<double>& values, int subdivisions = 8) {
  if (values.size() < 3) return values;
  std::vector<double> out;
  out.reserve((values.size() - 1) * subdivisions + 1);
  auto at = [&values](int index) -> double {
    const int last = static_cast<int>(values.size()) - 1;
    return values[static_cast<size_t>(std::clamp(index, 0, last))];
  };
  for (int i = 0; i < static_cast<int>(values.size()) - 1; i++) {
    const double p0 = at(i - 1);
    const double p1 = at(i);
    const double p2 = at(i + 1);
    const double p3 = at(i + 2);
    for (int step = 0; step < subdivisions; step++) {
      const double t = static_cast<double>(step) / static_cast<double>(subdivisions);
      const double t2 = t * t;
      const double t3 = t2 * t;
      const double value =
          0.5 * ((2.0 * p1) + (-p0 + p2) * t + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 +
                 (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t3);
      out.push_back(value);
    }
  }
  out.push_back(values.back());
  return out;
}

void lineChartWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx,
                     bool area) {
  const std::vector<std::string> labels = readLabels(element);
  const std::vector<SeriesData> series = readSeries(element);
  if (series.empty()) return;
  const std::string variant = enumProp(element, "variant", "linear");
  const std::string xLabel = propString(element, "xLabel");
  const std::string yLabel = propString(element, "yLabel");
  const float height = chartHeight(element);

  chartShell(renderer, ctx, area ? "##area" : "##line", height,
             ImPlotFlags_Crosshairs, [&] {
               ImPlot::SetupAxes(xLabel.empty() ? nullptr : xLabel.c_str(),
                                 yLabel.empty() ? nullptr : yLabel.c_str(),
                                 ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
               if (!labels.empty()) {
                 std::vector<const char*> labelPointers;
                 labelPointers.reserve(labels.size());
                 for (const auto& label : labels) labelPointers.push_back(label.c_str());
                 ImPlot::SetupAxisTicks(ImAxis_X1, 0,
                                        static_cast<double>(labels.size()) - 1.0,
                                        static_cast<int>(labels.size()), labelPointers.data(),
                                        true);
               }
               if (series.size() > 1)
                 ImPlot::SetupLegend(ImPlotLocation_North,
                                     ImPlotLegendFlags_Horizontal | ImPlotLegendFlags_NoButtons);
               for (size_t index = 0; index < series.size(); index++) {
                 const std::vector<double>& values = series[index].values;
                 if (values.empty()) continue;
                 pushSeriesColors(static_cast<int>(index));
                 if (variant == "step") {
                   std::vector<double> xs(values.size());
                   for (size_t i = 0; i < xs.size(); i++) xs[i] = static_cast<double>(i);
                   if (area)
                     ImPlot::PlotStairs(series[index].name.c_str(), xs.data(), values.data(),
                                        static_cast<int>(values.size()),
                                        ImPlotStairsFlags_Shaded);
                   else
                     ImPlot::PlotStairs(series[index].name.c_str(), xs.data(), values.data(),
                                        static_cast<int>(values.size()));
                 } else if (variant == "natural") {
                   const std::vector<double> smoothed = smooth(values);
                   const double scale =
                       values.size() > 1
                           ? static_cast<double>(values.size() - 1) /
                                 static_cast<double>(smoothed.size() - 1)
                           : 1.0;
                   std::vector<double> xs(smoothed.size());
                   for (size_t i = 0; i < xs.size(); i++) xs[i] = static_cast<double>(i) * scale;
                   if (area)
                     ImPlot::PlotShaded(series[index].name.c_str(), xs.data(), smoothed.data(),
                                        static_cast<int>(smoothed.size()), 0.0);
                   ImPlot::PlotLine(series[index].name.c_str(), xs.data(), smoothed.data(),
                                    static_cast<int>(smoothed.size()));
                 } else {
                   std::vector<double> xs(values.size());
                   for (size_t i = 0; i < xs.size(); i++) xs[i] = static_cast<double>(i);
                   if (area)
                     ImPlot::PlotShaded(series[index].name.c_str(), xs.data(), values.data(),
                                        static_cast<int>(values.size()), 0.0);
                   ImPlot::PlotLine(series[index].name.c_str(), xs.data(), values.data(),
                                    static_cast<int>(values.size()));
                 }
                 popSeriesColors();
               }
             });
}

void areaChartWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  lineChartWidget(renderer, element, ctx, true);
}

// ─── Pie / radial ───────────────────────────────────────────────────────────

std::vector<std::pair<std::string, double>> readSlices(const ElementNode& element) {
  std::vector<std::pair<std::string, double>> slices;
  const Value* labelsValue = propOf(element, "labels");
  const Value* valuesValue = propOf(element, "values");
  if (valuesValue && valuesValue->tag() == Value::Tag::Array) {
    const std::vector<std::string> labels = labelsValue ? asStrings(*labelsValue)
                                                        : std::vector<std::string>();
    const std::vector<double> values = asNumbers(*valuesValue);
    for (size_t index = 0; index < values.size(); index++) {
      std::string label = index < labels.size() ? labels[index]
                                                : "Slice " + std::to_string(index + 1);
      slices.emplace_back(std::move(label), values[index]);
    }
  } else if (labelsValue && labelsValue->tag() == Value::Tag::Array) {
    for (const auto& item : labelsValue->asArray()) {
      const ElementNode* slice = asElement(item);
      if (!slice) continue;
      slices.emplace_back(propString(*slice, "category", "Slice"),
                          propNumber(*slice, "value", 0.0));
    }
  }
  return slices;
}

void pieChartWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::vector<std::pair<std::string, double>> slices = readSlices(element);
  if (slices.empty()) return;
  const std::string variant = enumProp(element, "variant", "pie");
  const bool donut = variant == "donut";
  const bool semi = enumProp(element, "appearance", "circular") == "semiCircular";
  const float height = chartHeight(element, 260.0f);

  std::vector<const char*> names;
  std::vector<double> values;
  double total = 0.0;
  for (const auto& slice : slices) {
    const double value = std::max(0.0, slice.second);
    names.push_back(slice.first.c_str());
    values.push_back(value);
    total += value;
  }
  if (total <= 0.0) {
    renderer.text(TextRole::Small, "No data", tokens().color.textFaint);
    return;
  }

  chartShell(renderer, ctx, "##pie", height,
             ImPlotFlags_Equal | ImPlotFlags_NoLegend | ImPlotFlags_NoFrame, [&] {
               ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoDecorations,
                                 ImPlotAxisFlags_NoDecorations);
               ImPlot::PushColormap(seriesColormapName());
               ImDrawList* draw = ImPlot::GetPlotDrawList();
               const ImVec2 plotPos = ImPlot::GetPlotPos();
               const ImVec2 plotSize = ImPlot::GetPlotSize();
               if (semi) draw->PushClipRect(plotPos, ImVec2(plotPos.x + plotSize.x,
                                                            plotPos.y + plotSize.y * 0.55f),
                                            true);
               ImPlot::PlotPieChart(names.data(), values.data(), static_cast<int>(slices.size()),
                                    0.5, 0.5, semi ? 0.68 : 0.44, "%.0f", 90.0);
               if (semi) draw->PopClipRect();
               if (donut) {
                 const ImVec2 center = ImPlot::PlotToPixels(0.5, 0.5);
                 const float radius = std::min(plotSize.x, plotSize.y) * 0.44f * 0.55f;
                 if (radius > 1.0f) {
                   draw->AddCircleFilled(center, radius, col(tokens().color.surface), 64);
                   draw->AddCircle(center, radius, col(tokens().color.border), 64, 1.0f);
                   pushFont(TextRole::H2);
                   const std::string totalText = formatCompact(total);
                   const ImVec2 textSize = ImGui::CalcTextSize(totalText.c_str());
                   draw->AddText(ImVec2(center.x - textSize.x * 0.5f,
                                        center.y - textSize.y * 0.5f),
                                 col(tokens().color.text), totalText.c_str());
                   popFont();
                 }
               }
               ImPlot::PopColormap();
             });

  // Legend row with values and percentages.
  renderer.spacer(Space::S);
  const float startX = ImGui::GetCursorScreenPos().x;
  float x = startX;
  float y = ImGui::GetCursorScreenPos().y;
  for (size_t index = 0; index < slices.size(); index++) {
    const std::string label = slices[index].first;
    const double percent = std::max(0.0, slices[index].second) / total * 100.0;
    char buffer[96];
    std::snprintf(buffer, sizeof(buffer), "%s  %.0f%%", label.c_str(), percent);
    pushFont(TextRole::XSmall);
    const float width = ImGui::CalcTextSize(buffer).x;
    if (x > startX && x + width + 14.0f > startX + renderer.contentWidth()) {
      x = startX;
      y += lineHeight(TextRole::XSmall) + 4.0f;
    }
    renderer.drawList()->AddCircleFilled(ImVec2(x + 4.0f, y + 7.0f), 3.5f,
                                         col(seriesColor(static_cast<int>(index))));
    renderer.drawList()->AddText(ImVec2(x + 12.0f, y), col(tokens().color.textMuted), buffer);
    popFont();
    x += width + 20.0f;
  }
  ImGui::SetCursorScreenPos(ImVec2(startX, y + lineHeight(TextRole::XSmall) + 4.0f));
  ImGui::Dummy(ImVec2(renderer.contentWidth(), 0.0f));
}

void radialChartWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::vector<std::pair<std::string, double>> slices = readSlices(element);
  if (slices.empty()) return;
  const float height = chartHeight(element, 260.0f);
  const DesignTokens& t = tokens();

  SurfaceOptions options;
  options.padding = space(Space::M);
  options.radius = radius(Radius::M);
  options.fill = t.color.surface;
  renderer.beginSurface(ctx, options);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  ImDrawList* draw = renderer.drawList();
  double maximum = 0.0001;
  for (const auto& slice : slices) maximum = std::max(maximum, slice.second);

  const ImVec2 center(origin.x + width * 0.5f, origin.y + height * 0.5f);
  const float ringWidth = 11.0f;
  const float outer = std::min(width, height) * 0.42f;
  const ImVec2 centerLabel(center.x, center.y);
  for (size_t index = 0; index < slices.size(); index++) {
    const float radius = outer - ringWidth * static_cast<float>(index);
    if (radius <= ringWidth * 0.5f) break; // exhausted the available radius
    const float fraction =
        std::clamp(static_cast<float>(std::max(0.0, slices[index].second) / maximum), 0.0f, 1.0f);
    draw->AddCircle(center, radius, col(t.color.surfaceSunk), 64, ringWidth);
    if (fraction > 0.0f) {
      const float end = -1.5707964f + fraction * 6.2831853f;
      draw->PathArcTo(center, radius, -1.5707964f, end, 48);
      draw->PathStroke(col(seriesColor(static_cast<int>(index))), 0, ringWidth);
    }
    // Inline label at the arc start.
    const ImVec2 labelPos(center.x + radius * 0.72f, center.y - radius * 0.72f);
    pushFont(TextRole::XSmall);
    draw->AddText(labelPos, col(t.color.textMuted), slices[index].first.c_str());
    popFont();
  }
  pushFont(TextRole::H2);
  const std::string totalText = formatCompact(maximum);
  const ImVec2 totalSize = ImGui::CalcTextSize(totalText.c_str());
  draw->AddText(ImVec2(centerLabel.x - totalSize.x * 0.5f, centerLabel.y - totalSize.y * 0.5f - 8.0f),
                col(t.color.text), totalText.c_str());
  popFont();
  pushFont(TextRole::XSmall);
  draw->AddText(ImVec2(centerLabel.x - 14.0f, centerLabel.y + 8.0f), col(t.color.textFaint),
                "total");
  popFont();
  ImGui::Dummy(ImVec2(width, height));
  renderer.endSurface();
}

// ─── Radar ──────────────────────────────────────────────────────────────────

void radarChartWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::vector<std::string> labels = readLabels(element);
  const std::vector<SeriesData> series = readSeries(element);
  if (labels.size() < 3 || series.empty()) return;
  const DesignTokens& t = tokens();
  const float height = chartHeight(element, 280.0f);

  SurfaceOptions options;
  options.padding = space(Space::M);
  options.radius = radius(Radius::M);
  options.fill = t.color.surface;
  renderer.beginSurface(ctx, options);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const ImVec2 center(origin.x + width * 0.5f, origin.y + height * 0.5f);
  const float radius = std::min(width, height) * 0.38f;
  ImDrawList* draw = renderer.drawList();
  const int count = static_cast<int>(labels.size());
  auto angleFor = [count](int index) {
    return -1.5707964f + 6.2831853f * static_cast<float>(index) / static_cast<float>(count);
  };
  double maximum = 0.0001;
  for (const auto& entry : series)
    for (double value : entry.values) maximum = std::max(maximum, value);

  // Grid rings.
  for (int ring = 1; ring <= 4; ring++) {
    const float ringRadius = radius * static_cast<float>(ring) / 4.0f;
    for (int index = 0; index < count; index++) {
      const ImVec2 a(center.x + std::cos(angleFor(index)) * ringRadius,
                     center.y + std::sin(angleFor(index)) * ringRadius);
      const ImVec2 b(center.x + std::cos(angleFor((index + 1) % count)) * ringRadius,
                     center.y + std::sin(angleFor((index + 1) % count)) * ringRadius);
      draw->AddLine(a, b, col(t.color.border, ring == 4 ? 0.9f : 0.45f), 1.0f);
    }
  }
  // Spokes and labels.
  for (int index = 0; index < count; index++) {
    const float angle = angleFor(index);
    const ImVec2 tip(center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius);
    draw->AddLine(center, tip, col(t.color.border, 0.8f), 1.0f);
    pushFont(TextRole::XSmall);
    const ImVec2 textSize = ImGui::CalcTextSize(labels[static_cast<size_t>(index)].c_str());
    const float labelRadius = radius + 12.0f;
    ImVec2 labelPos(center.x + std::cos(angle) * labelRadius - textSize.x * 0.5f,
                    center.y + std::sin(angle) * labelRadius - textSize.y * 0.5f);
    labelPos.x = std::clamp(labelPos.x, origin.x + 2.0f,
                            origin.x + width - textSize.x - 2.0f);
    draw->AddText(labelPos, col(t.color.textMuted), labels[static_cast<size_t>(index)].c_str());
    popFont();
  }
  // Series polygons.
  for (size_t seriesIndex = 0; seriesIndex < series.size(); seriesIndex++) {
    const std::vector<double>& values = series[seriesIndex].values;
    if (values.empty()) continue;
    const ImU32 line = col(seriesColor(static_cast<int>(seriesIndex)));
    const ImU32 fill = col(seriesColor(static_cast<int>(seriesIndex)), 0.22f);
    std::vector<ImVec2> points;
    points.reserve(values.size());
    for (int index = 0; index < count; index++) {
      const double raw =
          index < static_cast<int>(values.size()) ? values[static_cast<size_t>(index)] : 0.0;
      const float scaled =
          radius * static_cast<float>(std::clamp(raw / maximum, 0.0, 1.0));
      const float angle = angleFor(index);
      points.emplace_back(center.x + std::cos(angle) * scaled, center.y + std::sin(angle) * scaled);
    }
    if (points.size() >= 3) {
      // Radar polygons are concave when values differ; the convex filler would leak.
      draw->AddConcavePolyFilled(points.data(), static_cast<int>(points.size()), fill);
    }
    if (points.size() >= 2) {
      draw->AddPolyline(points.data(), static_cast<int>(points.size()), line, ImDrawFlags_Closed,
                        2.0f);
      for (const auto& point : points) draw->AddCircleFilled(point, 2.5f, line);
    }
    // Legend entry beneath the chart.
    const ImVec2 legendPos(origin.x + 4.0f,
                           origin.y + height - 16.0f - static_cast<float>(seriesIndex) * 14.0f);
    draw->AddCircleFilled(ImVec2(legendPos.x + 4.0f, legendPos.y + 6.0f), 3.5f, line);
    pushFont(TextRole::XSmall);
    draw->AddText(ImVec2(legendPos.x + 12.0f, legendPos.y), col(t.color.textMuted),
                  series[seriesIndex].name.c_str());
    popFont();
  }
  ImGui::Dummy(ImVec2(width, height));
  renderer.endSurface();
}

// ─── Single stacked bar ─────────────────────────────────────────────────────

void singleStackedBarChartWidget(ImGuiRenderer& renderer, const ElementNode& element,
                                 const NodeCtx& ctx) {
  const std::vector<std::pair<std::string, double>> slices = readSlices(element);
  if (slices.empty()) return;
  const DesignTokens& t = tokens();
  double total = 0.0;
  for (const auto& slice : slices) total += std::max(0.0, slice.second);
  if (total <= 0.0) return;

  SurfaceOptions options;
  options.padding = space(Space::M);
  options.radius = radius(Radius::M);
  options.fill = t.color.surface;
  renderer.beginSurface(ctx, options);

  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const float barHeight = 22.0f;
  ImDrawList* draw = renderer.drawList();
  float x = origin.x;
  for (size_t index = 0; index < slices.size(); index++) {
    const float fraction = static_cast<float>(std::max(0.0, slices[index].second) / total);
    const float segment = width * fraction;
    const ImU32 color = col(seriesColor(static_cast<int>(index)));
    draw->AddRectFilled(ImVec2(x, origin.y), ImVec2(x + segment, origin.y + barHeight), color,
                        index == 0 ? radius(Radius::XS) : 0.0f);
    if (segment > 44.0f) {
      pushFont(TextRole::XSmall);
      const std::string label = formatCompact(slices[index].second);
      const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
      draw->AddText(ImVec2(x + (segment - textSize.x) * 0.5f,
                           origin.y + (barHeight - textSize.y) * 0.5f),
                    col(t.color.textInverse), label.c_str());
      popFont();
    }
    x += segment;
  }
  ImGui::Dummy(ImVec2(width, barHeight));
  renderer.spacer(Space::S);
  float legendY = ImGui::GetCursorScreenPos().y;
  float legendX = origin.x;
  for (size_t index = 0; index < slices.size(); index++) {
    const std::string label = slices[index].first;
    pushFont(TextRole::XSmall);
    const float labelWidth = ImGui::CalcTextSize(label.c_str()).x;
    if (legendX + labelWidth + 20.0f > origin.x + width) {
      legendX = origin.x;
      legendY += lineHeight(TextRole::XSmall) + 4.0f;
    }
    draw->AddCircleFilled(ImVec2(legendX + 4.0f, legendY + 6.0f), 3.5f,
                          col(seriesColor(static_cast<int>(index))));
    draw->AddText(ImVec2(legendX + 12.0f, legendY), col(t.color.textMuted), label.c_str());
    popFont();
    legendX += labelWidth + 22.0f;
  }
  ImGui::SetCursorScreenPos(ImVec2(origin.x, legendY + lineHeight(TextRole::XSmall) + 2.0f));
  ImGui::Dummy(ImVec2(width, 0.0f));
  renderer.endSurface();
}

// ─── Scatter ────────────────────────────────────────────────────────────────

struct ScatterData {
  std::string name;
  std::vector<double> xs;
  std::vector<double> ys;
  std::vector<double> zs;
};

std::vector<ScatterData> readScatter(const ElementNode& element) {
  std::vector<ScatterData> datasets;
  const Value* value = propOf(element, "datasets");
  if (!value) return datasets;
  for (const auto& item : asList(*value)) {
    const ElementNode* node = asElement(item);
    if (!node) continue;
    ScatterData dataset;
    dataset.name = propString(*node, "name", "Series " + std::to_string(datasets.size() + 1));
    if (const Value* points = propOf(*node, "points")) {
      for (const auto& point : asList(*points)) {
        const ElementNode* pointNode = asElement(point);
        if (pointNode) {
          dataset.xs.push_back(propNumber(*pointNode, "x", 0.0));
          dataset.ys.push_back(propNumber(*pointNode, "y", 0.0));
          dataset.zs.push_back(propNumber(*pointNode, "z", 0.0));
        } else if (point.tag() == Value::Tag::Object) {
          dataset.xs.push_back(openui::toNumber(point.get("x")));
          dataset.ys.push_back(openui::toNumber(point.get("y")));
          dataset.zs.push_back(openui::toNumber(point.get("z")));
        }
      }
    }
    datasets.push_back(std::move(dataset));
  }
  return datasets;
}

void scatterChartWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::vector<ScatterData> datasets = readScatter(element);
  if (datasets.empty()) return;
  const std::string xLabel = propString(element, "xLabel");
  const std::string yLabel = propString(element, "yLabel");
  const float height = chartHeight(element);

  chartShell(renderer, ctx, "##scatter", height, ImPlotFlags_Crosshairs, [&] {
    ImPlot::SetupAxes(xLabel.empty() ? nullptr : xLabel.c_str(),
                      yLabel.empty() ? nullptr : yLabel.c_str(), ImPlotAxisFlags_AutoFit,
                      ImPlotAxisFlags_AutoFit);
    if (datasets.size() > 1)
      ImPlot::SetupLegend(ImPlotLocation_North,
                          ImPlotLegendFlags_Horizontal | ImPlotLegendFlags_NoButtons);
    for (size_t index = 0; index < datasets.size(); index++) {
      const ScatterData& dataset = datasets[index];
      if (dataset.xs.empty()) continue;
      pushSeriesColors(static_cast<int>(index));
      ImPlot::PlotScatter(dataset.name.c_str(), dataset.xs.data(), dataset.ys.data(),
                          static_cast<int>(dataset.xs.size()));
      popSeriesColors();
    }
  });
}

// ─── Data descriptors ───────────────────────────────────────────────────────

void seriesWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const std::string name = propString(element, "category");
  const double sum = [&] {
    double total = 0.0;
    if (const Value* values = propOf(element, "values"))
      for (double value : asNumbers(*values)) total += value;
    return total;
  }();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  renderer.drawList()->AddCircleFilled(ImVec2(origin.x + 4.0f, origin.y + 7.0f), 3.5f,
                                       col(tokens().color.textMuted));
  renderer.text(TextRole::XSmall, name + " (" + formatNumber(sum, 1) + ")",
                tokens().color.textMuted);
}

void sliceWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  renderer.text(TextRole::XSmall,
                propString(element, "category") + ": " + formatNumber(propNumber(element, "value", 0.0), 1),
                tokens().color.textMuted);
}

void pointWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  char buffer[96];
  std::snprintf(buffer, sizeof(buffer), "(%s, %s)", formatNumber(propNumber(element, "x", 0.0), 1).c_str(),
                formatNumber(propNumber(element, "y", 0.0), 1).c_str());
  renderer.text(TextRole::XSmall, buffer, tokens().color.textMuted);
}

void scatterSeriesWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const std::string name = propString(element, "name");
  renderer.text(TextRole::XSmall, name, tokens().color.textMuted);
}

} // namespace

namespace detail {

void registerChartWidgets(ImGuiRenderer& renderer) {
  renderer.registerComponent(
      "BarChart",
      [](ImGuiRenderer& r, const ElementNode& element, const NodeCtx& ctx) {
        barChartWidget(r, element, ctx, false);
      },
      "charts");
  renderer.registerComponent("HorizontalBarChart", horizontalBarChartWidget, "charts");
  renderer.registerComponent(
      "LineChart",
      [](ImGuiRenderer& r, const ElementNode& element, const NodeCtx& ctx) {
        lineChartWidget(r, element, ctx, false);
      },
      "charts");
  renderer.registerComponent("AreaChart", areaChartWidget, "charts");
  renderer.registerComponent("PieChart", pieChartWidget, "charts");
  renderer.registerComponent("RadialChart", radialChartWidget, "charts");
  renderer.registerComponent("RadarChart", radarChartWidget, "charts");
  renderer.registerComponent("SingleStackedBarChart", singleStackedBarChartWidget, "charts");
  renderer.registerComponent("ScatterChart", scatterChartWidget, "charts");
  renderer.registerComponent("Series", seriesWidget, "charts");
  renderer.registerComponent("Slice", sliceWidget, "charts");
  renderer.registerComponent("Point", pointWidget, "charts");
  renderer.registerComponent("ScatterSeries", scatterSeriesWidget, "charts");
  for (const char* name : {"Series", "Slice", "Point", "ScatterSeries"})
    renderer.markDataDescriptor(name);
}

} // namespace detail
} // namespace openui::imgui_ui
