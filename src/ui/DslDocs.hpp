#pragma once

#include <imgui.h>

#include <functional>
#include <string>

namespace melovio::ui {

/// The pages of docs/manual, shown in the window "Documentation" and beside the editors. See state/Manual.hpp.
enum class DslDocLang { WauvioScore, Masl, Mssl, MsObj3D, MsScene3D, MsVsm, Theme };

/// The documentation beside an editor, opened at the page of its language. Examples get an Insert button.
void renderDslDocs(const char* id,
                   DslDocLang lang,
                   ImVec2 size,
                   std::string& search_filter,
                   std::function<void(const char*)> on_insert = nullptr);

/// The same. Goes to another page when `active_lang` changes, which is when another kind of file is opened.
void renderUnifiedDslDocs(const char* id,
                          DslDocLang& active_lang,
                          ImVec2 size,
                          std::string& search_filter,
                          std::function<void(const char*)> on_insert = nullptr);

/// Opens the window "Documentation", at a page such as "40-masl.md" or where it was.
void openManual(const char* page = nullptr);
/// Draws that window while it is open.
void renderManualWindow();

} // namespace melovio::ui
