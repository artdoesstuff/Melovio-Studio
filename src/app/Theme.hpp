#pragma once

#include <imgui.h>

namespace melovio::app {

enum class StudioTheme { Obsidian, ClassicNavy };

namespace palette {
inline constexpr ImVec4 kAccentPrimary  = ImVec4(0.22f, 0.85f, 0.78f, 1.00f); // Mint-Cyan #38D9C8
inline constexpr ImVec4 kAccentAnimate  = ImVec4(0.59f, 0.47f, 1.00f, 1.00f); // Soft Violet #9678FF
inline constexpr ImVec4 kAccentKeyframe = ImVec4(0.95f, 0.72f, 0.29f, 1.00f); // Amber-Gold #F2B84B
inline constexpr ImVec4 kAccentRose     = ImVec4(0.95f, 0.37f, 0.51f, 1.00f); // Rose-Coral #F25F82
inline constexpr ImVec4 kAccentEmerald  = ImVec4(0.29f, 0.85f, 0.57f, 1.00f); // Emerald #4AD991
inline constexpr ImVec4 kAccentBlue     = ImVec4(0.35f, 0.66f, 1.00f, 1.00f); // Sky-Blue #5AA8FF
} // namespace palette

void applyStudioTheme(StudioTheme theme, float dpi_scale = 0.0f);
StudioTheme currentStudioTheme() noexcept;
ImVec4 themeClearColor(StudioTheme theme) noexcept;

void applyDawDarkTheme(float dpi_scale = 1.0f);
void loadStudioFonts(float dpi_scale = 1.0f);
ImFont* codeFont() noexcept;

} // namespace melovio::app
