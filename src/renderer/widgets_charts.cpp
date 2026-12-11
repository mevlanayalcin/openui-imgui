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

constexpr float kDefaultHeight = 210.0f;

// Legends sit above the plot frame instead of floating over the data: a horizontal
// outside legend reserves its own band, so Q3 bars and the burn area stay unobstructed.
constexpr ImPlotLegendFlags kOutsideLegend = static_cast<ImPlotLegendFlags>(
    ImPlotLegendFlags_Horizontal | ImPlotLegendFlags_Outside | ImPlotLegendFlags_NoButtons);

// Fraction of the peak added above the tallest bar so markers, inlay labels and the next
// round Y tick never touch it: a peak of 8.4 lifts the axis to 10.5, which leaves the "10"
// gridline clear above the Q4 bar.
constexpr double kHeadroom = 0.25;

struct SeriesData {
  std::string name;
  std::vector<double> values;
};

// Value extents across every series, used to lock the value axis with breathing room.
struct ValueExtents {
  bool valid = false;
  double minimum = 0.0;
  double maximum = 0.0;
};

void includeValue(ValueExtents& extents, double value) {
  if (!std::isfinite(value)) return;
  if (!extents.valid) {
    extents.valid = true;
    extents.minimum = value;
    extents.maximum = value;
    return;
  }
  extents.minimum = std::min(extents.minimum, value);
  extents.maximum = std::max(extents.maximum, value);
}

ValueExtents seriesExtents(const std::vector<SeriesData>& series) {
  ValueExtents extents;
  for (const auto& entry : series)
    for (double value : entry.values) includeValue(extents, value);
  return extents;
}

// Bars always grow from zero, so the floor is pinned at 0 for non-negative data and the
// ceiling keeps a quarter of the peak as headroom, or a quarter of the data span when the
// series do not start near zero.
bool lockValueAxis(const ValueExtents& extents, double& low, double& high) {
  if (!extents.valid) return false;
  const double span = extents.maximum - extents.minimum;
  const double padded = span > 1e-9 ? extents.maximum + span * 0.25 : 0.0;
  low = extents.minimum >= 0.0 ? 0.0 : extents.minimum * (1.0 + kHeadroom * 0.6);
  high = extents.maximum <= 0.0 ? 0.0
                                : std::max(extents.maximum * (1.0 + kHeadroom), padded);
  if (high - low < 1e-9) return false;
  return true;
}

// Lines and areas keep their own data floor (a growth curve should read as growth) with a
// slice of padding on both ends. The ceiling gets more room than the floor so the next
// round tick label always lands above the tallest point instead of clipping into it.
bool padValueAxis(const ValueExtents& extents, double& low, double& high) {
  if (!extents.valid) return false;
  const double span = extents.maximum - extents.minimum;
  const double pad = span > 1e-9 ? span : std::max(1.0, std::fabs(extents.maximum) * 0.1);
  low = extents.minimum - pad * 0.10;
  high = span > 1e-9 ? extents.maximum + span * 0.25 : extents.maximum * 1.25;
  if (high - low < 1e-9) return false;
  return true;
}

// Nearest 1/2/5 x 10^n step at or below `target`, so a handful of labels stays integral.
double niceStepAtMost(double target) {
  if (!(target > 1e-12)) return 1.0;
  const double magnitude = std::pow(10.0, std::floor(std::log10(target)));
  const double normalized = target / magnitude;
  const double mantissa = normalized >= 5.0 ? 5.0 : normalized >= 2.0 ? 2.0 : 1.0;
  return mantissa * magnitude;
}

// Next step up the 1/2/5 ladder, used when a step would produce more labels than fit.
double nextNiceStep(double step) {
  const double magnitude = std::pow(10.0, std::floor(std::log10(step)));
  const double normalized = step / magnitude;
  if (normalized < 1.5) return 2.0 * magnitude;
  if (normalized < 3.5) return 5.0 * magnitude;
  return 10.0 * magnitude;
}

// Explicit value-axis ticks. ImPlot's own locator can settle on a step whose topmost label
// (8 for a peak of 8.4) sits level with the tallest bar; a fixed step derived from the
// locked range keeps the last tick above the data and the labels spaced out.
std::vector<double> axisTicks(double low, double high) {
  std::vector<double> ticks;
  double step = niceStepAtMost((high - low) / 6.0);
  for (int attempt = 0; attempt < 4; attempt++) {
    ticks.clear();
    const double first = std::ceil(low / step - 1e-9) * step;
    for (double value = first; value <= high + step * 1e-6; value += step)
      ticks.push_back(std::fabs(value) < 1e-9 ? 0.0 : value);
    if (ticks.size() <= 10) break;
    step = nextNiceStep(step);
  }
  return ticks;
}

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
  const float height = chartHeight(element, horizontal ? 220.0f : kDefaultHeight);
  const int count = static_cast<int>(labels.size());
  const double lastIndex = static_cast<double>(count) - 1.0;

  std::vector<const char*> names;
  names.reserve(series.size());
  for (const auto& entry : series) names.push_back(entry.name.c_str());
  std::vector<const char*> labelPointers;
  labelPointers.reserve(labels.size());
  for (const auto& label : labels) labelPointers.push_back(label.c_str());

  // Category positions and, for the stacked variant, the running top of each segment.
  std::vector<std::vector<double>> values(series.size(), std::vector<double>(labels.size(), 0.0));
  std::vector<std::vector<double>> tops(series.size(), std::vector<double>(labels.size(), 0.0));
  for (size_t group = 0; group < series.size(); group++) {
    double running = 0.0;
    for (size_t index = 0; index < labels.size(); index++) {
      const double value =
          index < series[group].values.size() ? series[group].values[index] : 0.0;
      values[group][index] = value;
      running += std::max(0.0, value);
      tops[group][index] = running;
    }
  }

  chartShell(renderer, ctx, "##bars", height, ImPlotFlags_None, [&] {
    const int seriesCount = static_cast<int>(series.size());
    double low = 0.0;
    double high = 0.0;
    const bool lockValue = !horizontal && lockValueAxis(seriesExtents(series), low, high);
    if (horizontal) {
      ImPlot::SetupAxes(yLabel.empty() ? nullptr : yLabel.c_str(),
                        xLabel.empty() ? nullptr : xLabel.c_str(), ImPlotAxisFlags_AutoFit,
                        ImPlotAxisFlags_NoGridLines);
      ImPlot::SetupAxisLimits(ImAxis_Y1, -0.6, lastIndex + 0.6, ImPlotCond_Always);
      ImPlot::SetupAxisTicks(ImAxis_Y1, 0, lastIndex, count, labelPointers.data(), false);
    } else {
      // The category axis auto-fits to the bar extents (its grid marks the group
      // boundaries); the value axis is locked to the data plus headroom so the tallest
      // bar never touches the top frame.
      ImPlot::SetupAxes(xLabel.empty() ? nullptr : xLabel.c_str(),
                        yLabel.empty() ? nullptr : yLabel.c_str(), ImPlotAxisFlags_AutoFit,
                        lockValue ? ImPlotAxisFlags_None : ImPlotAxisFlags_AutoFit);
      ImPlot::SetupAxisTicks(ImAxis_X1, 0, lastIndex, count, labelPointers.data(), false);
      if (lockValue) {
        ImPlot::SetupAxisLimits(ImAxis_Y1, low, high, ImPlotCond_Always);
        const std::vector<double> ticks = axisTicks(low, high);
        if (!ticks.empty())
          ImPlot::SetupAxisTicks(ImAxis_Y1, ticks.data(), static_cast<int>(ticks.size()),
                                 nullptr, false);
      }
    }
    ImPlot::SetupLegend(ImPlotLocation_North, kOutsideLegend);

    const double groupSize = 0.72;
    if (stacked) {
      // Paint from the top segment down: each lower series is drawn afterwards and covers
      // the base of the taller bars, so the result reads as a proper stacked bar while
      // every series keeps its own palette colour.
      for (int group = seriesCount - 1; group >= 0; group--) {
        ImPlot::SetNextFillStyle(seriesColor(group), 1.0f);
        ImPlot::SetNextLineStyle(seriesColor(group), 1.5f);
        if (horizontal) {
          std::vector<double> positions(labels.size());
          for (size_t index = 0; index < labels.size(); index++)
            positions[index] = static_cast<double>(index);
          ImPlot::PlotBars(names[static_cast<size_t>(group)], tops[static_cast<size_t>(group)].data(),
                           positions.data(), count, groupSize, ImPlotBarsFlags_Horizontal);
        } else {
          std::vector<double> positions(labels.size());
          for (size_t index = 0; index < labels.size(); index++)
            positions[index] = static_cast<double>(index);
          ImPlot::PlotBars(names[static_cast<size_t>(group)], positions.data(),
                           tops[static_cast<size_t>(group)].data(), count, groupSize);
        }
      }
      return;
    }

    const double subSize = groupSize / static_cast<double>(seriesCount);
    for (int group = 0; group < seriesCount; group++) {
      const double subShift =
          (static_cast<double>(group) + 0.5) * subSize - groupSize * 0.5;
      std::vector<double> xs(labels.size());
      for (size_t index = 0; index < labels.size(); index++)
        xs[index] = static_cast<double>(index) + subShift;
      ImPlot::SetNextFillStyle(seriesColor(group), 0.90f);
      ImPlot::SetNextLineStyle(seriesColor(group), 1.5f);
      if (horizontal)
        ImPlot::PlotBars(names[static_cast<size_t>(group)],
                         values[static_cast<size_t>(group)].data(), xs.data(), count, subSize,
                         ImPlotBarsFlags_Horizontal);
      else
        ImPlot::PlotBars(names[static_cast<size_t>(group)], xs.data(),
                         values[static_cast<size_t>(group)].data(), count, subSize);
    }

    // Small grouped charts carry their values above the bars: readable at a glance and it
    // keeps the plot from reading as an empty frame on sparse data.
    if (!horizontal && seriesCount == 1 && count <= 10) {
      ImPlot::PushStyleColor(ImPlotCol_InlayText, tokens().color.textMuted);
      pushFont(TextRole::XSmall);
      for (int group = 0; group < seriesCount; group++) {
        const double subShift = (static_cast<double>(group) + 0.5) * subSize - groupSize * 0.5;
        for (int index = 0; index < count; index++) {
          const double value = values[static_cast<size_t>(group)][static_cast<size_t>(index)];
          if (value == 0.0) continue;
          const std::string label = formatCompact(value);
          ImPlot::PlotText(label.c_str(), static_cast<double>(index) + subShift, value,
                           ImVec2(0.0f, -9.0f));
        }
      }
      popFont();
      ImPlot::PopStyleColor();
    }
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
               const bool categorical = !labels.empty();
               double low = 0.0;
               double high = 0.0;
               const bool padValue = padValueAxis(seriesExtents(series), low, high);
               ImPlot::SetupAxes(xLabel.empty() ? nullptr : xLabel.c_str(),
                                 yLabel.empty() ? nullptr : yLabel.c_str(),
                                 categorical ? ImPlotAxisFlags_NoGridLines
                                             : ImPlotAxisFlags_AutoFit,
                                 padValue ? ImPlotAxisFlags_None : ImPlotAxisFlags_AutoFit);
               if (categorical) {
                 // Custom category labels replace the numeric ticks entirely; keeping the
                 // default ticks would paint 0, 1, 2 on top of Jan, Feb, Mar.
                 std::vector<const char*> labelPointers;
                 labelPointers.reserve(labels.size());
                 for (const auto& label : labels) labelPointers.push_back(label.c_str());
                 ImPlot::SetupAxisLimits(ImAxis_X1, -0.35,
                                         static_cast<double>(labels.size()) - 0.65,
                                         ImPlotCond_Always);
                 ImPlot::SetupAxisTicks(ImAxis_X1, 0,
                                        static_cast<double>(labels.size()) - 1.0,
                                        static_cast<int>(labels.size()), labelPointers.data(),
                                        false);
               }
               if (padValue) ImPlot::SetupAxisLimits(ImAxis_Y1, low, high, ImPlotCond_Always);
               ImPlot::SetupLegend(ImPlotLocation_North, kOutsideLegend);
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
  // The pie API carries no height prop, so the default is tuned to the same card height as
  // a 140px line/bar chart once the header and shell padding are accounted for. The legend
  // sits beside the plot, so the square plot keeps its full requested height.
  const float height = chartHeight(element, 148.0f);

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

  // Legend entries ("R&D 42%") stack in a column beside the donut instead of under it: the
  // plot keeps a square-ish left column and the legend uses the right one, so a pie card
  // matches the height of the chart card beside it and never spills past its own bottom.
  const float swatchSlot = 13.0f;
  const float legendLine = lineHeight(TextRole::XSmall);
  const float legendLeading = 4.0f;
  std::vector<std::string> legendText;
  legendText.reserve(slices.size());
  pushFont(TextRole::XSmall);
  for (size_t index = 0; index < slices.size(); index++) {
    char buffer[128];
    const double percent = values[index] / total * 100.0;
    std::snprintf(buffer, sizeof(buffer), "%s  %.0f%%", slices[index].first.c_str(), percent);
    legendText.emplace_back(buffer);
  }
  popFont();

  const float legendHeight = static_cast<float>(legendText.size()) * legendLine +
                             static_cast<float>(legendText.size() - 1) * legendLeading;

  SurfaceOptions options;
  options.padding = space(Space::S);
  options.radius = radius(Radius::M);
  options.fill = tokens().color.surface;
  renderer.beginSurface(ctx, options);
  const float contentWidth = renderer.contentWidth();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  // The surface padding already frames the plot, so the plot column stops short of it and
  // the card keeps exactly the requested height.
  const float plotHeight = std::max(96.0f, height - space(Space::S) * 2.0f);
  const float legendColumn = std::max(96.0f, contentWidth * 0.42f);
  const float plotColumn = std::max(120.0f, contentWidth - legendColumn - space(Space::S));

  renderer.pushWidth(plotColumn);
  if (ImPlot::BeginPlot("##pie", ImVec2(plotColumn, plotHeight),
                        ImPlotFlags_Equal | ImPlotFlags_NoLegend | ImPlotFlags_NoFrame)) {
    ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoDecorations,
                      ImPlotAxisFlags_NoDecorations);
    ImPlot::PushColormap(seriesColormapName());
    ImDrawList* draw = ImPlot::GetPlotDrawList();
    const ImVec2 plotPos = ImPlot::GetPlotPos();
    const ImVec2 plotSize = ImPlot::GetPlotSize();
    if (semi)
      draw->PushClipRect(plotPos,
                         ImVec2(plotPos.x + plotSize.x, plotPos.y + plotSize.y * 0.55f),
                         true);
    // Slice labels are painted here (not by ImPlot) so they can sit centred in
    // the ring instead of at half the radius, where the cutout clips them.
    const double radius = semi ? 0.68 : 0.44;
    ImPlot::PlotPieChart(names.data(), values.data(),
                         static_cast<int>(slices.size()), 0.5, 0.5, radius,
                         nullptr, 90.0);
    const ImVec2 center = ImPlot::PlotToPixels(0.5, 0.5);
    const float radiusPx = std::fabs(ImPlot::PlotToPixels(0.5 + radius, 0.5).x -
                                     center.x);
    pushFont(TextRole::XSmall);
    double angle = 1.5707963267948966; // ImPlot starts pies at 90 degrees
    for (size_t index = 0; index < slices.size(); index++) {
      const double span = 6.283185307179586 * values[index] / total;
      const double middle = angle + span * 0.5;
      angle += span;
      if (values[index] <= 0.0) continue;
      char buffer[32];
      std::snprintf(buffer, sizeof(buffer), "%.0f%%", values[index] / total * 100.0);
      const ImVec2 textSize = ImGui::CalcTextSize(buffer);
      const float labelRadius = radiusPx * 0.72f;
      // Only label a slice when the text fits inside the ring arc it belongs to.
      if (static_cast<float>(span) * labelRadius < textSize.x + 8.0f) continue;
      const ImVec2 labelPos(
          center.x + labelRadius * static_cast<float>(std::cos(middle)),
          center.y - labelRadius * static_cast<float>(std::sin(middle)));
      const ImVec4 fill = seriesColor(static_cast<int>(index));
      const float luma = 0.2126f * fill.x + 0.7152f * fill.y + 0.0722f * fill.z;
      const ImU32 ink = luma > 0.6f ? col(hex(0x0B1220)) : col(ImVec4(1, 1, 1, 1));
      draw->AddText(ImVec2(labelPos.x - textSize.x * 0.5f,
                           labelPos.y - textSize.y * 0.5f),
                    ink, buffer);
    }
    popFont();
    if (semi) draw->PopClipRect();

    if (donut && radiusPx > 4.0f) {
      // The cutout stops well inside the label band so the ring percentages sit
      // centred between the hole and the outer edge.
      const float hole = radiusPx * 0.44f;
      draw->AddCircleFilled(center, hole, col(tokens().color.surface), 64);
      draw->AddCircle(center, hole, col(tokens().color.border), 64, 1.0f);
      pushFont(TextRole::Small);
      const std::string totalText =
          std::fabs(total - 100.0) < 0.5 ? std::string("100%") : formatCompact(total);
      const ImVec2 textSize = ImGui::CalcTextSize(totalText.c_str());
      if (textSize.x < hole * 1.6f) {
        draw->AddText(
            ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f),
            col(tokens().color.text), totalText.c_str());
      }
      popFont();
    }
    ImPlot::PopColormap();
    ImPlot::EndPlot();
  }
  renderer.popWidth();

  // Swatch legend: one entry per category, vertically centred against the plot.
  ImDrawList* legendDraw = renderer.drawList();
  const float legendX = origin.x + plotColumn + space(Space::S);
  const float legendTop = origin.y + std::max(0.0f, (plotHeight - legendHeight) * 0.5f);
  legendDraw->PushClipRect(ImVec2(legendX, origin.y),
                           ImVec2(origin.x + contentWidth, origin.y + plotHeight), true);
  pushFont(TextRole::XSmall);
  for (size_t index = 0; index < legendText.size(); index++) {
    const float y = legendTop + static_cast<float>(index) * (legendLine + legendLeading);
    legendDraw->AddCircleFilled(ImVec2(legendX + 4.5f, y + legendLine * 0.5f), 4.0f,
                                col(seriesColor(static_cast<int>(index))));
    legendDraw->AddText(ImVec2(legendX + swatchSlot, y), col(tokens().color.textMuted),
                        legendText[index].c_str());
  }
  popFont();
  legendDraw->PopClipRect();

  ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + plotHeight));
  ImGui::Dummy(ImVec2(contentWidth, 0.0f));
  renderer.endSurface();
}

void radialChartWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::vector<std::pair<std::string, double>> slices = readSlices(element);
  if (slices.empty()) return;
  const float height = chartHeight(element, 210.0f);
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
  const float height = chartHeight(element, 240.0f);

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
    if (datasets.size() > 1) ImPlot::SetupLegend(ImPlotLocation_North, kOutsideLegend);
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
