#pragma once

#include <imgui.h>

#include <functional>
#include <string>

namespace melovio::ui {

enum class DslDocLang { WauvioScore, Masl };

/// Renders searchable in-app documentation for Wauvio Score or MASL 0.7.1 with Copy & Insert buttons.
void renderDslDocs(const char* id,
                   DslDocLang lang,
                   ImVec2 size,
                   std::string& search_filter,
                   std::function<void(const char*)> on_insert = nullptr);

} // namespace melovio::ui
