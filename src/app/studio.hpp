// openui_imgui_app — studio.hpp
// The Interactive Studio: a command bar (prompt, presets, streaming speed, theme,
// inspector, API settings, live telemetry), the scrolling OpenUI surface, and the
// inspector drawer with the generated source, live `$state`, the action log and errors.
#pragma once

#include <imgui.h>

#include <chrono>
#include <deque>
#include <string>
#include <vector>

#include "llm_client.hpp"
#include "openui_imgui/renderer.hpp"
#include "openui_imgui/theme.hpp"
#include "openui_lang/value.hpp"

namespace openui::app {

struct StudioLogEntry {
  double at = 0.0;
  std::string kind;
  std::string detail;
};

struct StudioStats {
  int vertices = 0;
  int elements = 0;
  int parseErrors = 0;
  int unresolved = 0;
  double parseMilliseconds = 0.0;
};

class StudioApp {
public:
  StudioApp();
  ~StudioApp();

  StudioApp(const StudioApp&) = delete;
  StudioApp& operator=(const StudioApp&) = delete;

  // Loads the selected preset into the renderer. Call after ImGui.CreateContext().
  void init();

  // One full frame: command bar, surface, inspector drawer. Uses the whole viewport.
  void draw();
  // Advances simulated or network streaming by `deltaSeconds`.
  void tick(float deltaSeconds);
  // Records the vertex count of the frame the host just rendered.
  void reportFrame(int vertices);

  // ── Configuration ─────────────────────────────────────────────────────────
  // `stream` = false renders the preset fully (used by --screenshot).
  void setPreset(int index, bool stream);
  int presetIndex() const { return preset_; }
  void setTheme(imgui_ui::ThemeMode mode);
  imgui_ui::ThemeMode theme() const { return theme_; }
  void setInspectorOpen(bool open) { inspector_ = open; }
  bool inspectorOpen() const { return inspector_; }
  void setStreamSpeed(float charsPerSecond);
  float streamSpeed() const { return streamSpeed_; }
  // Starts a simulated token-by-token replay of the current preset.
  void replayStream();
  // Ends any in-flight stream and parses the full text.
  void finishStream();
  bool streaming() const { return streaming_; }

  // ── Model access ──────────────────────────────────────────────────────────
  // Sends the prompt box to the configured endpoint (streaming).
  void sendPrompt();
  void cancelRequest();
  LlmClient& llm() { return llm_; }
  std::string systemPrompt() const { return systemPrompt_; }

  // ── Readouts ──────────────────────────────────────────────────────────────
  const StudioStats& stats() const { return stats_; }
  const std::string& source() const { return source_; }
  const std::string& completeSource() const { return fullSource_; }
  const std::string& status() const { return status_; }
  const std::deque<StudioLogEntry>& log() const { return log_; }
  int presetCount() const;

private:
  void loadPreset(int index, bool stream);
  void mountCurrent(bool streaming);
  void logEvent(const std::string& kind, const std::string& detail);
  void stepSimulatedStream(float deltaSeconds);
  void stepNetworkStream();
  void drawCommandBar();
  void drawSurface(const ImVec2& size);
  void drawInspector(const ImVec2& size);
  void drawApiSettings();
  void drawBadge(const std::string& text, const ImVec4& fg, const ImVec4& bg);
  std::string telemetryText() const;
  void refreshErrors();

  imgui_ui::ImGuiRenderer renderer_;
  imgui_ui::ThemeMode theme_ = imgui_ui::ThemeMode::Dark;

  std::string fullSource_; // the complete program (preset or finished model answer)
  std::string source_;     // what is parsed this frame (may be a prefix)
  std::string status_ = "Ready";
  std::string prompt_;
  std::string systemPrompt_;

  int preset_ = 0;
  int loggedPreset_ = -1; // last preset that produced a log entry
  bool inspector_ = true;
  bool streaming_ = false;
  bool networkStream_ = false;
  bool apiPopupRequested_ = false;
  bool showApiPopup_ = false;
  float streamSpeed_ = 900.0f; // chars per second; 0 renders instantly
  size_t streamCursor_ = 0;
  double streamClock_ = 0.0;

  // API settings drafts (edited inside the modal, applied on Save).
  std::string editEndpoint_;
  std::string editModel_;
  std::string editKey_;
  float editTemperature_ = 0.2f;
  int editMaxTokens_ = 4096;

  StudioStats stats_;
  std::deque<StudioLogEntry> log_;
  std::vector<std::string> errorLines_;
  LlmClient llm_;
};

} // namespace openui::app
