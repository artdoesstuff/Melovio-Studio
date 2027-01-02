#include "Theme.hpp"

#include "../ui/MaslGlState.hpp"
#include "../ui/Widgets.hpp"
#include "GlTexture2D.hpp"

#include <masl.h>
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace melovio::app {

namespace {
using melovio::theme::Color;
using melovio::theme::Fit;
using melovio::theme::Theme;
using melovio::theme::Token;

std::shared_ptr<const Theme> g_theme;
ImFont* g_code_font = nullptr;
float g_display = 1.0f;
float g_user = 1.0f;
bool g_reload = true;       // fonts and pictures are to be made anew

GlTexture2D g_background, g_logo;
masl_engine_t* g_shader = nullptr;
masl_gl_renderer_t* g_shader_gl = nullptr;
std::string g_shader_error;

// skin() runs for every shape that is drawn. A screen uses few colors, so nearly all of them are found here.
struct Known { ImU32 from = 0u, to = 0u; };
std::array<Known, 1024> g_known{};

ImVec4 vec(Color c) { return {c.r, c.g, c.b, c.a}; }

const Theme& standardTheme() { return melovio::theme::builtIn().front(); }

void loadTexture(GlTexture2D& texture, const Theme& t, const std::string& asset) {
    texture.destroy();
    const auto it = t.assets.find(asset);
    if (asset.empty() || it == t.assets.end()) return;
    int w = 0, h = 0, n = 0;
    const auto size = static_cast<int>(it->second.size());
    if (!stbi_info_from_memory(it->second.data(), size, &w, &h, &n) || w > 8192 || h > 8192) return;
    if (stbi_uc* pixels = stbi_load_from_memory(it->second.data(), size, &w, &h, &n, 4)) {
        texture.uploadRGBA(w, h, pixels);
        stbi_image_free(pixels);
    }
}

void dropShader() {
    if (g_shader_gl) masl_gl_destroy(g_shader_gl);
    if (g_shader) masl_destroy(g_shader);
    g_shader_gl = nullptr;
    g_shader = nullptr;
}

void loadShader(const Theme& t) {
    dropShader();
    g_shader_error.clear();
    const auto it = t.assets.find(t.shader);
    if (t.shader.empty() || it == t.assets.end()) return;
    g_shader = masl_create(1024u * 1024u);
    if (!g_shader) return;
    if (!masl_compile_mssl_preview(g_shader, reinterpret_cast<const char*>(it->second.data()), it->second.size())) {
        const char* why = masl_get_error(g_shader);
        g_shader_error = t.shader + ": " + (why ? why : "unknown error");
        dropShader();
        return;
    }
    // A background needs no more, and the screens above need the time.
    g_shader_gl = masl_gl_create(960u, 540u);
    melovio::ui::restoreGlStateAfterMasl();
}

/// A font inside the theme. ImGui reads it while it is in use, so the theme has to stay.
ImFont* addThemeFont(const Theme& t, const melovio::theme::FontUse& use, float px, ImFontConfig cfg) {
    const auto it = t.assets.find(use.asset);
    if (use.asset.empty() || it == t.assets.end()) return nullptr;
    cfg.FontDataOwnedByAtlas = false;
    std::snprintf(cfg.Name, sizeof(cfg.Name), "%.30s", use.asset.c_str());
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<std::uint8_t*>(it->second.data()), static_cast<int>(it->second.size()), px, &cfg);
}

void loadFonts(const Theme& t) {
    namespace fs = std::filesystem;
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->ClearFonts();
    const float base_px = t.ui_font.size > 0.0f ? t.ui_font.size : 16.0f;
    const float code_px = t.code_font.size > 0.0f ? t.code_font.size : 14.5f;

    // 1. Probe clean Latin UI sans-serif font
    const std::vector<const char*> latin_candidates = {
        "/usr/share/fonts/truetype/inter/Inter-Regular.ttf",
        "/usr/share/fonts/opentype/inter/Inter-Regular.otf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
        "C:/Windows/Fonts/segoeui.ttf"
    };

    // 2. Probe Japanese / CJK font for Kana & Kanji lyrics in Vocal Synth & code editors
    const std::vector<const char*> jp_candidates = {
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansJP-Regular.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansJP-Regular.otf",
        "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
        "/usr/share/fonts/truetype/takao-gothic/TakaoPGothic.ttf",
        "/usr/share/fonts/truetype/vlgothic/VL-PGothic-Regular.ttf",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/wenquanyi/wqy-zenhei/wqy-zenhei.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "C:/Windows/Fonts/YuGothM.ttc",
        "C:/Windows/Fonts/meiryo.ttc"
    };

    // 3. Probe monospace code font for Wauvio Score and MASL script editors
    const std::vector<const char*> mono_candidates = {
        "/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf",
        "/usr/share/fonts/ubuntu/UbuntuMono-R.ttf",
        "/System/Library/Fonts/Menlo.ttc",
        "/System/Library/Fonts/SFNSMono.ttf",
        "C:/Windows/Fonts/CascadiaMono.ttf",
        "C:/Windows/Fonts/consola.ttf"
    };

    const auto firstOf = [](const std::vector<const char*>& files) -> const char* {
        std::error_code ec;
        for (const char* p : files) if (fs::exists(p, ec)) return p;
        return nullptr;
    };
    static const char* const latin = firstOf(latin_candidates);
    static const char* const japanese = firstOf(jp_candidates);
    static const char* const mono = firstOf(mono_candidates);

    ImFontConfig plain;
    plain.OversampleH = 2;
    plain.OversampleV = 2;
    plain.PixelSnapH = true;
    // Letters that the first font lacks come from the next one.
    const auto addFallbacks = [&](float px) {
        ImFontConfig more;
        more.MergeMode = true;
        more.PixelSnapH = true;
        addThemeFont(t, t.fallback_font, px, more);
        if (latin) io.Fonts->AddFontFromFileTTF(latin, px, &more);
        if (japanese) io.Fonts->AddFontFromFileTTF(japanese, px, &more);
    };

    ImFont* ui = addThemeFont(t, t.ui_font, base_px, plain);
    if (!ui && latin) ui = io.Fonts->AddFontFromFileTTF(latin, base_px, &plain);
    if (!ui) { plain.SizePixels = base_px; ui = io.Fonts->AddFontDefault(&plain); }
    addFallbacks(base_px);
    io.FontDefault = ui;

    g_code_font = addThemeFont(t, t.code_font, code_px, plain);
    if (!g_code_font && mono) g_code_font = io.Fonts->AddFontFromFileTTF(mono, code_px, &plain);
    if (g_code_font) addFallbacks(code_px);
    else g_code_font = ui;
    ImGui::GetStyle().FontSizeBase = base_px;
}

void applyStyle() {
    const Theme& t = currentTheme();
    ImGuiStyle& s = ImGui::GetStyle();
    const float font = s.FontSizeBase;
    s = ImGuiStyle{};           // ScaleAllSizes() below works on fresh values
    s.FontSizeBase = font;
    ImGui::StyleColorsDark();

    const auto& shape = t.shape;
    s.WindowRounding = s.PopupRounding = shape.rounding;
    s.ChildRounding = std::max(0.0f, shape.rounding - 1.0f);
    s.FrameRounding = shape.field_rounding;
    s.GrabRounding = shape.field_rounding;
    s.TabRounding = shape.tab_rounding;
    s.ScrollbarRounding = shape.rounding;
    s.WindowBorderSize = s.ChildBorderSize = s.PopupBorderSize = shape.border;
    s.FrameBorderSize = shape.field_border;
    s.TabBarOverlineSize = 2.0f;
    s.WindowPadding = ImVec2(10.0f, 8.0f);
    s.FramePadding = ImVec2(shape.padding[0], shape.padding[1]);
    s.ItemSpacing = ImVec2(shape.spacing[0], shape.spacing[1]);
    s.IndentSpacing = 16.0f;
    s.ScrollbarSize = shape.scrollbar;
    s.GrabMinSize = 10.0f;
    s.WindowMenuButtonPosition = ImGuiDir_None;

    const auto color = [&](Token k, float alpha = 1.0f) { ImVec4 c = vec(t[k]); c.w *= alpha; return c; };
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = color(Token::Text);
    c[ImGuiCol_TextDisabled] = color(Token::TextDim);
    c[ImGuiCol_TextSelectedBg] = color(Token::Selection);
    c[ImGuiCol_WindowBg] = color(Token::Window, t.window_opacity);
    c[ImGuiCol_ChildBg] = color(Token::Panel, t.window_opacity * t.window_opacity * t.window_opacity);      // it lies on a window
    c[ImGuiCol_PopupBg] = color(Token::Popup);
    c[ImGuiCol_Border] = color(Token::Border);
    c[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_FrameBg] = color(Token::Field);
    c[ImGuiCol_FrameBgHovered] = color(Token::FieldHover);
    c[ImGuiCol_FrameBgActive] = color(Token::FieldActive);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgCollapsed] = color(Token::Title);
    c[ImGuiCol_TitleBgActive] = color(Token::TitleActive);
    c[ImGuiCol_MenuBarBg] = color(Token::Menu);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ScrollbarGrab] = color(Token::Scrollbar);
    c[ImGuiCol_ScrollbarGrabHovered] = color(Token::ScrollbarHover);
    c[ImGuiCol_Header] = color(Token::Header);
    c[ImGuiCol_HeaderHovered] = color(Token::HeaderHover);
    c[ImGuiCol_HeaderActive] = color(Token::HeaderActive);
    c[ImGuiCol_Button] = color(Token::Button);
    c[ImGuiCol_ButtonHovered] = color(Token::ButtonHover);
    c[ImGuiCol_ButtonActive] = color(Token::ButtonActive);
    c[ImGuiCol_Tab] = c[ImGuiCol_TabDimmed] = color(Token::Tab);
    c[ImGuiCol_TabHovered] = color(Token::TabHover);
    c[ImGuiCol_TabSelected] = c[ImGuiCol_TabDimmedSelected] = color(Token::TabActive);
    c[ImGuiCol_TabSelectedOverline] = color(Token::Accent);
    c[ImGuiCol_TabDimmedSelectedOverline] = color(Token::Accent, 0.35f);
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_ScrollbarGrabActive] = color(Token::Accent);
    c[ImGuiCol_SliderGrabActive] = color(Token::AccentBright);
    c[ImGuiCol_Separator] = color(Token::Border);
    c[ImGuiCol_SeparatorHovered] = color(Token::Accent, 0.65f);
    c[ImGuiCol_SeparatorActive] = c[ImGuiCol_ResizeGripActive] = color(Token::Accent);
    c[ImGuiCol_ResizeGrip] = color(Token::Accent, 0.18f);
    c[ImGuiCol_ResizeGripHovered] = color(Token::Accent, 0.55f);
    c[ImGuiCol_DockingPreview] = color(Token::Accent, 0.55f);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.5f);
    c[ImGuiCol_DockingEmptyBg] = color(Token::Background);
    c[ImGuiCol_NavCursor] = color(Token::Accent, 0.8f);
    c[ImGuiCol_TableHeaderBg] = color(Token::Header);
    c[ImGuiCol_TableBorderStrong] = c[ImGuiCol_TableBorderLight] = color(Token::Border);
    c[ImGuiCol_PlotHistogram] = c[ImGuiCol_PlotLines] = color(Token::Accent);
    c[ImGuiCol_TextLink] = color(Token::Blue);
    c[ImGuiCol_InputTextCursor] = color(Token::Text);

    if (!t.is_default) c[ImGuiCol_CheckboxSelectedBg] = vec(melovio::theme::mix(t[Token::Field], t[Token::Accent], 0.15f));

    palette::kAccentPrimary = color(Token::Accent);
    palette::kAccentAnimate = color(Token::Violet);
    palette::kAccentKeyframe = color(Token::Amber);
    palette::kAccentRose = color(Token::Rose);
    palette::kAccentEmerald = color(Token::Good);
    palette::kAccentBlue = color(Token::Blue);
    melovio::ui::kGood = color(Token::Good);
    melovio::ui::kWarn = color(Token::Warn);
    melovio::ui::kBad = color(Token::Bad);
    g_known.fill({});

    s.FontScaleMain = g_user;
    s.FontScaleDpi = g_display;
    if (themeScale() != 1.0f) s.ScaleAllSizes(themeScale());
}

void drawImage(ImDrawList* dl, ImTextureID tex, ImVec2 size, ImVec2 p0, ImVec2 p1, Fit fit, float opacity) {
    const ImU32 tint = IM_COL32(255, 255, 255, static_cast<int>(opacity * 255.0f));
    const ImVec2 room(p1.x - p0.x, p1.y - p0.y);
    if (fit == Fit::Stretch) { dl->AddImage(tex, p0, p1, {0, 0}, {1, 1}, tint); return; }
    if (fit == Fit::Tile) {
        for (float y = p0.y; y < p1.y; y += size.y)
            for (float x = p0.x; x < p1.x; x += size.x) dl->AddImage(tex, {x, y}, {x + size.x, y + size.y}, {0, 0}, {1, 1}, tint);
        return;
    }
    const float w = room.x / size.x, h = room.y / size.y;
    const float k = fit == Fit::Cover ? std::max(w, h) : fit == Fit::Contain ? std::min(w, h) : 1.0f;
    const ImVec2 half(size.x * k * 0.5f, size.y * k * 0.5f), mid((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    dl->AddImage(tex, {mid.x - half.x, mid.y - half.y}, {mid.x + half.x, mid.y + half.y}, {0, 0}, {1, 1}, tint);
}
} // namespace

const Theme& currentTheme() noexcept { return g_theme ? *g_theme : standardTheme(); }
ImVec4 themeColor(Token token) noexcept { return vec(currentTheme()[token]); }
ImVec4 accentFill(ImVec4 a, float share) noexcept {
    const Theme& t = currentTheme();
    if (t.is_default) return {a.x * share, a.y * share, a.z * share, 1.0f};
    return vec(melovio::theme::mix(t[Token::Window], {a.x, a.y, a.z, 1.0f}, share));
}
float themeScale() noexcept { return g_display * g_user; }
ImFont* codeFont() noexcept { return g_code_font ? g_code_font : ImGui::GetFont(); }
const char* themeShaderError() noexcept { return g_shader_error.c_str(); }

void useTheme(std::shared_ptr<const Theme> theme) {
    // Changing a color in the editor shouldn't load the fonts anew each time.
    const Theme& old = currentTheme();
    const bool same = g_theme && theme && old.assets == theme->assets && old.ui_font.asset == theme->ui_font.asset && old.ui_font.size == theme->ui_font.size &&
                      old.code_font.asset == theme->code_font.asset && old.code_font.size == theme->code_font.size &&
                      old.fallback_font.asset == theme->fallback_font.asset && old.background.asset == theme->background.asset &&
                      old.logo.asset == theme->logo.asset && old.shader == theme->shader;
    static std::shared_ptr<const Theme> in_use;      // its fonts are read until others are loaded
    if (!same) { in_use = g_theme; g_reload = true; }
    else if (!in_use) in_use = g_theme;
    g_theme = std::move(theme);
    applyStyle();
}

void setThemeScale(float display, float user) {
    g_display = std::clamp(display, 0.5f, 4.0f);
    g_user = std::clamp(user, 0.7f, 2.0f);
    applyStyle();
}

void beginThemeFrame() {
    if (!g_reload) return;
    g_reload = false;
    const Theme& t = currentTheme();
    loadFonts(t);
    loadTexture(g_background, t, t.background.asset);
    loadTexture(g_logo, t, t.logo.asset);
    loadShader(t);
}

void drawThemeBackground(float seconds, float sound) {
    const Theme& t = currentTheme();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());
    const ImVec2 p0 = vp->Pos, p1(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y);
    if (g_background.valid())
        drawImage(dl, static_cast<ImTextureID>(g_background.id()), ImVec2(static_cast<float>(g_background.width()), static_cast<float>(g_background.height())),
                  p0, p1, t.background.fit, t.background.opacity);
    if (g_shader && g_shader_gl) {
        masl_set_audio_levels(g_shader, sound);
        if (const void* packet = masl_eval_frame(g_shader, seconds)) masl_gl_render(g_shader_gl, packet);
        melovio::ui::restoreGlStateAfterMasl();
        const ImU32 tint = IM_COL32(255, 255, 255, static_cast<int>(t.shader_opacity * 255.0f));
        dl->AddImage(static_cast<ImTextureID>(masl_gl_get_output_texture(g_shader_gl)), p0, p1, {0, 1}, {1, 0}, tint);
    }
}

ImTextureID themeLogo(ImVec2& size) noexcept {
    size = ImVec2(static_cast<float>(g_logo.width()), static_cast<float>(g_logo.height()));
    return g_logo.valid() ? static_cast<ImTextureID>(g_logo.id()) : ImTextureID{};
}

void shutdownTheme() {
    dropShader();
    g_background.destroy();
    g_logo.destroy();
}

} // namespace melovio::app

namespace melovio {

ImU32 skin(ImU32 color) noexcept {
    const auto& theme = app::currentTheme();
    if (theme.is_default) return color;
    app::Known& k = app::g_known[(color * 2654435761u) >> 22u];
    if (k.from != color || k.to == 0u) {
        const ImVec4 c = ImGui::ColorConvertU32ToFloat4(color);
        const auto to = theme::recolor(theme, {c.x, c.y, c.z, c.w});
        k = {color, ImGui::ColorConvertFloat4ToU32({to.r, to.g, to.b, to.a})};
    }
    return k.to;
}

ImVec4 skin4(float r, float g, float b, float a) noexcept {
    const auto& theme = app::currentTheme();
    if (theme.is_default) return {r, g, b, a};
    const auto to = theme::recolor(theme, {r, g, b, a});
    return {to.r, to.g, to.b, to.a};
}

} // namespace melovio
