// openui_imgui — theme.hpp
// The OpenUI design system for Dear ImGui: a refined dark/light palette, spacing and
// radius scales, a typographic ladder, and matching ImPlot styling so charts sit on the
// same surface as the cards around them.
#pragma once

#include <imgui.h>

#include <cstdint>
#include <string>

namespace openui::imgui_ui {

enum class ThemeMode { Dark, Light };

// Spacing scale shared by every layout widget (Stack gap, card padding, control insets).
enum class Space { None, XS, S, M, L, XL, XXL };
// Corner radius scale; cards use L, controls use S/M, pills use Pill.
enum class Radius { None, XS, S, M, L, XL, XXL };

// Typographic ladder. `Mono` is used by CodeBlock and numeric tables.
enum class TextRole {
  XSmall,
  Small,
  Body,
  Large,
  XLarge,
  H3,
  H2,
  H1,
  Metric,
  Mono,
  BodyBold,
  BodyItalic,
  SmallBold,
  MonoBold
};

constexpr int kTextRoleCount = 14;
constexpr int kSeriesColors = 8;

struct Palette {
  ImVec4 canvas;
  ImVec4 surface;
  ImVec4 surfaceAlt;
  ImVec4 surfaceSunk;
  ImVec4 surfaceRaised;
  ImVec4 border;
  ImVec4 borderStrong;
  ImVec4 divider;
  ImVec4 text;
  ImVec4 textMuted;
  ImVec4 textFaint;
  ImVec4 textInverse;
  ImVec4 accent;
  ImVec4 accentHover;
  ImVec4 accentActive;
  ImVec4 accentSoft;
  ImVec4 accentText;
  ImVec4 success;
  ImVec4 successSoft;
  ImVec4 warning;
  ImVec4 warningSoft;
  ImVec4 danger;
  ImVec4 dangerSoft;
  ImVec4 info;
  ImVec4 infoSoft;
  ImVec4 neutralSoft;
  ImVec4 codeBg;
  ImVec4 codeText;
  ImVec4 overlay;
  ImVec4 shadow;
  ImVec4 series[kSeriesColors];
};

struct DesignTokens {
  ThemeMode mode = ThemeMode::Dark;
  Palette color;
  float space[7] = {0.0f, 4.0f, 8.0f, 12.0f, 16.0f, 24.0f, 32.0f};
  float radius[7] = {0.0f, 4.0f, 6.0f, 10.0f, 14.0f, 20.0f, 28.0f};
  float borderWidth = 1.0f;
  float focusRing = 2.0f;
  float controlHeight = 30.0f;
  float toggleWidth = 38.0f;
  float toggleHeight = 21.0f;
};

// ─── Active theme ───────────────────────────────────────────────────────────

// Fills the style, palette and ImPlot colors for `mode`. Safe to call repeatedly.
void applyTheme(ThemeMode mode);
ThemeMode currentMode();
const char* modeName(ThemeMode mode);
const DesignTokens& tokens();

// Rasterises the font ladder. Call once before the first frame (it appends to the shared
// atlas). Uses OPENUI_FONT_REGULAR / OPENUI_FONT_BOLD / OPENUI_FONT_ITALIC /
// OPENUI_FONT_MONO when set, then a list of well-known system paths, and finally falls
// back to ImGui's built-in font. Returns true when a scalable TTF was loaded.
bool loadFonts(float baseSize = 15.0f);
bool fontsLoaded();

// ─── Scale helpers ──────────────────────────────────────────────────────────

float space(Space value);
float radius(Radius value);
ImU32 col(const ImVec4& color);
ImU32 col(const ImVec4& color, float alpha);
ImVec4 withAlpha(const ImVec4& color, float alpha);
ImVec4 mix(const ImVec4& a, const ImVec4& b, float t);
ImVec4 hex(uint32_t rgb, float alpha = 1.0f);
ImU32 hexu(uint32_t rgb, float alpha = 1.0f);

// ─── Type helpers ───────────────────────────────────────────────────────────

ImFont* font(TextRole role);
void pushFont(TextRole role);
void popFont();
float lineHeight(TextRole role);
// Size the ladder's line height plus `leading` extra pixels.
float lineStep(TextRole role, Space leading = Space::XS);

// Small shared drawing helpers used across the widget modules.
void drawRoundedRect(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, ImU32 fill,
                     ImU32 border = 0, float borderWidth = 1.0f);
void drawShadow(ImDrawList* draw, ImVec2 min, ImVec2 max, float rounding, float alpha = 1.0f);
// Color for a semantic name used by Callout / Tag / Badge variants.
ImVec4 semanticColor(const std::string& variant);
ImVec4 semanticSoftColor(const std::string& variant);
ImVec4 seriesColor(int index);
// Name of the ImPlot colormap carrying the active series palette (registered by applyTheme).
const char* seriesColormapName();

} // namespace openui::imgui_ui
