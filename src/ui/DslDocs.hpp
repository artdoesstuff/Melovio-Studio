#pragma once

#include <imgui.h>

#include <functional>
#include <string>

namespace melovio::ui {

enum class DslDocLang { WauvioScore, Masl, Mssl, MsObj3D, MsScene3D, MsVsm, Theme };

/// Renders searchable in-app documentation for a single DSL format with Copy & Insert buttons.
void renderDslDocs(const char* id,
                   DslDocLang lang,
                   ImVec2 size,
                   std::string& search_filter,
                   std::function<void(const char*)> on_insert = nullptr);

/// Renders a unified tabbed Reference Docs hub across MASL 1.0, .mssl, .msobj, .msscene, .msvsm, and .wscore.
void renderUnifiedDslDocs(const char* id,
                          DslDocLang& active_lang,
                          ImVec2 size,
                          std::string& search_filter,
                          std::function<void(const char*)> on_insert = nullptr);

} // namespace melovio::ui
