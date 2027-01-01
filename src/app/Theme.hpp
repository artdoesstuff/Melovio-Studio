#pragma once

struct ImFont;

namespace melovio::app {

void applyDawDarkTheme(float dpi_scale = 1.0f);
void loadStudioFonts(float dpi_scale = 1.0f);
ImFont* codeFont() noexcept;

} // namespace melovio::app
