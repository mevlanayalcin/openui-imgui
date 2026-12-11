// openui_imgui_app — demos.hpp
// The six showcase programs the Interactive Studio ships with. Every preset is plain
// OpenUI Lang 1.0: it parses with zero errors against openui_imgui::standardLibrary(),
// resolves every component, and exercises a different slice of the library.
#pragma once

#include <string>

namespace openui::app {

struct DemoPreset {
  const char* id;       // stable slug used by tests and the CLI
  const char* title;    // command-bar label
  const char* subtitle; // one-line description
  const char* prompt;   // natural-language request that would produce this program
  const char* source;   // OpenUI Lang 1.0 program
};

int presetCount();
const DemoPreset& presetAt(int index);
// Clamps out-of-range indices to the first preset.
const char* presetSource(int index);
std::string presetTitle(int index);
std::string presetExamplePrompt(int index);

} // namespace openui::app
