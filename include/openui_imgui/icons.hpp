// openui_imgui — icons.hpp
// Crisp procedural vector icons (Lucide geometry) drawn straight into an ImDrawList, so
// no icon font or texture atlas is needed and every icon scales cleanly.
#pragma once

#include <imgui.h>

#include <string>
#include <vector>

namespace openui::imgui_ui {

// Draws `name` centred on `center` inside a `size` x `size` box. Unknown names resolve
// through `category` (or a neutral glyph). Returns the name that was actually drawn.
std::string drawIcon(ImDrawList* draw, const std::string& name, ImVec2 center, float size,
                     ImU32 color, float thickness = 0.0f);

// Name resolution without drawing: kebab-case lookup, then category fallback.
std::string resolveIconName(const std::string& name, const std::string& category = std::string());
bool hasIcon(const std::string& name);

// Every icon this renderer can draw, sorted; used by tooling and the coverage test.
const std::vector<std::string>& iconNames();

// A category → representative icon, e.g. "finance" -> "dollar-sign".
const char* categoryIcon(const std::string& category);

} // namespace openui::imgui_ui
