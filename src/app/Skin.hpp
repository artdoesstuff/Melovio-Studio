#pragma once

#include <imgui.h>

namespace melovio {

/// Every color in the code of Studio's screens is one of its own look. These take it to the theme in use, so a screen needs
/// no names for colors: it is written with the look in mind, and a theme recolors it. Don't keep the result in a static.
ImU32 skin(ImU32 color) noexcept;
inline ImU32 skin32(int r, int g, int b, int a) noexcept { return skin(IM_COL32(r, g, b, a)); }
ImVec4 skin4(float r, float g, float b, float a) noexcept;

} // namespace melovio
