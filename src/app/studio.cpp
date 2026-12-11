// openui_imgui_app — studio.cpp
// Implements the Interactive Studio: command bar, scrolling OpenUI surface, inspector
// drawer, simulated/network streaming and the API settings dialog.
#include "studio.hpp"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "demos.hpp"
#include "openui_imgui/theme.hpp"
#include "openui_lang/evaluator.hpp"
#include "openui_lang/schema.hpp"

namespace openui::app {
namespace {

constexpr float kCommandBarHeight = 118.0f;
constexpr float kInspectorWidth = 468.0f;
constexpr size_t kMaxLogEntries = 90;

std::string formatInteger(long long value) {
  std::string digits = std::to_string(value < 0 ? -value : value);
  std::string out;
  int count = 0;
  for (long long i = static_cast<long long>(digits.size()) - 1; i >= 0; i--) {
    out.push_back(digits[static_cast<size_t>(i)]);
    if (++count % 3 == 0 && i > 0) out.push_back(',');
  }
  if (value < 0) out.push_back('-');
  std::reverse(out.begin(), out.end());
  return out;
}

std::string formatDouble(double value, int decimals) {
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
  return std::string(buffer);
}

double millisecondsSince(std::chrono::steady_clock::time_point start) {
  const auto elapsed = std::chrono::steady_clock::now() - start;
  return std::chrono::duration<double, std::milli>(elapsed).count();
}

void sectionLabel(const char* text) {
  ImGui::PushFont(openui::imgui_ui::font(openui::imgui_ui::TextRole::SmallBold));
  ImGui::TextDisabled("%s", text);
  ImGui::PopFont();
}

// Soft-wrap a source listing at word/comma boundaries and indent continuation lines so a
// wrapped statement still reads as one statement instead of a run of new lines.
std::vector<std::string> wrapSourceLines(const std::string& source, int columns) {
  std::vector<std::string> lines;
  columns = std::max(16, columns);
  size_t cursor = 0;
  while (cursor <= source.size()) {
    const size_t newline = source.find('\n', cursor);
    const std::string line =
        source.substr(cursor, newline == std::string::npos ? std::string::npos : newline - cursor);
    if (line.empty()) {
      lines.emplace_back();
    } else {
      size_t start = 0;
      int limit = columns;
      while (true) {
        const size_t remaining = line.size() - start;
        if (static_cast<int>(remaining) <= limit) {
          lines.push_back((start > 0 ? "    " : "") + line.substr(start));
          break;
        }
        size_t end = start + static_cast<size_t>(limit);
        size_t split = std::string::npos;
        for (size_t index = end; index > start + 1; index--) {
          const char c = line[index - 1];
          if (c == ' ' || c == ',') {
            split = index;
            break;
          }
        }
        if (split == std::string::npos) split = end;
        std::string chunk = line.substr(start, split - start);
        while (!chunk.empty() && chunk.back() == ' ') chunk.pop_back();
        lines.push_back((start > 0 ? "    " : "") + chunk);
        start = split;
        while (start < line.size() && line[start] == ' ') start++;
        limit = std::max(8, columns - 4);
      }
    }
    if (newline == std::string::npos) break;
    cursor = newline + 1;
  }
  return lines;
}

} // namespace

StudioApp::StudioApp() : renderer_(imgui_ui::standardLibrary()) {}

StudioApp::~StudioApp() = default;

int StudioApp::presetCount() const { return openui::app::presetCount(); }

void StudioApp::init() {
  imgui_ui::applyTheme(theme_);
  systemPrompt_ =
      openui::generateSystemPrompt(imgui_ui::standardLibrary(), imgui_ui::standardPromptOptions());

  LlmConfig config = llm_.config();
  const std::string environmentKey = LlmClient::environmentApiKey();
  if (!environmentKey.empty()) config.apiKey = environmentKey;
  llm_.setConfig(config);
  llm_.setSystemPrompt(systemPrompt_);

  // Every interactive surface reports here; the drawer shows the live action log.
  renderer_.onToAssistant([this](const std::string& message) {
    logEvent("ToAssistant", message);
    prompt_ = message;
    status_ = "Assistant request staged in the prompt box";
  });
  renderer_.onOpenUrl([this](const std::string& url) { logEvent("OpenUrl", url); });
  renderer_.onCustomAction([this](const std::string& name, const Value& params) {
    logEvent("Action", name + " " + openui::jsonSerialize(params));
  });
  renderer_.onActionEvent([this](const openui::ActionEvent& event) {
    std::string detail = event.type;
    if (!event.humanFriendlyMessage.empty()) detail += " · " + event.humanFriendlyMessage;
    if (event.hasFormName) detail += " · form " + event.formName;
    logEvent("Event", detail);
  });

  loadPreset(preset_, false);
}

void StudioApp::logEvent(const std::string& kind, const std::string& detail) {
  StudioLogEntry entry;
  entry.at = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
  entry.kind = kind;
  entry.detail = detail;
  log_.push_back(std::move(entry));
  while (log_.size() > kMaxLogEntries) log_.pop_front();
}

void StudioApp::loadPreset(int index, bool stream) {
  preset_ = std::max(0, std::min(index, openui::app::presetCount() - 1));
  fullSource_ = openui::app::presetSource(preset_);
  source_.clear();
  streamCursor_ = 0;
  streamClock_ = 0.0;
  networkStream_ = false;
  if (!llm_.busy()) llm_.cancel();

  const bool simulate = stream && streamSpeed_ > 0.0f;
  streaming_ = simulate;
  if (!simulate) {
    source_ = fullSource_;
    mountCurrent(false);
    status_ = "Ready · " + openui::app::presetTitle(preset_);
  } else {
    mountCurrent(true);
    status_ = "Streaming preset · 0 / " + formatInteger((long long)fullSource_.size()) + " chars";
  }
  prompt_ = openui::app::presetExamplePrompt(preset_);
  // init() mounts the default preset and the host then selects the requested one, so loading
  // the same preset twice is routine: only a real switch earns a log line.
  if (loggedPreset_ != preset_) {
    loggedPreset_ = preset_;
    logEvent("preset", openui::app::presetTitle(preset_));
  }
}

void StudioApp::mountCurrent(bool streaming) {
  const auto start = std::chrono::steady_clock::now();
  // The reveal animation belongs to live token streaming; a fully parsed preset must be
  // opaque on its first frame (that is what --screenshot captures).
  renderer_.setStreamingReveal(streaming);
  if (streaming) {
    renderer_.updateProgram(source_, true);
  } else {
    renderer_.mountProgram(source_);
  }
  stats_.parseMilliseconds = millisecondsSince(start);
  refreshErrors();
}

void StudioApp::refreshErrors() {
  errorLines_.clear();
  if (!renderer_.hasRuntime()) return;
  const openui::ParseResult& parsed = renderer_.runtime().parseResult();
  for (const auto& error : parsed.meta.errors) {
    std::string line = error.source.empty() ? error.code : error.source + "/" + error.code;
    if (!error.statementId.empty()) line += " @ " + error.statementId;
    if (!error.message.empty()) line += " — " + error.message;
    errorLines_.push_back(line);
  }
  for (const auto& error : renderer_.runtime().runtimeErrors()) {
    std::string line = "runtime/" + error.code;
    if (!error.message.empty()) line += " — " + error.message;
    errorLines_.push_back(line);
  }
  stats_.parseErrors = static_cast<int>(parsed.meta.errors.size());
  stats_.unresolved = static_cast<int>(parsed.meta.unresolved.size());
}

void StudioApp::setPreset(int index, bool stream) {
  if (llm_.busy()) llm_.cancel();
  loadPreset(index, stream);
}

void StudioApp::setTheme(imgui_ui::ThemeMode mode) {
  theme_ = mode;
  renderer_.setThemeMode(mode);
}

void StudioApp::setStreamSpeed(float charsPerSecond) {
  streamSpeed_ = std::max(0.0f, std::min(charsPerSecond, 6000.0f));
}

void StudioApp::replayStream() {
  if (llm_.busy()) llm_.cancel();
  networkStream_ = false;
  fullSource_ = openui::app::presetSource(preset_);
  logEvent("stream", "replay · " + openui::app::presetTitle(preset_));
  if (streamSpeed_ <= 0.0f) {
    source_ = fullSource_;
    streaming_ = false;
    mountCurrent(false);
    status_ = "Rendered instantly · " + openui::app::presetTitle(preset_);
    return;
  }
  source_.clear();
  streamCursor_ = 0;
  streamClock_ = 0.0;
  streaming_ = true;
  mountCurrent(true);
  status_ = "Replaying stream · 0 / " + formatInteger((long long)fullSource_.size()) + " chars";
}

void StudioApp::finishStream() {
  streaming_ = false;
  networkStream_ = false;
  source_ = fullSource_;
  mountCurrent(false);
  status_ = "Ready · " + openui::app::presetTitle(preset_);
}

void StudioApp::cancelRequest() {
  if (llm_.busy()) llm_.cancel();
  if (networkStream_) {
    logEvent("cancel", "request cancelled");
    finishStream();
  }
}

void StudioApp::sendPrompt() {
  if (prompt_.empty()) {
    status_ = "Type a prompt first";
    return;
  }
  if (!llm_.available()) {
    status_ =
        "Streaming is unavailable in this build. Define window.openuiStreamRequest or use native.";
    logEvent("error", status_);
    return;
  }
  if (llm_.busy()) llm_.cancel();
  networkStream_ = true;
  streaming_ = true;
  source_.clear();
  fullSource_.clear();
  streamCursor_ = 0;
  streamClock_ = 0.0;
  if (!llm_.begin(prompt_)) {
    streaming_ = false;
    networkStream_ = false;
    status_ = llm_.error();
    logEvent("error", status_);
    apiPopupRequested_ = true;
    return;
  }
  mountCurrent(true);
  logEvent("request", llm_.config().model + " · " + llm_.config().endpoint);
  status_ = "Streaming " + llm_.config().model;
}

void StudioApp::stepSimulatedStream(float deltaSeconds) {
  if (fullSource_.empty()) {
    finishStream();
    return;
  }
  streamClock_ += static_cast<double>(deltaSeconds) * static_cast<double>(streamSpeed_);
  size_t target = static_cast<size_t>(streamClock_);
  if (target > fullSource_.size()) target = fullSource_.size();
  if (target != streamCursor_) {
    streamCursor_ = target;
    source_ = fullSource_.substr(0, streamCursor_);
    mountCurrent(true);
    status_ = "Streaming preset · " + formatInteger((long long)streamCursor_) + " / " +
              formatInteger((long long)fullSource_.size()) + " chars";
  }
  if (streamCursor_ >= fullSource_.size()) finishStream();
}

void StudioApp::stepNetworkStream() {
  std::string chunk;
  if (llm_.drain(chunk) > 0) {
    source_ += chunk;
    fullSource_ = source_;
    mountCurrent(true);
    status_ = "Streaming " + llm_.config().model + " · " +
              formatInteger((long long)source_.size()) + " chars";
  }
  if (llm_.busy()) return;
  const LlmState state = llm_.state();
  if (state == LlmState::Error) {
    logEvent("error", llm_.error());
    streaming_ = false;
    networkStream_ = false;
    mountCurrent(false);
    status_ = "Stream error: " + llm_.error();
    return;
  }
  if (state == LlmState::Done) {
    logEvent("done", "stream complete · " + formatInteger((long long)source_.size()) + " chars");
    finishStream();
  }
}

void StudioApp::tick(float deltaSeconds) {
  if (!streaming_) return;
  if (networkStream_)
    stepNetworkStream();
  else
    stepSimulatedStream(deltaSeconds);
}

void StudioApp::reportFrame(int vertices) { stats_.vertices = vertices; }

std::string StudioApp::telemetryText() const {
  const ImGuiIO& io = ImGui::GetIO();
  std::string text = formatDouble(io.Framerate, 1) + " FPS  ·  parse " +
                     formatDouble(stats_.parseMilliseconds, 2) + " ms  ·  " +
                     formatInteger(stats_.vertices) + " verts";
  if (stats_.parseErrors > 0 || stats_.unresolved > 0)
    text += "  ·  " + formatInteger(stats_.parseErrors) + " errors  ·  " +
            formatInteger(stats_.unresolved) + " unresolved";
  return text;
}

void StudioApp::drawBadge(const std::string& text, const ImVec4& fg, const ImVec4& bg) {
  ImDrawList* draw = ImGui::GetWindowDrawList();
  ImGui::PushFont(imgui_ui::font(imgui_ui::TextRole::Small));
  const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float height = ImGui::GetTextLineHeight() + 6.0f;
  const float width = textSize.x + 16.0f;
  imgui_ui::drawRoundedRect(draw, origin, ImVec2(origin.x + width, origin.y + height),
                            height * 0.5f, imgui_ui::col(bg));
  draw->AddText(ImVec2(origin.x + 8.0f, origin.y + (height - textSize.y) * 0.5f),
                imgui_ui::col(fg), text.c_str());
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(width, height));
}

void StudioApp::drawCommandBar() {
  const imgui_ui::Palette& palette = imgui_ui::tokens().color;
  const float barWidth = ImGui::GetContentRegionAvail().x;

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 10.0f));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, palette.surfaceAlt);
  ImGui::BeginChild("##commandbar", ImVec2(barWidth, kCommandBarHeight), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

  // ── Row 1: brand, preset selector, telemetry ──
  ImGui::PushFont(imgui_ui::font(imgui_ui::TextRole::H3));
  ImGui::TextUnformatted("OpenUI Studio");
  ImGui::PopFont();
  ImGui::SameLine(0.0f, 10.0f);
  drawBadge("native", palette.accent, palette.accentSoft);
  ImGui::SameLine(0.0f, 16.0f);
  // Wide enough for "5 · Streaming & reactive stress" plus the combo arrow.
  ImGui::SetNextItemWidth(272.0f);
  const std::string current = formatInteger(preset_) + " · " + openui::app::presetTitle(preset_);
  if (ImGui::BeginCombo("##preset", current.c_str())) {
    for (int index = 0; index < openui::app::presetCount(); index++) {
      const std::string label =
          formatInteger(index) + " · " + openui::app::presetTitle(index);
      const bool selected = index == preset_;
      if (ImGui::Selectable(label.c_str(), selected)) setPreset(index, true);
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine(0.0f, 12.0f);
  ImGui::TextDisabled("%s", openui::app::presetAt(preset_).subtitle);

  const std::string telemetry = telemetryText();
  const float telemetryWidth = ImGui::CalcTextSize(telemetry.c_str()).x;
  ImGui::SameLine();
  const float barRight = ImGui::GetWindowContentRegionMax().x;
  ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), barRight - telemetryWidth));
  ImGui::TextColored(stats_.parseErrors > 0 ? palette.danger : palette.textMuted, "%s",
                     telemetry.c_str());

  // ── Row 2: prompt, send, replay, speed, theme, inspector, API ──
  const float reserved = 762.0f;
  const float promptWidth =
      std::max(200.0f, std::min(560.0f, ImGui::GetContentRegionAvail().x - reserved));
  ImGui::SetNextItemWidth(promptWidth);
  const bool promptSubmitted =
      ImGui::InputTextWithHint("##prompt", "Ask anything — burns into native GPU UI", &prompt_,
                               ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine(0.0f, 8.0f);
  ImGui::BeginDisabled(streaming_ && networkStream_);
  if (ImGui::Button("Send", ImVec2(64.0f, 0.0f)) || promptSubmitted) sendPrompt();
  ImGui::EndDisabled();
  ImGui::SameLine(0.0f, 6.0f);
  ImGui::BeginDisabled(streaming_ && !networkStream_);
  if (ImGui::Button("Replay Stream", ImVec2(126.0f, 0.0f))) replayStream();
  ImGui::EndDisabled();
  ImGui::SameLine(0.0f, 12.0f);
  ImGui::SetNextItemWidth(112.0f);
  // No label inside the slider: the thumb would otherwise sit on top of the readout.
  if (ImGui::SliderFloat("##speed", &streamSpeed_, 0.0f, 3000.0f, "",
                         ImGuiSliderFlags_AlwaysClamp))
    setStreamSpeed(streamSpeed_);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Simulated streaming speed in characters per second.\n0 renders the preset instantly.");
  ImGui::SameLine(0.0f, 8.0f);
  drawBadge(formatInteger(static_cast<long long>(streamSpeed_)) + " c/s", palette.textMuted,
            palette.neutralSoft);
  ImGui::SameLine(0.0f, 10.0f);
  if (ImGui::Button(theme_ == imgui_ui::ThemeMode::Dark ? "Light" : "Dark", ImVec2(64.0f, 0.0f)))
    setTheme(theme_ == imgui_ui::ThemeMode::Dark ? imgui_ui::ThemeMode::Light
                                                 : imgui_ui::ThemeMode::Dark);
  ImGui::SameLine(0.0f, 6.0f);
  if (ImGui::Button(inspector_ ? "Hide Inspector" : "Inspector", ImVec2(124.0f, 0.0f)))
    inspector_ = !inspector_;
  ImGui::SameLine(0.0f, 6.0f);
  if (ImGui::Button("API Settings", ImVec2(104.0f, 0.0f))) apiPopupRequested_ = true;

  // ── Row 3: status + streaming progress ──
  ImGui::TextDisabled("%s", status_.c_str());
  if (streaming_) {
    const float progress = fullSource_.empty()
                               ? 0.0f
                               : static_cast<float>(streamCursor_) /
                                     static_cast<float>(fullSource_.size());
    ImGui::SameLine();
    ImGui::ProgressBar(streaming_ && networkStream_ ? std::min(progress, 0.98f) : progress,
                       ImVec2(180.0f, 6.0f), "");
    ImGui::SameLine(0.0f, 8.0f);
    ImGui::TextDisabled("%s", networkStream_ ? llmStateName(llm_.state()) : "simulated");
  } else if (!errorLines_.empty()) {
    ImGui::SameLine();
    ImGui::TextColored(palette.danger, "%s", errorLines_.front().c_str());
  }

  ImGui::EndChild();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

void StudioApp::drawSurface(const ImVec2& size) {
  const imgui_ui::Palette& palette = imgui_ui::tokens().color;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 18.0f));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, palette.canvas);
  ImGui::BeginChild("##surface", size, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
  if (source_.empty()) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::PushFont(imgui_ui::font(imgui_ui::TextRole::Large));
    const char* message = streaming_ ? "Waiting for the first tokens…" : "No program mounted";
    const ImVec2 messageSize = ImGui::CalcTextSize(message);
    ImGui::SetCursorScreenPos(
        ImVec2(origin.x + (width - messageSize.x) * 0.5f, origin.y + 120.0f));
    ImGui::TextColored(palette.textFaint, "%s", message);
    ImGui::PopFont();
  } else {
    renderer_.render();
    stats_.elements = renderer_.renderedElements();
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

void StudioApp::drawInspector(const ImVec2& size) {
  const imgui_ui::Palette& palette = imgui_ui::tokens().color;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 10.0f));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, palette.surface);
  ImGui::BeginChild("##inspector", size, ImGuiChildFlags_None);

  const float total = ImGui::GetContentRegionAvail().y - 8.0f;
  const float sourceHeight = std::max(140.0f, total * 0.42f);
  const float stateHeight = std::max(90.0f, total * 0.22f);
  const float logHeight = std::max(80.0f, total * 0.18f);
  const float errorHeight = std::max(70.0f, total - sourceHeight - stateHeight - logHeight - 66.0f);

  sectionLabel("OpenUI LANG SOURCE");
  ImGui::PushStyleColor(ImGuiCol_ChildBg, palette.codeBg);
  ImGui::BeginChild("##src", ImVec2(0, sourceHeight), ImGuiChildFlags_Borders);
  ImGui::PushFont(imgui_ui::font(imgui_ui::TextRole::Mono));
  ImGui::PushStyleColor(ImGuiCol_Text, palette.codeText);
  // A monospace cell has one advance width, so the wrap column count is exact. Leave room
  // for the vertical scrollbar that the source listing grows once it overflows.
  const float cellWidth = std::max(1.0f, ImGui::CalcTextSize("M").x);
  const float available =
      ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
  const int columns = std::max(
      16, static_cast<int>(std::floor(available / cellWidth)));
  for (const std::string& line :
       wrapSourceLines(source_.empty() ? std::string("(streaming…)") : source_, columns))
    ImGui::TextUnformatted(line.c_str());
  ImGui::PopStyleColor();
  ImGui::PopFont();
  ImGui::EndChild();
  ImGui::PopStyleColor();

  sectionLabel("$STATE (LIVE)");
  ImGui::PushStyleColor(ImGuiCol_ChildBg, palette.codeBg);
  ImGui::BeginChild("##state", ImVec2(0, stateHeight), ImGuiChildFlags_Borders);
  ImGui::PushFont(imgui_ui::font(imgui_ui::TextRole::Mono));
  ImGui::PushStyleColor(ImGuiCol_Text, palette.codeText);
  ImGui::PushTextWrapPos(0.0f);
  std::string stateJson =
      renderer_.hasRuntime()
          ? openui::jsonSerialize(renderer_.runtime().store().getSnapshot(), 2)
          : std::string("{}");
  ImGui::TextUnformatted(stateJson.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  ImGui::PopFont();
  ImGui::EndChild();
  ImGui::PopStyleColor();

  sectionLabel("EVENTS");
  ImGui::PushStyleColor(ImGuiCol_ChildBg, palette.surfaceSunk);
  ImGui::BeginChild("##events", ImVec2(0, logHeight), ImGuiChildFlags_Borders);
  if (log_.empty()) {
    ImGui::TextDisabled("No actions yet.");
  } else {
    for (const StudioLogEntry& entry : log_) {
      ImGui::PushFont(imgui_ui::font(imgui_ui::TextRole::Small));
      ImGui::TextColored(palette.textFaint, "%6.1fs", entry.at);
      ImGui::SameLine();
      ImGui::TextColored(palette.accent, "%s", entry.kind.c_str());
      ImGui::SameLine();
      ImGui::TextUnformatted(entry.detail.c_str());
      ImGui::PopFont();
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();

  sectionLabel("PARSE / RUNTIME ERRORS");
  ImGui::PushStyleColor(ImGuiCol_ChildBg, errorLines_.empty() ? palette.surfaceSunk : palette.dangerSoft);
  ImGui::BeginChild("##errors", ImVec2(0, errorHeight), ImGuiChildFlags_Borders);
  if (errorLines_.empty()) {
    ImGui::TextColored(palette.success, "0 errors · 0 unresolved components");
  } else {
    for (const std::string& line : errorLines_) {
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextColored(palette.danger, "%s", line.c_str());
      ImGui::PopTextWrapPos();
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();

  ImGui::EndChild();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

void StudioApp::drawApiSettings() {
  if (apiPopupRequested_) {
    LlmConfig config = llm_.config();
    editEndpoint_ = config.endpoint;
    editModel_ = config.model;
    editKey_ = config.apiKey;
    editTemperature_ = static_cast<float>(config.temperature);
    editMaxTokens_ = config.maxTokens;
    ImGui::OpenPopup("API Settings");
    apiPopupRequested_ = false;
    showApiPopup_ = true;
  }
  if (!showApiPopup_) return;

  ImGui::SetNextWindowSize(ImVec2(560.0f, 0.0f), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal("API Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    showApiPopup_ = false;
    return;
  }

  ImGui::TextDisabled(
      "Any OpenAI-compatible /chat/completions endpoint with stream: true.");
  ImGui::Spacing();
  ImGui::SetNextItemWidth(520.0f);
  ImGui::InputText("Endpoint", &editEndpoint_);
  ImGui::SetNextItemWidth(520.0f);
  ImGui::InputText("Model", &editModel_);
  ImGui::SetNextItemWidth(520.0f);
  ImGui::InputText("API key", &editKey_, ImGuiInputTextFlags_Password);
  ImGui::TextDisabled("Read from NEBIUS_API_KEY or OPENUI_API_KEY at launch. Never compiled in.");
  ImGui::Spacing();
  ImGui::SetNextItemWidth(220.0f);
  ImGui::SliderFloat("Temperature", &editTemperature_, 0.0f, 1.2f, "%.2f");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(140.0f);
  ImGui::InputInt("Max tokens", &editMaxTokens_);
  editMaxTokens_ = std::max(256, std::min(editMaxTokens_, 32768));
  ImGui::Spacing();
  ImGui::TextDisabled("System prompt: %s characters generated from standardLibrary().",
                      formatInteger(static_cast<long long>(systemPrompt_.size())).c_str());
  ImGui::TextDisabled("Status: %s%s%s", llmStateName(llm_.state()),
                      llm_.error().empty() ? "" : " · ", llm_.error().c_str());
  ImGui::Spacing();
  if (ImGui::Button("Save", ImVec2(110.0f, 0.0f))) {
    LlmConfig config;
    config.endpoint = editEndpoint_.empty() ? std::string("https://api.tokenfactory.nebius.com/v1")
                                            : editEndpoint_;
    config.model = editModel_.empty() ? std::string("deepseek-ai/DeepSeek-V4.1-Flash-1017")
                                      : editModel_;
    config.apiKey = editKey_;
    config.temperature = editTemperature_;
    config.maxTokens = editMaxTokens_;
    llm_.setConfig(config);
    logEvent("settings", "endpoint " + config.endpoint + " · model " + config.model);
    status_ = "API settings saved";
    showApiPopup_ = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Use env key", ImVec2(120.0f, 0.0f))) {
    const std::string key = LlmClient::environmentApiKey();
    editKey_ = key;
    status_ = key.empty() ? "No NEBIUS_API_KEY or OPENUI_API_KEY in the environment"
                          : "Loaded the environment API key";
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
    showApiPopup_ = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void StudioApp::draw() {
  const imgui_ui::Palette& palette = imgui_ui::tokens().color;
  const ImGuiViewport* viewport = ImGui::GetMainViewport();

  ImGui::SetNextWindowPos(viewport->WorkPos);
  ImGui::SetNextWindowSize(viewport->WorkSize);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, palette.canvas);
  const ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
      ImGuiWindowFlags_NoNavFocus;
  ImGui::Begin("##openui-studio", nullptr, flags);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();

  drawCommandBar();

  const ImVec2 available = ImGui::GetContentRegionAvail();
  const float inspectorWidth =
      inspector_ ? std::min(kInspectorWidth, std::max(320.0f, available.x * 0.34f)) : 0.0f;
  const float gap = 8.0f;
  const ImVec2 surfaceSize(inspector_ ? available.x - inspectorWidth - gap : available.x,
                           available.y);
  drawSurface(surfaceSize);
  if (inspector_) {
    ImGui::SameLine(0.0f, gap);
    drawInspector(ImVec2(inspectorWidth, available.y));
  }

  ImGui::End();
  drawApiSettings();
}

} // namespace openui::app
