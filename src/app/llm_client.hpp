// openui_imgui_app — llm_client.hpp
// Asynchronous SSE streaming client for any OpenAI-compatible `/chat/completions`
// endpoint. The worker thread only pushes text into a mutex-guarded queue; the UI thread
// drains it once per frame, so ImGui is never touched off-thread.
#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace openui::app {

// Connection settings. The API key is never compiled in: it comes from the environment
// (NEBIUS_API_KEY or OPENUI_API_KEY) or from the editable field in the Settings dialog.
struct LlmConfig {
  std::string endpoint = "https://api.tokenfactory.nebius.com/v1";
  std::string model = "deepseek-ai/DeepSeek-V4.1-Flash-1017";
  std::string apiKey;
  double temperature = 0.2;
  int maxTokens = 4096;
};

enum class LlmState { Idle, Connecting, Streaming, Done, Error };

const char* llmStateName(LlmState state);

class LlmClient {
public:
  LlmClient();
  ~LlmClient();

  LlmClient(const LlmClient&) = delete;
  LlmClient& operator=(const LlmClient&) = delete;

  // Copies the config; takes effect on the next begin().
  void setConfig(const LlmConfig& config);
  LlmConfig config() const;
  // Seeds the system message from generateSystemPrompt(standardLibrary()).
  void setSystemPrompt(std::string prompt);
  std::string systemPrompt() const;

  // Starts a streaming completion for `userPrompt`. Returns false when a request is
  // already in flight.
  bool begin(const std::string& userPrompt);
  // Requests cancellation and joins the worker thread.
  void cancel();

  // Moves the bytes received since the last call into `out` (UI thread only).
  size_t drain(std::string& out);

  LlmState state() const;
  std::string error() const;
  bool busy() const;
  // False only on builds without libcurl and without a host JS hook.
  bool available() const;
  // True once cancel() (or the destructor) asked the worker to stop.
  bool cancelRequested() const;
  static std::string environmentApiKey();

  // Used by the Emscripten JS bridge (and by tests) to feed text from outside.
  void pushChunk(const std::string& text);
  void pushCompletion(LlmState terminal, const std::string& message = std::string());

private:
  void joinWorker();
  void runNative(const std::string& userPrompt);
  void runWeb(const std::string& userPrompt);

  mutable std::mutex mutex_;
  LlmConfig config_;
  std::string systemPrompt_;
  std::string pending_;
  std::string error_;
  LlmState state_ = LlmState::Idle;
  std::thread worker_;
  std::atomic<bool> cancelRequested_{false};
  bool inFlight_ = false;
};

} // namespace openui::app
