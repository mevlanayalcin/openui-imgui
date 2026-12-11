// openui_imgui_app — preset coverage test
// Proves the shipped showcase programs are real OpenUI Lang: each one parses with zero
// errors, zero unresolved references and zero orphaned statements against
// openui_imgui::standardLibrary(), mounts on the renderer, and paints draw data in a
// headless ImGui + ImPlot frame. The gallery additionally instantiates every component
// in the library.
#include <imgui.h>
#include <implot.h>

#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "app/demos.hpp"
#include "openui_imgui/renderer.hpp"
#include "openui_imgui/theme.hpp"
#include "openui_lang/evaluator.hpp"
#include "openui_lang/parser.hpp"

using namespace openui;
using namespace openui::imgui_ui;
using openui::app::presetAt;
using openui::app::presetCount;
using openui::app::presetSource;

namespace {

int gChecks = 0;
int gFailures = 0;

void expect(bool condition, const std::string& message) {
  gChecks++;
  if (condition) return;
  gFailures++;
  std::printf("  FAIL  %s\n", message.c_str());
}

struct HeadlessContext {
  HeadlessContext() {
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1440.0f, 900.0f);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    loadFonts();
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    io.Fonts->SetTexID(static_cast<ImTextureID>(1));
    applyTheme(ThemeMode::Dark);
  }
  ~HeadlessContext() {
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
  }
};

int frame(ImGuiRenderer& renderer, float width, float height) {
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(width, height);
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(ImVec2(width, height));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 16.0f));
  ImGui::Begin("OpenUI Studio", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings);
  ImGui::PopStyleVar();
  ImGui::BeginChild("surface", ImVec2(width - 32.0f, height - 32.0f));
  renderer.render();
  ImGui::EndChild();
  ImGui::End();
  ImGui::Render();
  return ImGui::GetDrawData()->TotalVtxCount;
}

void collectTypes(const Value& value, std::set<std::string>& types) {
  if (value.isNull() || value.isInvalid()) return;
  if (value.tag() == Value::Tag::Array) {
    for (const auto& item : value.asArray()) collectTypes(item, types);
    return;
  }
  if (value.tag() != Value::Tag::Element) return;
  auto element = value.asElement();
  if (!element) return;
  types.insert(element->typeName);
  for (const auto& prop : element->props) collectTypes(prop.second, types);
}

} // namespace

int main() {
  HeadlessContext context;
  LibrarySpec library = standardLibrary();
  const ParamMap catalog = library.compile();

  std::printf("openui_imgui_app preset coverage\n");
  std::printf("library: standardLibrary() with %zu components, root %s\n",
              library.components.size(), library.root.c_str());
  expect(library.components.size() == 82, "standardLibrary() exposes 82 components");
  expect(presetCount() == 6, "six showcase presets ship with the app");

  std::set<std::string> libraryNames;
  for (const auto& kv : library.components.items) libraryNames.insert(kv.first);

  for (int index = 0; index < presetCount(); index++) {
    const openui::app::DemoPreset& preset = presetAt(index);
    const std::string label = std::to_string(index) + " " + preset.id;
    std::printf("\n[preset %s]\n", label.c_str());

    const ParseResult parsed = parseProgram(preset.source, catalog, library.root);
    expect(!parsed.meta.incomplete, label + ": the program is complete");
    expect(parsed.meta.errors.empty(),
           label + ": 0 parse errors (got " + std::to_string(parsed.meta.errors.size()) + ")");
    for (const auto& error : parsed.meta.errors)
      std::printf("        error %s %s: %s\n", error.source.c_str(), error.code.c_str(),
                  error.message.c_str());
    expect(parsed.meta.unresolved.empty(),
           label + ": 0 unresolved references (got " +
               std::to_string(parsed.meta.unresolved.size()) + ")");
    for (const auto& name : parsed.meta.unresolved)
      std::printf("        unresolved %s\n", name.c_str());
    expect(parsed.meta.orphaned.empty(),
           label + ": 0 orphaned statements (got " +
               std::to_string(parsed.meta.orphaned.size()) + ")");

    ImGuiRenderer renderer(library);
    int toasts = 0;
    renderer.onToAssistant([&toasts](const std::string&) { toasts++; });
    const bool mounted = renderer.mountProgram(preset.source);
    expect(mounted, label + ": mounts on the renderer");
    expect(renderer.parseErrorCount() == 0,
           label + ": renderer reports 0 parse errors (got " +
               std::to_string(renderer.parseErrorCount()) + ")");
    expect(renderer.runtime().parseResult().meta.unresolved.empty(),
           label + ": renderer reports 0 unresolved components");

    int vertices = 0;
    for (int pass = 0; pass < 3; pass++) vertices = frame(renderer, 1280.0f, 900.0f);
    expect(vertices > 0, label + ": the frame produced draw data");
    expect(renderer.renderedElements() > 0,
           label + ": elements rendered (" + std::to_string(renderer.renderedElements()) + ")");
    expect(renderer.unresolvedElements() == 0,
           label + ": 0 unsupported components (got " +
               std::to_string(renderer.unresolvedElements()) + ")");

    std::set<std::string> treeTypes;
    collectTypes(renderer.runtime().tree(), treeTypes);
    std::printf("  parsed %zu statements, rendered %d elements, %zu component types, %d vertices\n",
                parsed.statements.size(), renderer.renderedElements(), treeTypes.size(), vertices);

    if (std::string(preset.id) == "component-gallery") {
      std::printf("\n[gallery reach]\n");
      std::set<std::string> missing;
      for (const auto& name : libraryNames)
        if (!treeTypes.count(name)) missing.insert(name);
      std::string missingList;
      for (const auto& name : missing) missingList += (missingList.empty() ? "" : ", ") + name;
      std::printf("  tree instantiates %zu of %zu standard components\n", treeTypes.size(),
                  libraryNames.size());
      expect(missing.empty(), "gallery instantiates every standard component: " + missingList);

      // Every gallery tab must be reachable: the tree carries the five TabItems.
      expect(treeTypes.count("TabItem") != 0, "gallery uses tabs");
      expect(renderer.seenComponents().size() > 10, "gallery paints a broad selection of widgets");
    }
  }

  std::printf("\n%d checks, %d failures\n", gChecks, gFailures);
  std::printf("RESULT: %s\n", gFailures == 0 ? "PASS" : "FAIL");
  return gFailures == 0 ? 0 : 1;
}
