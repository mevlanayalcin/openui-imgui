// openui_lang — serialize.hpp
// A rendered tree back to source text (language.md §9.2).
#pragma once

#include <string>

#include "openui_lang/parser.hpp"
#include "openui_lang/schema.hpp"
#include "openui_lang/value.hpp"

namespace openui {

std::string serializeASTNode(const ASTNode& node, const ParamMap& cat);

// The entry statement first, then every named component (children before parents), then
// the given state declarations. Props are written by position in schema order.
std::string jsonToOpenUI(const Value& tree, const ParamMap& cat,
                         const Value* stateDeclarations = nullptr);

} // namespace openui
