// openui_imgui — theme.cpp
// Palette constants, ImGui/ImPlot style installation, and the font ladder.
#include "openui_imgui/theme.hpp"

#include <implot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <vector>

namespace openui::imgui_ui {
namespace {

Palette makeDark() {
  Palette p;
  p.canvas = hex(0x0A0D12);
  p.surface = hex(0x11161F);
  p.surfaceAlt = hex(0x161D28);
  p.surfaceSunk = hex(0x0C1118);
  p.surfaceRaised = hex(0x1B2430);
  p.border = hex(0x232C3A);
  p.borderStrong = hex(0x334155);
  p.divider = hex(0x1E2735);
  p.text = hex(0xE8EDF5);
  p.textMuted = hex(0x9AA7BA);
  p.textFaint = hex(0x64748B);
  p.textInverse = hex(0x0A0D12);
  p.accent = hex(0x6C8CFF);
  p.accentHover = hex(0x8AA4FF);
  p.accentActive = hex(0x4F73F0);
  p.accentSoft = withAlpha(p.accent, 0.16f);
  p.accentText = hex(0xFFFFFF);
  p.success = hex(0x34D399);
  p.warning = hex(0xFBBF24);
  p.danger = hex(0xF87171);
  p.info = hex(0x38BDF8);
  p.successSoft = withAlpha(p.success, 0.14f);
  p.warningSoft = withAlpha(p.warning, 0.14f);
  p.dangerSoft = withAlpha(p.danger, 0.14f);
  p.infoSoft = withAlpha(p.info, 0.14f);
  p.neutralSoft = hex(0x94A3B8, 0.14f);
  p.codeBg = hex(0x0B0F16);
  p.codeText = hex(0xD6E2F0);
  p.overlay = hex(0x04060A, 0.72f);
  p.shadow = hex(0x000000, 0.45f);
  const uint32_t series[kSeriesColors] = {0x6C8CFF, 0x34D399, 0xFBBF24, 0xF472B6,
                                           0x38BDF8, 0xA78BFA, 0xFB923C, 0x22D3EE};
  for (int i = 0; i < kSeriesColors; i++) p.series[i] = hex(series[i]);
  return p;
}

Palette makeLight() {
  Palette p;
  p.canvas = hex(0xF6F7FB);
  p.surface = hex(0xFFFFFF);
  p.surfaceAlt = hex(0xF1F4F9);
  p.surfaceSunk = hex(0xEDF1F7);
  p.surfaceRaised = hex(0xFFFFFF);
  p.border = hex(0xE1E6EF);
  p.borderStrong = hex(0xCBD5E1);
  p.divider = hex(0xE8EDF5);
  p.text = hex(0x0F172A);
  p.textMuted = hex(0x52627A);
  p.textFaint = hex(0x8A97AB);
  p.textInverse = hex(0xFFFFFF);
  p.accent = hex(0x4F6BED);
  p.accentHover = hex(0x6A83F5);
  p.accentActive = hex(0x3D57D8);
  p.accentSoft = withAlpha(p.accent, 0.12f);
  p.accentText = hex(0xFFFFFF);
  p.success = hex(0x059669);
  p.warning = hex(0xB45309);
  p.danger = hex(0xDC2626);
  p.info = hex(0x0284C7);
  p.successSoft = withAlpha(p.success, 0.12f);
  p.warningSoft = withAlpha(p.warning, 0.12f);
  p.dangerSoft = withAlpha(p.danger, 0.12f);
  p.infoSoft = withAlpha(p.info, 0.12f);
  p.neutralSoft = hex(0x64748B, 0.10f);
  p.codeBg = hex(0x0F172A);
  p.codeText = hex(0xE2E8F0);
  p.overlay = hex(0x0F172A, 0.45f);
  p.shadow = hex(0x0F172A, 0.12f);
  const uint32_t series[kSeriesColors] = {0x4F6BED, 0x059669, 0xB45309, 0xDB2777,
                                           0x0284C7, 0x7C3AED, 0xEA580C, 0x0891B2};
  for (int i = 0; i < kSeriesColors; i++) p.series[i] = hex(series[i]);
  return p;
}

DesignTokens& mutableTokens() {
  static DesignTokens tokens = [] {
    DesignTokens t;
    t.mode = ThemeMode::Dark;
    t.color = makeDark();
    return t;
  }();
  return tokens;
}

struct FontState {
  std::array<ImFont*, kTextRoleCount> fonts{};
  bool loaded = false;
  bool scalable = false;
};

FontState& fontState() {
  static FontState state;
  return state;
}

bool fileExists(const std::string& path) {
  if (path.empty()) return false;
  std::FILE* file = std::fopen(path.c_str(), "rb");
  if (!file) return false;
  std::fclose(file);
  return true;
}

std::string pickFont(const char* env, const std::vector<std::string>& candidates) {
  if (const char* overridePath = std::getenv(env))
    if (fileExists(overridePath)) return overridePath;
  for (const auto& candidate : candidates)
    if (fileExists(candidate)) return candidate;
  return std::string();
}

int slot(TextRole role) { return static_cast<int>(role); }

// Size multipliers relative to the 15px body size.
float roleScale(TextRole role) {
  switch (role) {
    case TextRole::XSmall: return 0.73f;
    case TextRole::Small: return 0.87f;
    case TextRole::Body: return 1.00f;
    case TextRole::Large: return 1.20f;
    case TextRole::XLarge: return 1.47f;
    case TextRole::H3: return 1.33f;
    case TextRole::H2: return 1.67f;
    case TextRole::H1: return 2.13f;
    case TextRole::Metric: return 1.80f;
    case TextRole::Mono: return 0.87f;
    case TextRole::BodyBold: return 1.00f;
    case TextRole::BodyItalic: return 1.00f;
    case TextRole::SmallBold: return 0.87f;
    case TextRole::MonoBold: return 0.87f;
  }
  return 1.0f;
}

bool roleIsBold(TextRole role) {
  return role == TextRole::H1 || role == TextRole::H2 || role == TextRole::H3 ||
         role == TextRole::BodyBold || role == TextRole::SmallBold ||
         role == TextRole::MonoBold || role == TextRole::Metric;
}

bool roleIsItalic(TextRole role) { return role == TextRole::BodyItalic; }
bool roleIsMono(TextRole role) { return role == TextRole::Mono || role == TextRole::MonoBold; }

void styleImGui(const DesignTokens& t) {
  ImGuiStyle& style = ImGui::GetStyle();
  const Palette& c = t.color;

  style.WindowPadding = ImVec2(space(Space::L), space(Space::L));
  style.FramePadding = ImVec2(space(Space::M) - 2.0f, 6.0f);
  style.CellPadding = ImVec2(space(Space::S), 6.0f);
  style.ItemSpacing = ImVec2(space(Space::S), space(Space::S));
  style.ItemInnerSpacing = ImVec2(space(Space::XS) + 2.0f, space(Space::XS));
  style.TouchExtraPadding = ImVec2(0.0f, 0.0f);
  style.IndentSpacing = 18.0f;
  style.ScrollbarSize = 12.0f;
  style.GrabMinSize = 10.0f;

  style.WindowBorderSize = 0.0f;
  style.ChildBorderSize = 0.0f;
  style.PopupBorderSize = 1.0f;
  style.FrameBorderSize = 0.0f;
  style.TabBorderSize = 0.0f;

  style.WindowRounding = radius(Radius::L);
  style.ChildRounding = radius(Radius::M);
  style.FrameRounding = radius(Radius::S);
  style.PopupRounding = radius(Radius::M);
  style.ScrollbarRounding = radius(Radius::S);
  style.GrabRounding = radius(Radius::S);
  style.TabRounding = radius(Radius::S);

  style.WindowTitleAlign = ImVec2(0.0f, 0.5f);
  style.WindowMenuButtonPosition = ImGuiDir_None;
  style.ColorButtonPosition = ImGuiDir_Right;
  style.ButtonTextAlign = ImVec2(0.5f, 0.5f);
  style.SelectableTextAlign = ImVec2(0.0f, 0.5f);
  style.SeparatorTextBorderSize = 1.0f;
  style.SeparatorTextPadding = ImVec2(space(Space::M), space(Space::XS));

  ImVec4* colors = style.Colors;
  colors[ImGuiCol_Text] = c.text;
  colors[ImGuiCol_TextDisabled] = c.textFaint;
  colors[ImGuiCol_WindowBg] = c.canvas;
  colors[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
  colors[ImGuiCol_PopupBg] = c.surfaceRaised;
  colors[ImGuiCol_Border] = c.border;
  colors[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
  colors[ImGuiCol_FrameBg] = c.surfaceSunk;
  colors[ImGuiCol_FrameBgHovered] = c.surfaceAlt;
  colors[ImGuiCol_FrameBgActive] = c.surfaceAlt;
  colors[ImGuiCol_TitleBg] = c.surface;
  colors[ImGuiCol_TitleBgActive] = c.surface;
  colors[ImGuiCol_TitleBgCollapsed] = c.surface;
  colors[ImGuiCol_MenuBarBg] = c.surface;
  colors[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
  colors[ImGuiCol_ScrollbarGrab] = withAlpha(c.borderStrong, 0.85f);
  colors[ImGuiCol_ScrollbarGrabHovered] = c.textFaint;
  colors[ImGuiCol_ScrollbarGrabActive] = c.textMuted;
  colors[ImGuiCol_CheckMark] = c.accent;
  colors[ImGuiCol_SliderGrab] = c.accent;
  colors[ImGuiCol_SliderGrabActive] = c.accentHover;
  colors[ImGuiCol_Button] = c.surfaceAlt;
  colors[ImGuiCol_ButtonHovered] = c.surfaceRaised;
  colors[ImGuiCol_ButtonActive] = c.accentSoft;
  colors[ImGuiCol_Header] = c.accentSoft;
  colors[ImGuiCol_HeaderHovered] = withAlpha(c.accent, 0.22f);
  colors[ImGuiCol_HeaderActive] = withAlpha(c.accent, 0.30f);
  colors[ImGuiCol_Separator] = c.divider;
  colors[ImGuiCol_SeparatorHovered] = c.accent;
  colors[ImGuiCol_SeparatorActive] = c.accent;
  colors[ImGuiCol_ResizeGrip] = withAlpha(c.accent, 0.20f);
  colors[ImGuiCol_ResizeGripHovered] = withAlpha(c.accent, 0.45f);
  colors[ImGuiCol_ResizeGripActive] = withAlpha(c.accent, 0.70f);
  colors[ImGuiCol_Tab] = c.surfaceAlt;
  colors[ImGuiCol_TabHovered] = withAlpha(c.accent, 0.22f);
  colors[ImGuiCol_TabSelected] = c.surfaceRaised;
  colors[ImGuiCol_TabSelectedOverline] = c.accent;
  colors[ImGuiCol_TabDimmed] = c.surfaceSunk;
  colors[ImGuiCol_TabDimmedSelected] = c.surfaceAlt;
  colors[ImGuiCol_TabDimmedSelectedOverline] = withAlpha(c.accent, 0.4f);
  colors[ImGuiCol_PlotLines] = c.accent;
  colors[ImGuiCol_PlotLinesHovered] = c.accentHover;
  colors[ImGuiCol_PlotHistogram] = c.success;
  colors[ImGuiCol_PlotHistogramHovered] = withAlpha(c.success, 0.8f);
  colors[ImGuiCol_TableHeaderBg] = c.surfaceAlt;
  colors[ImGuiCol_TableBorderStrong] = c.border;
  colors[ImGuiCol_TableBorderLight] = c.divider;
  colors[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
  colors[ImGuiCol_TableRowBgAlt] = withAlpha(c.surfaceAlt, 0.45f);
  colors[ImGuiCol_TextSelectedBg] = withAlpha(c.accent, 0.35f);
  colors[ImGuiCol_DragDropTarget] = c.accent;
  colors[ImGuiCol_NavCursor] = c.accent;
  colors[ImGuiCol_NavWindowingHighlight] = c.accentHover;
  colors[ImGuiCol_NavWindowingDimBg] = c.overlay;
  colors[ImGuiCol_ModalWindowDimBg] = c.overlay;
}

void registerColormaps(const DesignTokens& t) {
  static bool darkAdded = false;
  static bool lightAdded = false;
  const bool light = t.mode == ThemeMode::Light;
  bool& added = light ? lightAdded : darkAdded;
  if (added) return;
  ImVec4 colors[kSeriesColors];
  for (int i = 0; i < kSeriesColors; i++) colors[i] = t.color.series[i];
  ImPlot::AddColormap(light ? "openui-light" : "openui-dark", colors, kSeriesColors, false);
  added = true;
}

void styleImPlot(const DesignTokens& t) {
  registerColormaps(t);
  ImPlotStyle& style = ImPlot::GetStyle();
  const Palette& c = t.color;
  style.LineWeight = 2.0f;
  style.MarkerSize = 4.0f;
  style.MarkerWeight = 1.5f;
  style.FillAlpha = 0.24f;
  style.ErrorBarSize = 3.0f;
  style.ErrorBarWeight = 1.5f;
  style.DigitalBitHeight = 8.0f;
  style.DigitalBitGap = 4.0f;
  style.PlotBorderSize = 0.0f;
  style.MajorTickLen = ImVec2(6, 6);
  style.MinorTickLen = ImVec2(3, 3);
  style.MajorTickSize = ImVec2(2, 2);
  style.MinorTickSize = ImVec2(1, 1);
  style.MajorGridSize = ImVec2(1, 1);
  style.MinorGridSize = ImVec2(1, 1);
  // Plot chrome stays lean: every pixel taken by padding is a pixel the data loses.
  style.PlotPadding = ImVec2(space(Space::XS) + 2.0f, space(Space::XS) + 2.0f);
  style.LabelPadding = ImVec2(space(Space::XS) - 1.0f, space(Space::XS) - 1.0f);
  style.LegendPadding = ImVec2(space(Space::XS) + 2.0f, space(Space::XS) - 1.0f);
  style.LegendInnerPadding = ImVec2(space(Space::XS), 1.0f);
  style.LegendSpacing = ImVec2(space(Space::S), 1.0f);
  style.MousePosPadding = ImVec2(space(Space::S), space(Space::S));
  style.AnnotationPadding = ImVec2(2, 2);
  style.FitPadding = ImVec2(0.1f, 0.1f);
  style.PlotDefaultSize = ImVec2(-1, 220);
  style.PlotMinSize = ImVec2(120, 60);

  // Defaults only: every multi-series widget pushes its own palette colour per series
  // (SetNextFillStyle / PushStyleColor), so these never collapse series onto one hue.
  ImVec4* colors = style.Colors;
  colors[ImPlotCol_Line] = c.series[0];
  colors[ImPlotCol_Fill] = withAlpha(c.series[0], 0.28f);
  colors[ImPlotCol_MarkerOutline] = c.series[0];
  colors[ImPlotCol_MarkerFill] = c.series[0];
  colors[ImPlotCol_ErrorBar] = c.textMuted;
  colors[ImPlotCol_FrameBg] = c.surface;
  colors[ImPlotCol_PlotBg] = c.surface;
  colors[ImPlotCol_PlotBorder] = c.border;
  colors[ImPlotCol_LegendBg] = withAlpha(c.surfaceRaised, 0.92f);
  colors[ImPlotCol_LegendBorder] = c.border;
  colors[ImPlotCol_LegendText] = c.textMuted;
  colors[ImPlotCol_TitleText] = c.text;
  colors[ImPlotCol_InlayText] = c.textMuted;
  colors[ImPlotCol_AxisText] = c.textMuted;
  colors[ImPlotCol_AxisGrid] = withAlpha(c.border, 0.9f);
  colors[ImPlotCol_AxisTick] = withAlpha(c.borderStrong, 0.9f);
  colors[ImPlotCol_AxisBg] = ImVec4(0, 0, 0, 0);
  colors[ImPlotCol_AxisBgHovered] = withAlpha(c.accent, 0.12f);
  colors[ImPlotCol_AxisBgActive] = withAlpha(c.accent, 0.20f);
  colors[ImPlotCol_Selection] = withAlpha(c.accent, 0.30f);
  colors[ImPlotCol_Crosshairs] = withAlpha(c.text, 0.55f);
  style.Colormap = ImPlotColormap_Deep;
}

} // namespace

// ─── Scale helpers ──────────────────────────────────────────────────────────

ImVec4 hex(uint32_t rgb, float alpha) {
  return ImVec4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f,
                (rgb & 0xFF) / 255.0f, alpha);
}

ImU32 hexu(uint32_t rgb, float alpha) {
  return ImGui::ColorConvertFloat4ToU32(hex(rgb, alpha));
}

ImU32 col(const ImVec4& color) { return ImGui::ColorConvertFloat4ToU32(color); }

ImU32 col(const ImVec4& color, float alpha) {
  ImVec4 copy = color;
  copy.w = alpha;
  return ImGui::ColorConvertFloat4ToU32(copy);
}

ImVec4 withAlpha(const ImVec4& color, float alpha) {
  return ImVec4(color.x, color.y, color.z, alpha);
}

ImVec4 mix(const ImVec4& a, const ImVec4& b, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                a.w + (b.w - a.w) * t);
}

float space(Space value) { return mutableTokens().space[static_cast<int>(value)]; }
float radius(Radius value) { return mutableTokens().radius[static_cast<int>(value)]; }

const DesignTokens& tokens() { return mutableTokens(); }

ThemeMode currentMode() { return mutableTokens().mode; }

const char* modeName(ThemeMode mode) {
  return mode == ThemeMode::Light ? "Light" : "Dark";
}

void applyTheme(ThemeMode mode) {
  DesignTokens& t = mutableTokens();
  t.mode = mode;
  t.color = mode == ThemeMode::Light ? makeLight() : makeDark();
  styleImGui(t);
  styleImPlot(t);
}

// ─── Fonts ──────────────────────────────────────────────────────────────────

bool loadFonts(float baseSize) {
  FontState& state = fontState();
  if (state.loaded) return state.scalable;

  ImGuiIO& io = ImGui::GetIO();
  if (!io.Fonts) return false;
  state.loaded = true;

  const std::string regular = pickFont(
      "OPENUI_FONT_REGULAR",
      {"/usr/share/fonts/truetype/inter/Inter-Regular.ttf",
       "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
       "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
       "/usr/share/fonts/TTF/DejaVuSans.ttf",
       "/System/Library/Fonts/Supplemental/Arial.ttf",
       "C:/Windows/Fonts/segoeui.ttf"});
  const std::string bold = pickFont(
      "OPENUI_FONT_BOLD",
      {"/usr/share/fonts/truetype/inter/Inter-SemiBold.ttf",
       "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
       "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
       "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
       "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
       "C:/Windows/Fonts/segoeuib.ttf"});
  const std::string italic = pickFont(
      "OPENUI_FONT_ITALIC",
      {"/usr/share/fonts/truetype/inter/Inter-Italic.ttf",
       "/usr/share/fonts/truetype/dejavu/DejaVuSans-Oblique.ttf",
       "/usr/share/fonts/truetype/liberation/LiberationSans-Italic.ttf",
       "/usr/share/fonts/TTF/DejaVuSans-Oblique.ttf",
       "/System/Library/Fonts/Supplemental/Arial Italic.ttf",
       "C:/Windows/Fonts/segoeui.ttf"});
  const std::string mono = pickFont(
      "OPENUI_FONT_MONO",
      {"/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-Regular.ttf",
       "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
       "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
       "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
       "/System/Library/Fonts/Menlo.ttc",
       "C:/Windows/Fonts/consola.ttf"});

  // Latin plus the few typographic glyphs the presets use (en/em dash, ellipsis, arrows,
  // check mark); without these ranges they rasterise as '?'.
  static const ImWchar glyphRanges[] = {0x0020, 0x00FF, 0x2013, 0x2014, 0x2026, 0x2026,
                                        0x2190, 0x2193, 0x2713, 0x2713, 0};
  const float scale = std::max(0.75f, baseSize / 15.0f);
  auto addFont = [&](const std::string& path, float size) -> ImFont* {
    if (path.empty()) return nullptr;
    return io.Fonts->AddFontFromFileTTF(path.c_str(), std::round(size * scale), nullptr,
                                        glyphRanges);
  };

  if (regular.empty()) {
    // Built-in bitmap font: every role shares it, hierarchy comes from spacing/colour.
    ImFont* fallback = io.Fonts->AddFontDefault();
    for (int i = 0; i < kTextRoleCount; i++) state.fonts[i] = fallback;
    state.scalable = false;
    return false;
  }

  const std::string boldPath = bold.empty() ? regular : bold;
  const std::string italicPath = italic.empty() ? regular : italic;
  const std::string monoPath = mono.empty() ? regular : mono;

  for (int i = 0; i < kTextRoleCount; i++) {
    const TextRole role = static_cast<TextRole>(i);
    const std::string& path = roleIsMono(role) ? monoPath
                              : roleIsItalic(role) ? italicPath
                              : roleIsBold(role)   ? boldPath
                                                   : regular;
    ImFont* loaded = addFont(path, baseSize * roleScale(role));
    state.fonts[i] = loaded ? loaded : io.Fonts->AddFontDefault();
  }
  state.scalable = true;
  return true;
}

bool fontsLoaded() { return fontState().loaded; }

ImFont* font(TextRole role) {
  FontState& state = fontState();
  ImFont* loaded = state.fonts[slot(role)];
  if (loaded) return loaded;
  ImGuiContext* ctx = ImGui::GetCurrentContext();
  return ctx ? ImGui::GetFont() : nullptr;
}

void pushFont(TextRole role) {
  ImFont* target = font(role);
  if (target) ImGui::PushFont(target);
}

void popFont() { ImGui::PopFont(); }

float lineHeight(TextRole role) {
  ImFont* target = font(role);
  return target ? target->FontSize : ImGui::GetFontSize();
}

float lineStep(TextRole role, Space leading) {
  return lineHeight(role) + space(leading) + 2.0f;
}

// ─── Drawing helpers ────────────────────────────────────────────────────────

void drawRoundedRect(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, ImU32 fill,
                     ImU32 border, float borderWidth) {
  if (!draw) return;
  if (fill) draw->AddRectFilled(min, max, fill, rounding);
  if (border && borderWidth > 0.0f)
    draw->AddRect(min, max, border, rounding, 0, borderWidth);
}

void drawShadow(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, float alpha) {
  if (!draw || alpha <= 0.0f) return;
  const Palette& c = tokens().color;
  for (int i = 6; i >= 1; i--) {
    const float spread = static_cast<float>(i) * 1.5f;
    const float weight = (1.0f - static_cast<float>(i) / 7.0f) * 0.12f * alpha;
    draw->AddRect(ImVec2(min.x - spread, min.y - spread * 0.35f + spread * 0.45f),
                  ImVec2(max.x + spread, max.y + spread + 1.0f),
                  col(c.shadow, c.shadow.w * weight), rounding + spread, 0, 1.0f);
  }
}

ImVec4 semanticColor(const std::string& variant) {
  const Palette& c = tokens().color;
  if (variant == "success") return c.success;
  if (variant == "warning") return c.warning;
  if (variant == "danger" || variant == "error" || variant == "destructive") return c.danger;
  if (variant == "info") return c.info;
  return c.textMuted;
}

ImVec4 semanticSoftColor(const std::string& variant) {
  const Palette& c = tokens().color;
  if (variant == "success") return c.successSoft;
  if (variant == "warning") return c.warningSoft;
  if (variant == "danger" || variant == "error" || variant == "destructive") return c.dangerSoft;
  if (variant == "info") return c.infoSoft;
  return c.neutralSoft;
}

const char* seriesColormapName() {
  return currentMode() == ThemeMode::Light ? "openui-light" : "openui-dark";
}

ImVec4 seriesColor(int index) {
  const Palette& c = tokens().color;
  const int count = kSeriesColors;
  return c.series[((index % count) + count) % count];
}

} // namespace openui::imgui_ui
