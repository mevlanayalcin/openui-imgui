// openui_imgui_app — main.cpp
// Native (GLFW + OpenGL 3.2 core) and Emscripten (WebGL2) entry point for the
// Interactive Studio, plus the headless `--screenshot` verification mode.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>

#include "app/demos.hpp"
#include "app/png_writer.hpp"
#include "app/studio.hpp"
#include "openui_imgui/theme.hpp"

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <GLFW/glfw3.h>
#define GLSL_VERSION "#version 300 es"
#else
#include <GLFW/glfw3.h>
#if defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif
#define GLSL_VERSION "#version 150"
#endif

namespace {

struct Options {
  bool screenshot = false;
  bool help = false;
  int preset = 0;
  std::string output = "screenshot.png";
  openui::imgui_ui::ThemeMode theme = openui::imgui_ui::ThemeMode::Dark;
  bool inspector = false;
  int width = 1440;
  int height = 900;
};

void printUsage() {
  std::printf(
      "OpenUI Studio — native OpenUI Lang renderer\n"
      "\n"
      "Usage:\n"
      "  openui_imgui_app [--preset N] [--theme dark|light] [--inspector]\n"
      "  openui_imgui_app --screenshot <preset> <output.png> [--theme dark|light] [--inspector]\n"
      "\n"
      "Options:\n"
      "  --preset N            preset to open interactively (0..5)\n"
      "  --screenshot P PATH   render preset P headless at 1440x900 and write PATH\n"
      "  --theme dark|light    colour theme (default dark)\n"
      "  --inspector           open the inspector drawer (screenshot mode default off)\n"
      "  --no-inspector        close the inspector drawer\n"
      "  --help                show this message\n"
      "\n"
      "Presets:\n");
  for (int index = 0; index < openui::app::presetCount(); index++) {
    const openui::app::DemoPreset& preset = openui::app::presetAt(index);
    std::printf("  %d  %-22s %s\n", index, preset.id, preset.title);
  }
}

bool parseOptions(int argc, char** argv, Options& options) {
  for (int i = 1; i < argc; i++) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      options.help = true;
      return true;
    }
    if (arg == "--screenshot") {
      if (i + 2 >= argc) {
        std::fprintf(stderr, "--screenshot needs <preset> <output.png>\n");
        return false;
      }
      options.screenshot = true;
      options.preset = std::atoi(argv[++i]);
      options.output = argv[++i];
      continue;
    }
    if (arg == "--preset") {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "--preset needs a number\n");
        return false;
      }
      options.preset = std::atoi(argv[++i]);
      continue;
    }
    if (arg == "--theme") {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "--theme needs dark or light\n");
        return false;
      }
      const std::string value = argv[++i];
      if (value != "dark" && value != "light") {
        std::fprintf(stderr, "--theme accepts dark or light, got %s\n", value.c_str());
        return false;
      }
      options.theme = value == "light" ? openui::imgui_ui::ThemeMode::Light
                                       : openui::imgui_ui::ThemeMode::Dark;
      continue;
    }
    if (arg == "--inspector") {
      options.inspector = true;
      continue;
    }
    if (arg == "--no-inspector") {
      options.inspector = false;
      continue;
    }
    std::fprintf(stderr, "unknown argument: %s\n", arg.c_str());
    return false;
  }
  if (options.preset < 0 || options.preset >= openui::app::presetCount()) {
    std::fprintf(stderr, "preset %d is out of range (0..%d)\n", options.preset,
                 openui::app::presetCount() - 1);
    return false;
  }
  return true;
}

void glfwErrorCallback(int code, const char* description) {
  std::fprintf(stderr, "GLFW error %d: %s\n", code, description);
}

bool createWindow(GLFWwindow** outWindow, int width, int height, bool visible) {
  glfwSetErrorCallback(glfwErrorCallback);
  if (glfwInit() == GLFW_FALSE) {
    std::fprintf(stderr, "glfwInit failed\n");
    return false;
  }
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
#ifdef __EMSCRIPTEN__
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#else
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if defined(__APPLE__)
  glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
#endif
  glfwWindowHint(GLFW_VISIBLE, visible ? GLFW_TRUE : GLFW_FALSE);
  glfwWindowHint(GLFW_DOUBLEBUFFER, GLFW_TRUE);
  GLFWwindow* window = glfwCreateWindow(width, height, "OpenUI Studio", nullptr, nullptr);
  if (window == nullptr) {
    std::fprintf(stderr, "glfwCreateWindow failed (OpenGL context unavailable)\n");
    glfwTerminate();
    return false;
  }
  glfwMakeContextCurrent(window);
  glfwSwapInterval(1);
  *outWindow = window;
  return true;
}

// Creates the ImGui + ImPlot contexts, loads the TTF ladder and installs the theme.
void createImGuiContexts(openui::imgui_ui::ThemeMode theme) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

  openui::imgui_ui::loadFonts(16.5f);
  if (ImFont* body = openui::imgui_ui::font(openui::imgui_ui::TextRole::Body)) io.FontDefault = body;
  openui::imgui_ui::applyTheme(theme);
}

#ifndef __EMSCRIPTEN__

// Framebuffer readback and teardown are only used by the native run modes: the web
// build renders interactively through emscripten_set_main_loop_arg.
void destroyImGuiContexts() {
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
}

struct FrameReadback {
  int width = 0;
  int height = 0;
  std::vector<unsigned char> pixels;
  double meanLuma = 0.0;
  double stdDeviation = 0.0;
  long long nonBlack = 0;
};

void measureFrame(FrameReadback& frame) {
  if (frame.pixels.empty()) return;
  const size_t count = frame.pixels.size() / 4;
  double sum = 0.0;
  double sumSquares = 0.0;
  long long nonBlack = 0;
  for (size_t i = 0; i < count; i++) {
    const unsigned char* pixel = frame.pixels.data() + i * 4;
    const double luma = 0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2];
    sum += luma;
    sumSquares += luma * luma;
    if (pixel[0] > 8 || pixel[1] > 8 || pixel[2] > 8) nonBlack++;
  }
  frame.meanLuma = sum / static_cast<double>(count);
  const double variance = sumSquares / static_cast<double>(count) - frame.meanLuma * frame.meanLuma;
  frame.stdDeviation = variance > 0.0 ? std::sqrt(variance) : 0.0;
  frame.nonBlack = nonBlack;
}

int runScreenshot(const Options& options) {
  GLFWwindow* window = nullptr;
  if (!createWindow(&window, options.width, options.height, /*visible=*/false)) return 1;
  createImGuiContexts(options.theme);
  if (!ImGui_ImplGlfw_InitForOpenGL(window, true)) {
    std::fprintf(stderr, "ImGui_ImplGlfw_InitForOpenGL failed\n");
    return 1;
  }
  if (!ImGui_ImplOpenGL3_Init(GLSL_VERSION)) {
    std::fprintf(stderr, "ImGui_ImplOpenGL3_Init failed\n");
    return 1;
  }
  glfwSwapInterval(0);

  int framebufferWidth = 0;
  int framebufferHeight = 0;
  glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
  if (framebufferWidth <= 0 || framebufferHeight <= 0) {
    std::fprintf(stderr, "framebuffer is %dx%d\n", framebufferWidth, framebufferHeight);
    return 1;
  }

  openui::app::StudioApp studio;
  studio.setTheme(options.theme);
  studio.setInspectorOpen(options.inspector);
  studio.init();
  studio.setPreset(options.preset, /*stream=*/false);

  const ImVec4 canvas = openui::imgui_ui::tokens().color.canvas;
  constexpr int kFrames = 15;
  for (int frameIndex = 0; frameIndex < kFrames; frameIndex++) {
    glfwPollEvents();
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    studio.tick(1.0f / 60.0f);
    studio.draw();
    ImGui::Render();
    studio.reportFrame(ImGui::GetDrawData() ? ImGui::GetDrawData()->TotalVtxCount : 0);

    glViewport(0, 0, framebufferWidth, framebufferHeight);
    glClearColor(canvas.x * canvas.w, canvas.y * canvas.w, canvas.z * canvas.w, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (frameIndex + 1 < kFrames) glfwSwapBuffers(window);
  }
  glFinish();

  FrameReadback frame;
  frame.width = framebufferWidth;
  frame.height = framebufferHeight;
  frame.pixels.resize(static_cast<size_t>(framebufferWidth) *
                      static_cast<size_t>(framebufferHeight) * 4u);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, framebufferWidth, framebufferHeight, GL_RGBA, GL_UNSIGNED_BYTE,
               frame.pixels.data());
  measureFrame(frame);

  if (framebufferWidth != options.width || framebufferHeight != options.height) {
    std::fprintf(stderr, "expected %dx%d framebuffer, got %dx%d\n", options.width,
                 options.height, framebufferWidth, framebufferHeight);
    return 1;
  }
  const bool written = openui::app::writePngRgbaFlipped(options.output, frame.width,
                                                         frame.height, frame.pixels);
  if (!written) {
    std::fprintf(stderr, "failed to write %s\n", options.output.c_str());
    return 1;
  }

  const openui::app::StudioStats& stats = studio.stats();
  std::printf(
      "SCREENSHOT OK preset=%d id=%s verts=%d parse_errors=%d unresolved=%d size=%dx%d "
      "duration_ms=%.2f mean_luma=%.1f stddev=%.2f non_black=%lld\n",
      options.preset, openui::app::presetAt(options.preset).id, stats.vertices,
      stats.parseErrors, stats.unresolved, frame.width, frame.height, stats.parseMilliseconds,
      frame.meanLuma, frame.stdDeviation, frame.nonBlack);
  std::printf("saved %s\n", options.output.c_str());

  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  destroyImGuiContexts();
  glfwDestroyWindow(window);
  glfwTerminate();

  if (stats.parseErrors > 0 || stats.unresolved > 0) return 2;
  if (frame.stdDeviation < 2.0) {
    std::fprintf(stderr, "frame looks empty (stddev %.2f)\n", frame.stdDeviation);
    return 3;
  }
  return 0;
}

int runInteractive(const Options& options) {
  GLFWwindow* window = nullptr;
  if (!createWindow(&window, options.width, options.height, /*visible=*/true)) return 1;
  createImGuiContexts(options.theme);
  if (!ImGui_ImplGlfw_InitForOpenGL(window, true)) return 1;
  if (!ImGui_ImplOpenGL3_Init(GLSL_VERSION)) return 1;

  openui::app::StudioApp studio;
  studio.setTheme(options.theme);
  studio.setInspectorOpen(true);
  studio.init();
  studio.setPreset(options.preset, /*stream=*/true);

  double previousTime = glfwGetTime();
  while (glfwWindowShouldClose(window) == 0) {
    glfwPollEvents();
    const double now = glfwGetTime();
    const float delta = static_cast<float>(now - previousTime);
    previousTime = now;

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    studio.tick(delta);
    studio.draw();
    ImGui::Render();
    studio.reportFrame(ImGui::GetDrawData() ? ImGui::GetDrawData()->TotalVtxCount : 0);

    int displayWidth = 0;
    int displayHeight = 0;
    glfwGetFramebufferSize(window, &displayWidth, &displayHeight);
    const ImVec4 canvas = openui::imgui_ui::tokens().color.canvas;
    glViewport(0, 0, displayWidth, displayHeight);
    glClearColor(canvas.x * canvas.w, canvas.y * canvas.w, canvas.z * canvas.w, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(window);
  }

  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  destroyImGuiContexts();
  glfwDestroyWindow(window);
  glfwTerminate();
  return 0;
}

#else // __EMSCRIPTEN__

struct WebState {
  openui::app::StudioApp* studio = nullptr;
  GLFWwindow* window = nullptr;
};

void webFrame(void* userData) {
  auto* state = static_cast<WebState*>(userData);
  glfwPollEvents();
  ImGui_ImplOpenGL3_NewFrame();
  ImGui_ImplGlfw_NewFrame();
  ImGui::NewFrame();
  state->studio->tick(1.0f / 60.0f);
  state->studio->draw();
  ImGui::Render();
  state->studio->reportFrame(ImGui::GetDrawData() ? ImGui::GetDrawData()->TotalVtxCount : 0);

  int displayWidth = 0;
  int displayHeight = 0;
  glfwGetFramebufferSize(state->window, &displayWidth, &displayHeight);
  const ImVec4 canvas = openui::imgui_ui::tokens().color.canvas;
  glViewport(0, 0, displayWidth, displayHeight);
  glClearColor(canvas.x * canvas.w, canvas.y * canvas.w, canvas.z * canvas.w, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
  glfwSwapBuffers(state->window);
}

int runEmscripten(const Options& options) {
  GLFWwindow* window = nullptr;
  if (!createWindow(&window, options.width, options.height, /*visible=*/true)) return 1;
  createImGuiContexts(options.theme);
  if (!ImGui_ImplGlfw_InitForOpenGL(window, true)) return 1;
  if (!ImGui_ImplOpenGL3_Init(GLSL_VERSION)) return 1;

  static openui::app::StudioApp studio;
  studio.setTheme(options.theme);
  studio.setInspectorOpen(true);
  studio.init();
  studio.setPreset(options.preset, /*stream=*/true);

  static WebState state;
  state.studio = &studio;
  state.window = window;
  emscripten_set_main_loop_arg(webFrame, &state, 0, 1);
  return 0;
}

#endif

} // namespace

int main(int argc, char** argv) {
  Options options;
  if (!parseOptions(argc, argv, options)) {
    printUsage();
    return 1;
  }
  if (options.help) {
    printUsage();
    return 0;
  }

#ifdef __EMSCRIPTEN__
  if (options.screenshot) {
    std::fprintf(stderr, "--screenshot is native-only; the web build renders interactively.\n");
    return 1;
  }
  return runEmscripten(options);
#else
  if (options.screenshot) return runScreenshot(options);
  return runInteractive(options);
#endif
}
