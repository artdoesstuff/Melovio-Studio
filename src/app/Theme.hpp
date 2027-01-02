#pragma once

#include "Skin.hpp"

#include "../state/ThemeSpec.hpp"

#include <imgui.h>

#include <memory>

namespace melovio::app {

/// The theme's accents. They change with the theme, so read them when drawing.
namespace palette {
inline ImVec4 kAccentPrimary  = ImVec4(0.22f, 0.85f, 0.78f, 1.00f); // Mint-Cyan #38D9C8
inline ImVec4 kAccentAnimate  = ImVec4(0.59f, 0.47f, 1.00f, 1.00f); // Soft Violet #9678FF
inline ImVec4 kAccentKeyframe = ImVec4(0.95f, 0.72f, 0.29f, 1.00f); // Amber-Gold #F2B84B
inline ImVec4 kAccentRose     = ImVec4(0.95f, 0.37f, 0.51f, 1.00f); // Rose-Coral #F25F82
inline ImVec4 kAccentEmerald  = ImVec4(0.29f, 0.85f, 0.57f, 1.00f); // Emerald #4AD991
inline ImVec4 kAccentBlue     = ImVec4(0.35f, 0.66f, 1.00f, 1.00f); // Sky-Blue #5AA8FF
} // namespace palette

/// Changes the look. Colors and sizes change at once; fonts and pictures at the next beginThemeFrame().
void useTheme(std::shared_ptr<const melovio::theme::Theme> theme);
const melovio::theme::Theme& currentTheme() noexcept;
ImVec4 themeColor(melovio::theme::Token token) noexcept;

/// A quiet background in the hue of an accent, for what is chosen.
ImVec4 accentFill(ImVec4 accent, float share = 0.35f) noexcept;

/// `display` is the scale of the screen, `user` what was chosen in the preferences.
void setThemeScale(float display, float user);
float themeScale() noexcept;

/// Call between two frames.
void beginThemeFrame();
/// Draws the theme's picture and its shader behind everything. Call inside a frame. `sound` is the loudness from 0 to 1.
void drawThemeBackground(float seconds, float sound);
/// The theme's logo, or 0.
ImTextureID themeLogo(ImVec2& size) noexcept;
/// Why the background shader doesn't run; empty if it does.
const char* themeShaderError() noexcept;
/// Before the OpenGL context goes.
void shutdownTheme();

ImFont* codeFont() noexcept;

} // namespace melovio::app
