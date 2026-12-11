// openui_imgui — widgets_content.cpp
// Text, markdown, code, callouts, tags, icons, metrics and the image family.
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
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
using detail::asStrings;
using detail::enumProp;
using detail::formatNumber;
using detail::makeElement;
using detail::toneColor;
using detail::toneSoft;

TextRole roleForSize(const std::string& size, bool bold) {
  if (size == "xs") return bold ? TextRole::SmallBold : TextRole::XSmall;
  if (size == "sm") return bold ? TextRole::SmallBold : TextRole::Small;
  if (size == "lg") return bold ? TextRole::Large : TextRole::Large;
  return bold ? TextRole::BodyBold : TextRole::Body;
}

ImVec4 metricColor(const std::string& value) {
  bool negative = false;
  for (char c : value) {
    if (c == '-') negative = true;
    if (c == '+' || (c >= '0' && c <= '9')) break;
  }
  return negative ? tokens().color.danger : tokens().color.success;
}

// ─── Inline markdown ────────────────────────────────────────────────────────

struct Run {
  enum class Kind { Text, Bold, Italic, Code, Link } kind = Kind::Text;
  std::string text;
  std::string url;
};

std::vector<Run> parseInline(const std::string& input) {
  std::vector<Run> runs;
  std::string buffer;
  auto flush = [&runs, &buffer]() {
    if (!buffer.empty()) {
      runs.push_back({Run::Kind::Text, buffer, std::string()});
      buffer.clear();
    }
  };
  size_t index = 0;
  while (index < input.size()) {
    const char c = input[index];
    if (c == '`') {
      const size_t end = input.find('`', index + 1);
      if (end != std::string::npos) {
        flush();
        runs.push_back({Run::Kind::Code, input.substr(index + 1, end - index - 1), std::string()});
        index = end + 1;
        continue;
      }
    }
    if (c == '*' && index + 1 < input.size() && input[index + 1] == '*') {
      const size_t end = input.find("**", index + 2);
      if (end != std::string::npos) {
        flush();
        runs.push_back(
            {Run::Kind::Bold, input.substr(index + 2, end - index - 2), std::string()});
        index = end + 2;
        continue;
      }
    }
    if (c == '*') {
      const size_t end = input.find('*', index + 1);
      if (end != std::string::npos && end > index + 1) {
        flush();
        runs.push_back({Run::Kind::Italic, input.substr(index + 1, end - index - 1),
                        std::string()});
        index = end + 1;
        continue;
      }
    }
    if (c == '[') {
      const size_t close = input.find(']', index + 1);
      if (close != std::string::npos && close + 1 < input.size() && input[close + 1] == '(') {
        const size_t paren = input.find(')', close + 2);
        if (paren != std::string::npos) {
          flush();
          runs.push_back({Run::Kind::Link, input.substr(index + 1, close - index - 1),
                          input.substr(close + 2, paren - close - 2)});
          index = paren + 1;
          continue;
        }
      }
    }
    buffer.push_back(c);
    index++;
  }
  flush();
  return runs;
}

struct LinkHit {
  ImVec2 min;
  ImVec2 max;
  std::string url;
};

// Draws a wrapped paragraph with inline styles. Returns the paragraph height.
float drawInline(ImGuiRenderer& renderer, const std::string& text, TextRole baseRole,
                 bool baseItalic, const ImVec4& baseColor, float indent,
                 std::vector<LinkHit>& links) {
  const DesignTokens& t = tokens();
  const std::vector<Run> runs = parseInline(text);
  const float available = std::max(40.0f, renderer.contentWidth() - indent);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float startX = origin.x + indent;
  const float maxX = startX + available;
  float x = startX;
  float y = origin.y;
  float rowHeight = lineHeight(baseRole) + 1.0f;
  ImDrawList* draw = renderer.drawList();

  auto fontFor = [&](Run::Kind kind) -> ImFont* {
    switch (kind) {
      case Run::Kind::Bold: return font(TextRole::BodyBold);
      case Run::Kind::Italic: return font(TextRole::BodyItalic);
      case Run::Kind::Code: return font(TextRole::Mono);
      case Run::Kind::Link: return font(baseRole);
      case Run::Kind::Text: return font(baseItalic && baseRole == TextRole::Body
                                            ? TextRole::BodyItalic
                                            : baseRole);
    }
    return font(baseRole);
  };

  if (runs.empty()) {
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + rowHeight));
    ImGui::Dummy(ImVec2(available, 0.0f));
    return rowHeight;
  }

  for (const Run& run : runs) {
    if (run.text.empty()) continue;
    // Split into words, keeping the whitespace attached to the previous word's advance.
    size_t index = 0;
    while (index < run.text.size()) {
      size_t next = run.text.find(' ', index);
      if (next == std::string::npos) next = run.text.size();
      std::string word = run.text.substr(index, next - index);
      const bool trailingSpace = next < run.text.size();
      if (trailingSpace) word.push_back(' ');
      index = next + (trailingSpace ? 1 : 0);
      if (word.empty()) continue;

      ImFont* wordFont = fontFor(run.kind);
      const float fontSize = wordFont ? wordFont->FontSize : ImGui::GetFontSize();
      const ImVec2 size = wordFont
                              ? wordFont->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, word.c_str())
                              : ImGui::CalcTextSize(word.c_str());
      if (x > startX && x + size.x > maxX) {
        x = startX;
        y += rowHeight;
      }
      ImVec4 color = baseColor;
      if (run.kind == Run::Kind::Code) {
        color = t.color.text;
        draw->AddRectFilled(ImVec2(x - 3.0f, y + 1.0f), ImVec2(x + size.x + 1.0f, y + size.y + 1.0f),
                            col(t.color.surfaceSunk), 4.0f);
      } else if (run.kind == Run::Kind::Link) {
        color = t.color.accent;
      } else if (run.kind == Run::Kind::Bold) {
        color = t.color.text;
      }
      draw->AddText(wordFont, fontSize, ImVec2(x, y), col(color), word.c_str());
      if (run.kind == Run::Kind::Link) {
        links.push_back({ImVec2(x, y), ImVec2(x + size.x, y + size.y), run.url});
        draw->AddLine(ImVec2(x, y + size.y), ImVec2(x + size.x, y + size.y),
                      col(t.color.accent, 0.6f), 1.0f);
      }
      rowHeight = std::max(rowHeight, std::ceil(size.y) + 2.0f);
      x += size.x;
    }
  }

  const float totalHeight = y - origin.y + rowHeight;
  ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + totalHeight));
  ImGui::Dummy(ImVec2(available, 0.0f));
  return totalHeight;
}

void handleLinkHits(const std::vector<LinkHit>& links, ImGuiRenderer& renderer) {
  if (links.empty()) return;
  const ImVec2 mouse = ImGui::GetMousePos();
  for (const auto& link : links) {
    const bool inside =
        mouse.x >= link.min.x && mouse.x <= link.max.x && mouse.y >= link.min.y &&
        mouse.y <= link.max.y;
    if (!inside) continue;
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !link.url.empty())
        renderer.openExternal(link.url);
    }
  }
}

// ─── CodeBlock ──────────────────────────────────────────────────────────────

bool isKeyword(const std::string& word) {
  static const char* keywords[] = {
      "const", "let", "var", "function", "return", "if", "else", "for", "while", "class",
      "struct", "import", "from", "export", "default", "async", "await", "new", "public",
      "private", "static", "void", "int", "float", "double", "bool", "string", "true",
      "false", "null", "nullptr", "def", "elif", "try", "catch", "finally", "throw",
      "switch", "case", "break", "continue", "type", "interface", "enum", "namespace",
      "template", "typename", "auto", "using", "this", "self", "None", "True", "False"};
  for (const char* keyword : keywords)
    if (word == keyword) return true;
  return false;
}

void drawCodeLine(ImDrawList* draw, ImFont* mono, float fontSize, ImVec2 position,
                  const std::string& line, const DesignTokens& t) {
  float x = position.x;
  size_t index = 0;
  auto emit = [&](const std::string& token, ImU32 color) {
    if (token.empty()) return;
    draw->AddText(mono, fontSize, ImVec2(x, position.y), color, token.c_str());
    x += mono->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, token.c_str()).x;
  };
  while (index < line.size()) {
    const char c = line[index];
    // Comments.
    if ((c == '#' && (index == 0 || line[index - 1] == ' ')) ||
        (c == '/' && index + 1 < line.size() && line[index + 1] == '/')) {
      emit(line.substr(index), col(t.color.textFaint));
      return;
    }
    // Strings.
    if (c == '"' || c == '\'' || c == '`') {
      size_t end = index + 1;
      while (end < line.size() && line[end] != c) {
        if (line[end] == '\\' && end + 1 < line.size()) end++;
        end++;
      }
      if (end < line.size()) end++;
      emit(line.substr(index, end - index), col(t.color.success));
      index = end;
      continue;
    }
    // Words.
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      size_t end = index;
      while (end < line.size() &&
             (std::isalnum(static_cast<unsigned char>(line[end])) || line[end] == '_'))
        end++;
      const std::string word = line.substr(index, end - index);
      emit(word, col(isKeyword(word) ? t.color.accent : t.color.codeText));
      index = end;
      continue;
    }
    // Numbers.
    if (std::isdigit(static_cast<unsigned char>(c))) {
      size_t end = index;
      while (end < line.size() &&
             (std::isdigit(static_cast<unsigned char>(line[end])) || line[end] == '.'))
        end++;
      emit(line.substr(index, end - index), col(t.color.warning));
      index = end;
      continue;
    }
    emit(std::string(1, c), col(t.color.codeText, 0.85f));
    index++;
  }
}

void codeBlockWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string language = propString(element, "language");
  const std::string code = propString(element, "codeString");

  std::vector<std::string> lines;
  std::string current;
  for (char c : code) {
    if (c == '\n') {
      lines.push_back(current);
      current.clear();
    } else if (c != '\r') {
      current.push_back(c);
    }
  }
  if (!current.empty()) lines.push_back(current);
  if (lines.empty()) lines.push_back(std::string());

  pushFont(TextRole::Mono);
  ImFont* mono = ImGui::GetFont();
  const float fontSize = ImGui::GetFontSize();
  const float lineHeightPx = ImGui::GetTextLineHeight() + 3.0f;
  popFont();

  const float padding = space(Space::M);
  const float headerHeight = language.empty() ? 0.0f : lineHeight(TextRole::XSmall) + 12.0f;
  const float gutter = mono->CalcTextSizeA(fontSize, FLT_MAX, 0.0f,
                                           std::to_string(lines.size()).c_str())
                           .x +
                       18.0f;
  const float height = headerHeight + padding * 2.0f + static_cast<float>(lines.size()) * lineHeightPx;

  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = renderer.contentWidth();
  const ImVec2 max(origin.x + width, origin.y + height);
  ImDrawList* draw = renderer.drawList();

  drawRoundedRect(draw, origin, max, radius(Radius::M), col(t.color.codeBg),
                  col(withAlpha(t.color.border, 0.9f)), 1.0f);

  float y = origin.y + padding;
  if (!language.empty()) {
    // Language badge.
    pushFont(TextRole::XSmall);
    const std::string label = language;
    const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
    draw->AddRectFilled(ImVec2(origin.x + padding, y),
                        ImVec2(origin.x + padding + textSize.x + 12.0f, y + textSize.y + 5.0f),
                        col(withAlpha(t.color.accent, 0.18f)), 4.0f);
    draw->AddText(ImVec2(origin.x + padding + 6.0f, y + 2.0f), col(t.color.accent), label.c_str());
    popFont();

    // Copy button in the header.
    ImGui::SetCursorScreenPos(ImVec2(max.x - padding - 22.0f, y - 2.0f));
    ImGui::PushID("copy");
    if (renderer.iconOnlyButton("copy-code", "copy", "tertiary", 22.0f, false)) {
      ImGui::SetClipboardText(code.c_str());
      renderer.toast("Code copied to clipboard", ToastKind::Success);
    }
    renderer.tooltip("Copy code");
    ImGui::PopID();
    y += headerHeight;
  }

  const float textTop = y;
  for (size_t index = 0; index < lines.size(); index++) {
    const float lineY = textTop + static_cast<float>(index) * lineHeightPx;
    // Line number, right aligned in the gutter.
    const std::string number = std::to_string(index + 1);
    const float numberWidth = mono->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, number.c_str()).x;
    draw->AddText(mono, fontSize,
                  ImVec2(origin.x + gutter - 12.0f - numberWidth, lineY),
                  col(t.color.textFaint, 0.85f), number.c_str());
    drawCodeLine(draw, mono, fontSize,
                 ImVec2(origin.x + gutter, lineY), lines[index], t);
  }

  ImGui::SetCursorScreenPos(ImVec2(origin.x, max.y));
  ImGui::Dummy(ImVec2(width, 0.0f));
  (void)ctx;
}

// ─── Markdown ───────────────────────────────────────────────────────────────

void markdownWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string variant = enumProp(element, "variant", "clear");
  const std::string markdown = propString(element, "textMarkdown");
  if (markdown.empty()) return;

  const bool framed = variant == "card" || variant == "sunk";
  SurfaceOptions options;
  if (framed) {
    options.padding = space(Space::M);
    options.radius = radius(Radius::M);
    options.fill = variant == "sunk" ? t.color.surfaceSunk : t.color.surfaceAlt;
    renderer.beginSurface(ctx, options);
  }

  std::vector<std::string> lines;
  std::string current;
  for (char c : markdown) {
    if (c == '\n') {
      lines.push_back(current);
      current.clear();
    } else if (c != '\r') {
      current.push_back(c);
    }
  }
  lines.push_back(current);

  std::vector<LinkHit> links;
  bool inCode = false;
  std::string codeLanguage;
  std::string codeBuffer;

  for (size_t index = 0; index < lines.size(); index++) {
    std::string line = lines[index];
    if (line.size() >= 3 && line.compare(0, 3, "```") == 0) {
      if (!inCode) {
        inCode = true;
        codeLanguage = line.substr(3);
        codeBuffer.clear();
      } else {
        inCode = false;
        renderer.renderNode(
            makeElement("CodeBlock", {{"language", Value::string(codeLanguage)},
                                      {"codeString", Value::string(codeBuffer)}}),
            ctx, "code." + std::to_string(index));
        renderer.spacer(Space::S);
      }
      continue;
    }
    if (inCode) {
      codeBuffer += line + "\n";
      continue;
    }
    if (line.empty()) {
      renderer.spacer(Space::XS);
      continue;
    }
    // Headings.
    size_t hashes = 0;
    while (hashes < line.size() && hashes < 6 && line[hashes] == '#') hashes++;
    if (hashes > 0 && hashes < line.size() && line[hashes] == ' ') {
      const std::string heading = line.substr(hashes + 1);
      const TextRole role = hashes == 1 ? TextRole::H1
                            : hashes == 2 ? TextRole::H2
                            : hashes == 3 ? TextRole::H3
                                          : TextRole::Large;
      renderer.textWrapped(role, heading, t.color.text);
      renderer.spacer(hashes <= 2 ? Space::S : Space::XS);
      continue;
    }
    // Horizontal rule.
    if (line == "---" || line == "***" || line == "___") {
      renderer.divider();
      continue;
    }
    // Blockquote.
    if (line.size() > 1 && line[0] == '>') {
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      const float startY = origin.y;
      renderer.textWrapped(TextRole::BodyItalic, line.substr(line.size() > 1 && line[1] == ' ' ? 2 : 1),
                           t.color.textMuted);
      const float endY = ImGui::GetCursorScreenPos().y;
      renderer.drawList()->AddRectFilled(ImVec2(origin.x, startY + 1.0f),
                                         ImVec2(origin.x + 3.0f, endY - 2.0f),
                                         col(t.color.borderStrong), 2.0f);
      continue;
    }
    // Unordered list.
    if (line.size() > 1 && (line[0] == '-' || line[0] == '*' || line[0] == '+') && line[1] == ' ') {
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      renderer.drawList()->AddCircleFilled(ImVec2(origin.x + 4.0f, origin.y + lineHeight(TextRole::Body) * 0.5f),
                                           2.0f, col(t.color.accent));
      drawInline(renderer, line.substr(2), TextRole::Body, false, t.color.text, space(Space::M) + 2.0f,
                 links);
      continue;
    }
    // Ordered list.
    {
      size_t digits = 0;
      while (digits < line.size() && std::isdigit(static_cast<unsigned char>(line[digits])))
        digits++;
      if (digits > 0 && digits + 1 < line.size() && line[digits] == '.' && line[digits + 1] == ' ') {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const std::string number = line.substr(0, digits) + ".";
        pushFont(TextRole::Small);
        renderer.drawList()->AddText(ImVec2(origin.x, origin.y + 2.0f), col(t.color.textFaint),
                                     number.c_str());
        popFont();
        drawInline(renderer, line.substr(digits + 2), TextRole::Body, false, t.color.text,
                   space(Space::L), links);
        continue;
      }
    }
    drawInline(renderer, line, TextRole::Body, false, t.color.textMuted, 0.0f, links);
  }
  if (inCode && !codeBuffer.empty()) {
    renderer.renderNode(makeElement("CodeBlock", {{"language", Value::string(codeLanguage)},
                                                  {"codeString", Value::string(codeBuffer)}}),
                        ctx, "code.tail");
  }
  handleLinkHits(links, renderer);
  if (framed) renderer.endSurface();
}

// ─── Text widgets ───────────────────────────────────────────────────────────

void textWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  const std::string value = propString(element, "value");
  const std::string subtext = propString(element, "subtext");
  const std::string size = enumProp(element, "size", "sm");
  const std::string variant = enumProp(element, "variant", "text");
  const std::string subtextVariant = enumProp(element, "subtextVariant", "text");
  const bool numeric = variant == "number";

  const TextRole role = numeric ? (size == "lg" ? TextRole::Large : TextRole::Mono)
                                : roleForSize(size, false);
  if (!value.empty()) renderer.textWrapped(role, value, t.color.text);
  if (!subtext.empty()) {
    const TextRole subRole = subtextVariant == "metric" ? TextRole::SmallBold
                             : subtextVariant == "number" ? TextRole::Mono
                                                          : TextRole::Small;
    renderer.textWrapped(subRole, subtext,
                         subtextVariant == "metric" ? metricColor(subtext) : t.color.textMuted);
  }
}

void boldTextWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  const std::string value = propString(element, "value");
  const std::string subtext = propString(element, "subtext");
  const std::string size = enumProp(element, "size", "sm");
  const std::string variant = enumProp(element, "variant", "text");
  const std::string subtextVariant = enumProp(element, "subtextVariant", "text");
  const bool numeric = variant == "number";

  const TextRole role = numeric ? (size == "lg" ? TextRole::Metric : TextRole::MonoBold)
                                : roleForSize(size, true);
  if (!value.empty()) renderer.textWrapped(role, value, t.color.text);
  if (!subtext.empty()) {
    const TextRole subRole = subtextVariant == "metric" ? TextRole::SmallBold
                             : subtextVariant == "number" ? TextRole::Mono
                                                          : TextRole::Small;
    renderer.textWrapped(subRole, subtext,
                         subtextVariant == "metric" ? metricColor(subtext) : t.color.textMuted);
  }
}

void textContentWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  const std::string text = propString(element, "text");
  if (text.empty()) return;
  const std::string size = enumProp(element, "size", "default");
  TextRole role = TextRole::Body;
  ImVec4 color = t.color.text;
  if (size == "small") {
    role = TextRole::Small;
    color = t.color.textMuted;
  } else if (size == "large") {
    role = TextRole::Large;
  } else if (size == "small-heavy") {
    role = TextRole::SmallBold;
  } else if (size == "large-heavy") {
    role = TextRole::H3;
  }
  renderer.textWrapped(role, text, color);
}

void inlineHeaderWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  renderer.textWrapped(TextRole::H3, propString(element, "heading"), t.color.text);
  const std::string description = propString(element, "description");
  if (!description.empty()) {
    renderer.spacer(Space::XS);
    renderer.textWrapped(TextRole::Small, description, t.color.textMuted);
  }
}

void labelWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  renderer.text(TextRole::SmallBold, propString(element, "text"), tokens().color.textMuted);
}

// ─── Callouts ───────────────────────────────────────────────────────────────

void calloutWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string variant = enumProp(element, "variant", "info");
  const bool bound = renderer.isBound(element, "visible");
  bool visible = true;
  if (bound) {
    visible = openui::toBoolean(renderer.readBound(ctx, element, "visible", Value::boolean(true)));
    // Bound callouts behave like toasts: the React library auto-dismisses every variant
    // after three seconds by writing `false` back through the `$visible` binding.
    if (visible) {
      const std::string key = ctx.idPath + ":born";
      const float born = renderer.cachedMetric(key, -1.0f);
      if (born < 0.0f) {
        renderer.setCachedMetric(key, static_cast<float>(ImGui::GetTime()));
      } else if (static_cast<float>(ImGui::GetTime()) - born > 3.0f) {
        renderer.writeBound(ctx, element, "visible", Value::boolean(false));
        visible = false;
      }
    }
  }
  if (!visible) return;

  // React maps Callout's "error" onto the warning surface, while TextCallout keeps danger.
  const std::string tone = variant == "error" ? "warning" : variant;
  const ImVec4 accent = toneColor(tone);
  const ImVec4 soft = toneSoft(tone);
  SurfaceOptions options;
  options.padding = space(Space::M);
  options.radius = radius(Radius::M);
  options.fill = soft;
  options.border = withAlpha(accent, 0.45f);
  renderer.beginSurface(ctx, options);

  const char* icon = tone == "success" ? "circle-check"
                     : tone == "warning" ? "alert-triangle"
                     : tone == "danger" ? "alert-circle"
                                          : "info";
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  drawIcon(renderer.drawList(), icon, ImVec2(origin.x + 9.0f, origin.y + 9.0f), 17.0f,
           col(accent));
  ImGui::Dummy(ImVec2(24.0f, 20.0f));

  const ImVec2 textOrigin = ImVec2(origin.x + 26.0f, origin.y);
  ImGui::SetCursorScreenPos(textOrigin);
  // The dismiss target needs its own gutter; without one the text can use the full right
  // edge, so an unbound callout keeps symmetric horizontal padding.
  renderer.pushWidth(renderer.contentWidth() - 26.0f - (bound ? 26.0f : 0.0f));
  renderer.textWrapped(TextRole::BodyBold, propString(element, "title"), t.color.text);
  const std::string description = propString(element, "description");
  if (!description.empty()) {
    renderer.spacer(Space::XS);
    renderer.textWrapped(TextRole::Small, description, t.color.textMuted);
  }
  renderer.popWidth();

  if (bound) {
    // A 16px dismiss target centred on the title line keeps the callout's top and bottom
    // insets equal instead of letting a 20px button set the block height on its own.
    const float dismiss = 16.0f;
    const float titleLine = lineHeight(TextRole::BodyBold);
    ImGui::SetCursorScreenPos(
        ImVec2(origin.x + renderer.contentWidth() - dismiss,
               origin.y + std::max(0.0f, (titleLine - dismiss) * 0.5f)));
    ImGui::PushID("dismiss");
    if (renderer.iconOnlyButton("dismiss", "x", "tertiary", dismiss, true))
      renderer.writeBound(ctx, element, "visible", Value::boolean(false));
    ImGui::PopID();
  }
  renderer.endSurface();
}

void textCalloutWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string variant = enumProp(element, "variant", "neutral");
  const ImVec4 accent = toneColor(variant);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::Indent(space(Space::M));
  // Match Callout's vertical rhythm so a boxed and a text callout sharing a row start on the
  // same title baseline; the rule still spans only the text block.
  renderer.spacer(Space::M);
  const float textTop = ImGui::GetCursorScreenPos().y;
  renderer.textWrapped(TextRole::BodyBold, propString(element, "title"), t.color.text);
  const std::string description = propString(element, "description");
  if (!description.empty()) {
    renderer.spacer(Space::XS);
    renderer.textWrapped(TextRole::Small, description, t.color.textMuted);
  }
  const float textBottom = ImGui::GetCursorScreenPos().y;
  renderer.spacer(Space::M);
  ImGui::Unindent(space(Space::M));
  renderer.drawList()->AddRectFilled(ImVec2(origin.x, textTop + 1.0f),
                                     ImVec2(origin.x + 3.0f, textBottom - 2.0f), col(accent), 2.0f);
  (void)ctx;
}

// ─── Tags and icons ─────────────────────────────────────────────────────────

void tagWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string text = propString(element, "text");
  if (text.empty()) return;
  const std::string variant = enumProp(element, "variant", "neutral");
  const std::string size = enumProp(element, "size", "md");
  const ImVec4 fg = variant == "neutral" ? t.color.textMuted : toneColor(variant);
  const ImVec4 bg = variant == "neutral" ? t.color.neutralSoft : toneSoft(variant);
  const TextRole role = size == "sm" ? TextRole::XSmall : size == "lg" ? TextRole::Body
                                                                      : TextRole::Small;

  const Value* icon = propOf(element, "icon");
  std::string iconName;
  std::string iconCategory;
  if (icon) {
    if (const ElementNode* iconElement = asElement(*icon)) {
      iconName = propString(*iconElement, "name");
      iconCategory = propString(*iconElement, "category");
    }
  }

  pushFont(role);
  const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
  const float padX = size == "sm" ? 7.0f : space(Space::S);
  const float height = textSize.y + (size == "lg" ? 10.0f : 6.0f);
  const float iconSize = textSize.y + 1.0f;
  const float iconSpace = iconName.empty() && iconCategory.empty() ? 0.0f : iconSize + 4.0f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = textSize.x + padX * 2.0f + iconSpace;
  ImDrawList* draw = renderer.drawList();
  drawRoundedRect(draw, origin, ImVec2(origin.x + width, origin.y + height), height * 0.5f,
                  col(bg));
  if (iconSpace > 0.0f) {
    drawIcon(draw, resolveIconName(iconName, iconCategory),
             ImVec2(origin.x + padX + iconSize * 0.5f, origin.y + height * 0.5f), iconSize,
             col(fg), 1.5f);
  }
  draw->AddText(ImVec2(origin.x + padX + iconSpace, origin.y + (height - textSize.y) * 0.5f),
                col(fg), text.c_str());
  ImGui::Dummy(ImVec2(width, height));
  popFont();
  (void)ctx;
}

void tagBlockWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const Value* tagsValue = propOf(element, "tags");
  if (!tagsValue) return;
  const std::vector<std::string> tags = asStrings(*tagsValue);
  if (tags.empty()) return;
  const std::string size = enumProp(element, "size", "md");
  const TextRole role = size == "sm" ? TextRole::XSmall : size == "lg" ? TextRole::Body
                                                                      : TextRole::Small;
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float gapX = space(Space::XS) + 2.0f;
  const float maxX = start.x + renderer.contentWidth();
  pushFont(role);
  const float height = ImGui::GetTextLineHeight() + 6.0f;
  float x = start.x;
  float y = start.y;
  ImDrawList* draw = renderer.drawList();
  for (const auto& tag : tags) {
    const ImVec2 textSize = ImGui::CalcTextSize(tag.c_str());
    const float width = textSize.x + 14.0f;
    if (x > start.x && x + width > maxX) {
      x = start.x;
      y += height + gapX;
    }
    drawRoundedRect(draw, ImVec2(x, y), ImVec2(x + width, y + height), height * 0.5f,
                    col(t.color.surfaceSunk), col(t.color.border), 1.0f);
    draw->AddText(ImVec2(x + 7.0f, y + 3.0f), col(t.color.textMuted), tag.c_str());
    x += width + gapX;
  }
  popFont();
  ImGui::SetCursorScreenPos(ImVec2(start.x, y + height));
  ImGui::Dummy(ImVec2(renderer.contentWidth(), 0.0f));
  (void)ctx;
}

void iconWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const std::string name = propString(element, "name");
  const std::string category = propString(element, "category");
  const float size = 18.0f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const std::string resolved = resolveIconName(name, category);
  drawIcon(renderer.drawList(), resolved, ImVec2(origin.x + size * 0.5f, origin.y + size * 0.5f),
           size, col(tokens().color.textMuted));
  ImGui::Dummy(ImVec2(size, size));
  if (!name.empty() && resolved != name) {
    renderer.tooltip("Icon: " + resolved);
  }
  (void)ctx;
}

void iconTextWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const Value* iconValue = propOf(element, "icon");
  std::string iconName;
  std::string iconCategory;
  if (iconValue) {
    if (const ElementNode* iconElement = asElement(*iconValue)) {
      iconName = propString(*iconElement, "name");
      iconCategory = propString(*iconElement, "category");
    }
  }
  const std::string iconVariant = enumProp(element, "iconVariant", "neutral");
  const std::string iconSize = enumProp(element, "iconSize", "m");
  const float size = iconSize == "xs" ? 14.0f
                     : iconSize == "s" || iconSize == "sm" ? 16.0f
                     : iconSize == "l" || iconSize == "lg" ? 22.0f
                     : iconSize == "xl" ? 26.0f
                                        : 19.0f;
  const ImVec4 tone = iconVariant == "neutral" ? t.color.textMuted : toneColor(iconVariant);
  const ImVec4 bubble = iconVariant == "filled" ? tone
                        : iconVariant == "inverted" ? t.color.surfaceAlt
                                                    : toneSoft(iconVariant);
  const ImVec4 iconColor = iconVariant == "filled" || iconVariant == "inverted"
                               ? (iconVariant == "filled" ? t.color.textInverse : tone)
                               : tone;
  const std::string title = propString(element, "title");
  const std::string subtitle = propString(element, "subtitle");
  const bool bold = propBool(element, "bold", false);
  const bool vertical = enumProp(element, "layout", "horizontal") == "vertical";
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float bubbleSize = size + 12.0f;
  ImDrawList* draw = renderer.drawList();

  if (vertical) {
    draw->AddCircleFilled(ImVec2(origin.x + bubbleSize * 0.5f, origin.y + bubbleSize * 0.5f),
                          bubbleSize * 0.5f, col(bubble));
    drawIcon(draw, resolveIconName(iconName, iconCategory),
             ImVec2(origin.x + bubbleSize * 0.5f, origin.y + bubbleSize * 0.5f), size,
             col(iconColor));
    ImGui::Dummy(ImVec2(bubbleSize, bubbleSize));
    renderer.spacer(Space::XS);
    renderer.textWrapped(bold ? TextRole::BodyBold : TextRole::Body, title, t.color.text);
    if (!subtitle.empty())
      renderer.textWrapped(TextRole::Small, subtitle, t.color.textMuted);
    return;
  }

  draw->AddCircleFilled(ImVec2(origin.x + bubbleSize * 0.5f, origin.y + bubbleSize * 0.5f),
                        bubbleSize * 0.5f, col(bubble));
  drawIcon(draw, resolveIconName(iconName, iconCategory),
           ImVec2(origin.x + bubbleSize * 0.5f, origin.y + bubbleSize * 0.5f), size,
           col(iconColor));
  const float textX = origin.x + bubbleSize + space(Space::S);
  // Both lines start to the right of the icon bubble and wrap inside the remaining width,
  // so the icon can never overlap the title or the subtitle.
  const float textWidth = std::max(20.0f, renderer.contentWidth() - (bubbleSize + space(Space::S)));
  ImGui::SetCursorScreenPos(ImVec2(textX, origin.y + 1.0f));
  renderer.pushWidth(textWidth);
  renderer.textWrapped(bold ? TextRole::BodyBold : TextRole::Body, title, t.color.text);
  if (!subtitle.empty()) {
    // Wrapped text returns the cursor to the cell's left edge; move it back beside the icon.
    ImGui::SetCursorScreenPos(ImVec2(textX, ImGui::GetCursorScreenPos().y));
    renderer.textWrapped(TextRole::Small, subtitle, t.color.textMuted);
  }
  renderer.popWidth();
  const float textBottom = ImGui::GetItemRectMax().y;
  ImGui::SetCursorScreenPos(ImVec2(origin.x, std::max(origin.y + bubbleSize, textBottom)));
  ImGui::Dummy(ImVec2(1.0f, 0.0f));
  (void)ctx;
}

void metricTrend(ImGuiRenderer& renderer, const ElementNode& element) {
  const Value* trend = propOf(element, "trend");
  if (!trend || trend->tag() != Value::Tag::Object) return;
  const std::string direction = trend->get("direction").isNull()
                                    ? std::string("up")
                                    : displayText(trend->get("direction"));
  const double value = openui::toNumber(trend->get("value"));
  const bool up = direction != "down";
  const ImVec4 color = up ? tokens().color.success : tokens().color.danger;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  drawIcon(renderer.drawList(), up ? "trending-up" : "trending-down",
           ImVec2(origin.x + 7.0f, origin.y + lineHeight(TextRole::Small) * 0.5f), 12.0f,
           col(color));
  ImGui::Dummy(ImVec2(15.0f, lineHeight(TextRole::Small)));
  ImGui::SameLine(0.0f, 2.0f);
  renderer.text(TextRole::SmallBold, formatNumber(value, 1) + "%", color);
}

void metricInlineWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  const std::string value = propString(element, "value");
  renderer.text(TextRole::Metric, value, t.color.text);
  if (propOf(element, "trend")) {
    ImGui::SameLine(0.0f, space(Space::XS));
    metricTrend(renderer, element);
  }
  const std::string subtext = propString(element, "subtext");
  if (!subtext.empty()) renderer.text(TextRole::Small, subtext, t.color.textMuted);
}

void metricStrikethroughWidget(ImGuiRenderer& renderer, const ElementNode& element,
                               const NodeCtx&) {
  const DesignTokens& t = tokens();
  const std::string value = propString(element, "value");
  const std::string previous = propString(element, "previousValue");
  renderer.text(TextRole::Metric, value, t.color.text);
  if (propOf(element, "trend")) {
    ImGui::SameLine(0.0f, space(Space::XS));
    metricTrend(renderer, element);
  }
  const std::string subtext = propString(element, "subtext");
  if (!subtext.empty()) renderer.text(TextRole::Small, subtext, t.color.textMuted);
  if (!previous.empty()) {
    pushFont(TextRole::Small);
    const ImVec2 textSize = ImGui::CalcTextSize(previous.c_str());
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::TextUnformatted(previous.c_str());
    const ImVec2 drawn = ImGui::GetItemRectMin();
    renderer.drawList()->AddLine(ImVec2(drawn.x, drawn.y + textSize.y * 0.5f),
                                 ImVec2(drawn.x + textSize.x, drawn.y + textSize.y * 0.5f),
                                 col(t.color.textFaint), 1.2f);
    popFont();
    (void)origin;
  }
}

// ─── Images ─────────────────────────────────────────────────────────────────

void paintImage(ImGuiRenderer& renderer, const std::string& src, const std::string& alt,
                float height, const std::string& iconName = "image") {
  const float width = renderer.contentWidth();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  TextureInfo texture;
  if (renderer.textureFor(src, texture) && texture.id) {
    renderer.drawList()->AddImage(texture.id, origin, ImVec2(origin.x + width, origin.y + height),
                                  texture.uv0, texture.uv1);
  } else {
    detail::drawImagePlaceholder(renderer.drawList(), origin,
                                 ImVec2(origin.x + width, origin.y + height), alt, iconName,
                                 radius(Radius::M));
  }
  ImGui::Dummy(ImVec2(width, height));
}

void imageWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const std::string alt = propString(element, "alt");
  const std::string src = propString(element, "src");
  paintImage(renderer, src, alt, alt.empty() ? 96.0f : 110.0f);
}

void imageBlockWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const std::string src = propString(element, "src");
  const std::string alt = propString(element, "alt");
  paintImage(renderer, src, alt, 208.0f);
}

void imageGalleryWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const Value* images = propOf(element, "images");
  if (!images) return;
  const std::vector<Value> items = asList(*images);
  if (items.empty()) return;

  // Click-to-preview: a tile records its index; the popup renders the same source at a
  // larger size. The active index survives frames while the popup is open.
  const std::string requestKey = ctx.idPath + ":gallery.request";
  const std::string activeKey = ctx.idPath + ":gallery.active";
  int requested = static_cast<int>(renderer.cachedMetric(requestKey, -1.0f));
  renderer.setCachedMetric(requestKey, -1.0f);
  int active = static_cast<int>(renderer.cachedMetric(activeKey, -1.0f));
  const std::string popupId = "gallery-preview##" + ctx.idPath;
  if (requested >= 0 && requested < static_cast<int>(items.size())) {
    active = requested;
    renderer.setCachedMetric(activeKey, static_cast<float>(active));
    ImGui::OpenPopup(popupId.c_str());
  }

  const int columns = std::min(3, static_cast<int>(items.size()));
  const float gap = space(Space::S);
  float y = ImGui::GetCursorScreenPos().y;
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float cellWidth =
      (renderer.contentWidth() - gap * static_cast<float>(columns - 1)) /
      static_cast<float>(columns);
  const float imageHeight = cellWidth * 0.62f;
  for (size_t index = 0; index < items.size(); index++) {
    const ElementNode* item = asElement(items[index]);
    if (!item) continue;
    const int column = static_cast<int>(index) % columns;
    if (column == 0 && index > 0) y += imageHeight + gap + 20.0f;
    const ImVec2 cell(start.x + static_cast<float>(column) * (cellWidth + gap), y);
    const std::string src = propString(*item, "src");
    ImGui::SetCursorScreenPos(cell);
    ImGui::PushID(static_cast<int>(index));
    ImGui::InvisibleButton("gallery-tile", ImVec2(cellWidth, imageHeight));
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked())
      renderer.setCachedMetric(requestKey, static_cast<float>(index));
    TextureInfo texture;
    if (renderer.textureFor(src, texture) && texture.id) {
      renderer.drawList()->AddImage(texture.id, cell,
                                    ImVec2(cell.x + cellWidth, cell.y + imageHeight), texture.uv0,
                                    texture.uv1);
    } else {
      detail::drawImagePlaceholder(renderer.drawList(), cell,
                                   ImVec2(cell.x + cellWidth, cell.y + imageHeight),
                                   propString(*item, "alt"), "image", radius(Radius::S));
    }
    if (hovered)
      renderer.drawList()->AddRect(cell, ImVec2(cell.x + cellWidth, cell.y + imageHeight),
                                   col(t.color.accent, 0.9f), radius(Radius::S), 0, 2.0f);
    ImGui::PopID();
    const std::string details = propString(*item, "details");
    if (!details.empty()) {
      ImGui::SetCursorScreenPos(ImVec2(cell.x, cell.y + imageHeight + 4.0f));
      renderer.pushWidth(cellWidth);
      renderer.text(TextRole::XSmall, details, t.color.textMuted);
      renderer.popWidth();
    }
  }
  ImGui::SetCursorScreenPos(ImVec2(start.x, y + imageHeight + 24.0f));
  ImGui::Dummy(ImVec2(renderer.contentWidth(), 0.0f));

  if (active < 0 || active >= static_cast<int>(items.size())) return;
  const ElementNode* preview = asElement(items[static_cast<size_t>(active)]);
  if (!preview) return;

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space(Space::L), space(Space::L)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, radius(Radius::L));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, t.color.surface);
  ImGui::PushStyleColor(ImGuiCol_Border, t.color.border);
  ImGui::SetNextWindowSizeConstraints(ImVec2(520.0f, 0.0f), ImVec2(520.0f, 900.0f));
  bool close = false;
  if (ImGui::BeginPopupModal(popupId.c_str(), nullptr,
                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
    renderer.pushWidth(520.0f - space(Space::L) * 2.0f);
    const std::string alt = propString(*preview, "alt");
    detail::imageFromProvider(renderer, propString(*preview, "src"),
                              alt.empty() ? "Preview" : alt, 320.0f, "image",
                              radius(Radius::M));
    renderer.spacer(Space::S);
    if (!alt.empty()) renderer.text(TextRole::Body, alt, t.color.text);
    const std::string details = propString(*preview, "details");
    if (!details.empty()) renderer.text(TextRole::Small, details, t.color.textMuted);
    renderer.spacer(Space::S);
    if (renderer.button("Close", "secondary", "button", "medium")) close = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) close = true;
    renderer.popWidth();
    if (close) {
      renderer.setCachedMetric(activeKey, -1.0f);
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(2);
}

void imageTextWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx& ctx) {
  const DesignTokens& t = tokens();
  const std::string src = propString(element, "src");
  const std::string alt = propString(element, "alt");
  const std::string title = propString(element, "title");
  const std::string subtitle = propString(element, "subtitle");
  const bool bold = propBool(element, "bold", false);
  const bool vertical = enumProp(element, "layout", "horizontal") == "vertical";
  const float imageSize = static_cast<float>(propNumber(element, "imageSize", 64.0));
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  TextureInfo texture;
  const bool hasTexture = renderer.textureFor(src, texture) && texture.id;

  if (vertical) {
    paintImage(renderer, src, alt, imageSize * 1.4f);
    renderer.spacer(Space::XS);
    renderer.textWrapped(bold ? TextRole::BodyBold : TextRole::Body, title, t.color.text);
    if (!subtitle.empty())
      renderer.textWrapped(TextRole::Small, subtitle, t.color.textMuted);
    return;
  }

  if (hasTexture) {
    renderer.drawList()->AddImage(texture.id, origin,
                                  ImVec2(origin.x + imageSize, origin.y + imageSize), texture.uv0,
                                  texture.uv1);
  } else {
    detail::drawImagePlaceholder(renderer.drawList(), origin,
                                 ImVec2(origin.x + imageSize, origin.y + imageSize), std::string(),
                                 "image", radius(Radius::S));
  }
  const float textX = origin.x + imageSize + space(Space::S);
  const float textWidth = std::max(24.0f, renderer.contentWidth() - (textX - origin.x));
  ImGui::SetCursorScreenPos(ImVec2(textX, origin.y + 2.0f));
  renderer.pushWidth(textWidth);
  renderer.textWrapped(bold ? TextRole::BodyBold : TextRole::Body, title, t.color.text);
  if (!subtitle.empty()) renderer.textWrapped(TextRole::Small, subtitle, t.color.textMuted);
  renderer.popWidth();
  ImGui::SetCursorScreenPos(
      ImVec2(origin.x, std::max(origin.y + imageSize, ImGui::GetItemRectMax().y)));
  ImGui::Dummy(ImVec2(1.0f, 0.0f));
  (void)ctx;
}

void imageTextLargeWidget(ImGuiRenderer& renderer, const ElementNode& element, const NodeCtx&) {
  const DesignTokens& t = tokens();
  const std::string src = propString(element, "src");
  const std::string alt = propString(element, "alt");
  paintImage(renderer, src, alt, 160.0f);
  renderer.spacer(Space::S);
  renderer.textWrapped(propBool(element, "bold", false) ? TextRole::H3 : TextRole::Large,
                       propString(element, "title"), t.color.text);
  const std::string subtitle = propString(element, "subtitle");
  if (!subtitle.empty()) renderer.textWrapped(TextRole::Small, subtitle, t.color.textMuted);
}

} // namespace

namespace detail {

void registerContentWidgets(ImGuiRenderer& renderer) {
  renderer.registerComponent("Text", textWidget, "content");
  renderer.registerComponent("BoldText", boldTextWidget, "content");
  renderer.registerComponent("TextContent", textContentWidget, "content");
  renderer.registerComponent("InlineHeader", inlineHeaderWidget, "content");
  renderer.registerComponent("Label", labelWidget, "content");
  renderer.registerComponent("MarkDownRenderer", markdownWidget, "content");
  renderer.registerComponent("CodeBlock", codeBlockWidget, "content");
  renderer.registerComponent("Callout", calloutWidget, "content");
  renderer.registerComponent("TextCallout", textCalloutWidget, "content");
  renderer.registerComponent("Tag", tagWidget, "data");
  renderer.registerComponent("TagBlock", tagBlockWidget, "data");
  renderer.registerComponent("Icon", iconWidget, "data");
  renderer.registerComponent("IconText", iconTextWidget, "cards");
  renderer.registerComponent("MetricIndicatorInline", metricInlineWidget, "cards");
  renderer.registerComponent("MetricIndicatorWithStrikethrough", metricStrikethroughWidget,
                             "cards");
  renderer.registerComponent("Image", imageWidget, "content");
  renderer.registerComponent("ImageBlock", imageBlockWidget, "content");
  renderer.registerComponent("ImageGallery", imageGalleryWidget, "content");
  renderer.registerComponent("ImageText", imageTextWidget, "cards");
  renderer.registerComponent("ImageTextLarge", imageTextLargeWidget, "cards");
}

} // namespace detail
} // namespace openui::imgui_ui
