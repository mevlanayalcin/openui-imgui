// openui_imgui_app — llm_client.cpp
// Native: libcurl POSTs an OpenAI-compatible streaming chat completion and parses the
// SSE deltas on a background thread. Web: an EM_JS bridge calls a host-provided
// `window.openuiStreamRequest`, with no libcurl dependency at all.
#include "llm_client.hpp"

#include <cstdlib>
#include <exception>
#include <utility>

#include "openui_lang/value.hpp"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include <curl/curl.h>
#endif

namespace openui::app {

#ifdef __EMSCRIPTEN__
// Defined next to the EM_JS bridge further down; declared here so available() sees it.
static bool webHookAvailable();
#endif

namespace {

std::string trimmedEndpoint(const std::string& endpoint) {
  std::string value = endpoint;
  while (!value.empty() && (value.back() == '/' || value.back() == ' ')) value.pop_back();
  if (value.size() >= 17 && value.compare(value.size() - 17, 17, "/chat/completions") == 0)
    return value;
  return value + "/chat/completions";
}

std::string buildRequestBody(const LlmConfig& config, const std::string& systemPrompt,
                            const std::string& userPrompt) {
  openui::Value messages = openui::Value::array({
      openui::Value::object({{"role", openui::Value::string("system")},
                             {"content", openui::Value::string(systemPrompt)}}),
      openui::Value::object({{"role", openui::Value::string("user")},
                             {"content", openui::Value::string(userPrompt)}}),
  });
  openui::Value body = openui::Value::object({
      {"model", openui::Value::string(config.model)},
      {"stream", openui::Value::boolean(true)},
      {"temperature", openui::Value::number(config.temperature)},
      {"max_tokens", openui::Value::number(static_cast<double>(config.maxTokens))},
      {"messages", messages},
  });
  return openui::jsonSerialize(body);
}

#ifndef __EMSCRIPTEN__
// Extracts the text delta from one SSE `data:` payload. The web build parses the SSE
// stream in JavaScript, so only the native libcurl pump needs this.
std::string deltaFromEvent(const std::string& payload, bool& done, std::string& error) {
  if (payload == "[DONE]") {
    done = true;
    return std::string();
  }
  openui::Value event;
  try {
    event = openui::jsonParse(payload);
  } catch (const std::exception&) {
    return std::string();
  }
  if (event.tag() != openui::Value::Tag::Object) return std::string();
  if (const openui::Value* err = event.find("error"); err && !err->isNull()) {
    const openui::Value message = err->get("message");
    error = message.isNull() ? openui::jsonSerialize(*err) : openui::jsToString(message);
    done = true;
    return std::string();
  }
  const openui::Value choices = event.get("choices");
  if (choices.tag() != openui::Value::Tag::Array || choices.asArray().empty())
    return std::string();
  const openui::Value& choice = choices.asArray().front();
  if (choice.tag() != openui::Value::Tag::Object) return std::string();
  const openui::Value delta = choice.get("delta");
  if (delta.tag() == openui::Value::Tag::Object) {
    const openui::Value content = delta.get("content");
    if (content.tag() == openui::Value::Tag::String) return content.asString();
    return std::string();
  }
  const openui::Value text = choice.get("text");
  if (text.tag() == openui::Value::Tag::String) return text.asString();
  return std::string();
}
#endif // !__EMSCRIPTEN__

} // namespace

const char* llmStateName(LlmState state) {
  switch (state) {
    case LlmState::Idle: return "idle";
    case LlmState::Connecting: return "connecting";
    case LlmState::Streaming: return "streaming";
    case LlmState::Done: return "done";
    case LlmState::Error: return "error";
  }
  return "idle";
}

LlmClient::LlmClient() {
  config_.apiKey = environmentApiKey();
  systemPrompt_ = "You are an OpenUI Lang 1.0 generator.";
}

LlmClient::~LlmClient() {
  cancelRequested_ = true;
  joinWorker();
}

void LlmClient::setConfig(const LlmConfig& config) {
  std::lock_guard<std::mutex> lock(mutex_);
  config_ = config;
}

LlmConfig LlmClient::config() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return config_;
}

void LlmClient::setSystemPrompt(std::string prompt) {
  std::lock_guard<std::mutex> lock(mutex_);
  systemPrompt_ = std::move(prompt);
}

std::string LlmClient::systemPrompt() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return systemPrompt_;
}

std::string LlmClient::environmentApiKey() {
  for (const char* name : {"NEBIUS_API_KEY", "OPENUI_API_KEY"}) {
    const char* value = std::getenv(name);
    if (value != nullptr && value[0] != '\0') return std::string(value);
  }
  return std::string();
}

bool LlmClient::available() const {
#ifdef __EMSCRIPTEN__
  return webHookAvailable();
#else
  return true;
#endif
}

bool LlmClient::begin(const std::string& userPrompt) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (inFlight_) return false;
    if (userPrompt.empty()) {
      state_ = LlmState::Error;
      error_ = "An empty prompt cannot be streamed.";
      return false;
    }
    if (config_.apiKey.empty()) {
      state_ = LlmState::Error;
      error_ =
          "No API key. Set NEBIUS_API_KEY or OPENUI_API_KEY, or paste one in API Settings.";
      return false;
    }
    pending_.clear();
    error_.clear();
    state_ = LlmState::Connecting;
    inFlight_ = true;
    cancelRequested_ = false;
  }
  joinWorker();

  const std::string prompt = userPrompt;
#ifdef __EMSCRIPTEN__
  // The JS hook starts the fetch synchronously and feeds chunks back through
  // openuiLlmChunk(), so no wasm worker thread (and no libcurl) is needed.
  runWeb(prompt);
#else
  worker_ = std::thread([this, prompt]() { runNative(prompt); });
#endif
  return true;
}

void LlmClient::cancel() {
  cancelRequested_ = true;
  joinWorker();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    inFlight_ = false;
    if (state_ == LlmState::Connecting || state_ == LlmState::Streaming)
      state_ = LlmState::Idle;
  }
}

void LlmClient::joinWorker() {
  if (worker_.joinable()) worker_.join();
  std::lock_guard<std::mutex> lock(mutex_);
  inFlight_ = false;
}

size_t LlmClient::drain(std::string& out) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (pending_.empty()) return 0;
  out += pending_;
  const size_t moved = pending_.size();
  pending_.clear();
  return moved;
}

LlmState LlmClient::state() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return state_;
}

std::string LlmClient::error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return error_;
}

bool LlmClient::cancelRequested() const { return cancelRequested_.load(); }

bool LlmClient::busy() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return inFlight_;
}

void LlmClient::pushChunk(const std::string& text) {
  if (text.empty()) return;
  std::lock_guard<std::mutex> lock(mutex_);
  pending_ += text;
  state_ = LlmState::Streaming;
}

void LlmClient::pushCompletion(LlmState terminal, const std::string& message) {
  std::lock_guard<std::mutex> lock(mutex_);
  state_ = terminal;
  if (!message.empty()) error_ = message;
  inFlight_ = false;
}

#ifndef __EMSCRIPTEN__

namespace {

struct StreamPump {
  LlmClient* client = nullptr;
  std::string lineBuffer;
  std::string errorBody;
  bool sawDone = false;
};

void consumeLine(StreamPump& pump, const std::string& line) {
  if (line.rfind("data:", 0) != 0) {
    // A non-SSE body (typically the endpoint's JSON error) is kept for the message.
    if (!line.empty() && pump.errorBody.size() < 2048) pump.errorBody += line;
    return;
  }
  std::string payload = line.substr(5);
  while (!payload.empty() && payload.front() == ' ') payload.erase(payload.begin());
  if (payload.empty()) return;
  bool done = false;
  std::string error;
  const std::string text = deltaFromEvent(payload, done, error);
  if (!text.empty()) pump.client->pushChunk(text);
  if (!error.empty()) pump.client->pushCompletion(LlmState::Error, error);
  if (done) pump.sawDone = true;
}

size_t writeCallback(char* data, size_t size, size_t count, void* userdata) {
  StreamPump& pump = *static_cast<StreamPump*>(userdata);
  const size_t bytes = size * count;
  if (pump.client == nullptr) return bytes;
  // A non-2xx response is plain JSON; keep it for the error message.
  pump.lineBuffer.append(data, bytes);
  size_t newline = pump.lineBuffer.find('\n');
  while (newline != std::string::npos) {
    consumeLine(pump, pump.lineBuffer.substr(0, newline));
    pump.lineBuffer.erase(0, newline + 1);
    newline = pump.lineBuffer.find('\n');
  }
  return bytes;
}

int progressCallback(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
  auto* client = static_cast<LlmClient*>(userdata);
  return client->cancelRequested() ? 1 : 0;
}

} // namespace

void LlmClient::runNative(const std::string& userPrompt) {
  static std::once_flag curlInit;
  std::call_once(curlInit, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });

  LlmConfig config;
  std::string systemPrompt;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    config = config_;
    systemPrompt = systemPrompt_;
  }

  CURL* curl = curl_easy_init();
  if (curl == nullptr) {
    pushCompletion(LlmState::Error, "libcurl failed to initialise.");
    return;
  }

  const std::string url = trimmedEndpoint(config.endpoint);
  const std::string body = buildRequestBody(config, systemPrompt, userPrompt);

  curl_slist* headers = nullptr;
  headers = curl_slist_append(headers, "Content-Type: application/json");
  headers = curl_slist_append(headers, "Accept: text/event-stream");
  const std::string authorization = "Authorization: Bearer " + config.apiKey;
  headers = curl_slist_append(headers, authorization.c_str());

  StreamPump pump;
  pump.client = this;

  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_POST, 1L);
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
  curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &pump);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
  curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressCallback);
  curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
  curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(curl, CURLOPT_USERAGENT, "openui-imgui-app/0.1");

  const CURLcode result = curl_easy_perform(curl);
  long httpStatus = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpStatus);
  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);

  if (cancelRequested_.load()) {
    pushCompletion(LlmState::Idle, std::string());
    return;
  }
  if (result != CURLE_OK) {
    pushCompletion(LlmState::Error,
                   std::string("Request failed: ") + curl_easy_strerror(result));
    return;
  }
  if (httpStatus < 200 || httpStatus >= 300) {
    std::string message = "Endpoint returned HTTP " + std::to_string(httpStatus) + ".";
    if (!pump.errorBody.empty()) message += " " + pump.errorBody.substr(0, 240);
    pushCompletion(LlmState::Error, message);
    return;
  }
  pushCompletion(LlmState::Done, std::string());
}

#else // __EMSCRIPTEN__

namespace {
LlmClient* gActiveClient = nullptr;
}

extern "C" {

EMSCRIPTEN_KEEPALIVE void openuiLlmChunk(const char* text) {
  if (gActiveClient != nullptr && text != nullptr) gActiveClient->pushChunk(text);
}

EMSCRIPTEN_KEEPALIVE void openuiLlmDone(const char* error) {
  if (gActiveClient == nullptr) return;
  if (error != nullptr && error[0] != '\0')
    gActiveClient->pushCompletion(LlmState::Error, error);
  else
    gActiveClient->pushCompletion(LlmState::Done, std::string());
}

} // extern "C"

EM_JS(int, openui_js_llm_available, (), {
  return (typeof window !== 'undefined' && typeof window.openuiStreamRequest === 'function') ? 1 : 0;
});

static bool webHookAvailable() { return openui_js_llm_available() != 0; }

EM_JS(int, openui_js_llm_start,
      (const char* url, const char* key, const char* model, const char* body), {
        if (typeof window === 'undefined' || typeof window.openuiStreamRequest !== 'function')
          return 0;
        try {
          window.openuiStreamRequest(UTF8ToString(url), UTF8ToString(key), UTF8ToString(model),
                                     UTF8ToString(body));
          return 1;
        } catch (e) {
          return 0;
        }
      });

void LlmClient::runWeb(const std::string& userPrompt) {
  LlmConfig config;
  std::string systemPrompt;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    config = config_;
    systemPrompt = systemPrompt_;
  }
  gActiveClient = this;
  const std::string url = trimmedEndpoint(config.endpoint);
  const std::string body = buildRequestBody(config, systemPrompt, userPrompt);
  if (openui_js_llm_start(url.c_str(), config.apiKey.c_str(), config.model.c_str(), body.c_str()) ==
      0) {
    pushCompletion(LlmState::Error,
                   "Web streaming hook missing: define window.openuiStreamRequest, or use the "
                   "native build.");
  }
}

#endif

} // namespace openui::app
