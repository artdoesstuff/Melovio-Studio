#include "Theme.hpp"

#include <imgui.h>

#include <filesystem>
#include <vector>

namespace melovio::app {

namespace {
ImFont* g_code_font = nullptr;
} // namespace

ImFont* codeFont() noexcept {
    return g_code_font ? g_code_font : ImGui::GetFont();
}

void loadStudioFonts(float dpi_scale) {
    ImGuiIO& io = ImGui::GetIO();
    const float scale = (dpi_scale > 0.5f) ? dpi_scale : 1.0f;
    const float base_px = 16.0f * scale;
    const float code_px = 14.5f * scale;

    namespace fs = std::filesystem;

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

    ImFont* base_font = nullptr;
    for (const char* p : latin_candidates) {
        if (fs::exists(p)) {
            ImFontConfig cfg;
            cfg.OversampleH = 2;
            cfg.OversampleV = 2;
            cfg.PixelSnapH = true;
            base_font = io.Fonts->AddFontFromFileTTF(p, base_px, &cfg);
            if (base_font) break;
        }
    }

    if (!base_font) {
        ImFontConfig cfg;
        cfg.SizePixels = base_px;
        base_font = io.Fonts->AddFontDefault(&cfg);
    }

    const char* found_jp = nullptr;
    for (const char* p : jp_candidates) {
        if (fs::exists(p)) {
            ImFontConfig cfg;
            cfg.MergeMode = true;
            cfg.OversampleH = 1;
            cfg.OversampleV = 1;
            cfg.PixelSnapH = true;
            if (io.Fonts->AddFontFromFileTTF(p, base_px, &cfg, io.Fonts->GetGlyphRangesJapanese())) {
                found_jp = p;
                break;
            }
        }
    }

    g_code_font = nullptr;
    for (const char* p : mono_candidates) {
        if (fs::exists(p)) {
            ImFontConfig cfg;
            cfg.OversampleH = 2;
            cfg.OversampleV = 1;
            cfg.PixelSnapH = true;
            g_code_font = io.Fonts->AddFontFromFileTTF(p, code_px, &cfg);
            if (g_code_font) break;
        }
    }
    if (g_code_font && found_jp) {
        ImFontConfig cfg;
        cfg.MergeMode = true;
        cfg.OversampleH = 1;
        cfg.OversampleV = 1;
        cfg.PixelSnapH = true;
        io.Fonts->AddFontFromFileTTF(found_jp, code_px, &cfg, io.Fonts->GetGlyphRangesJapanese());
    }
    if (!g_code_font) g_code_font = base_font;

    if (scale > 1.0f) {
        io.FontGlobalScale = 1.0f / scale;
    }
}

namespace {
StudioTheme g_theme = StudioTheme::Obsidian;
float g_dpi_scale = 1.0f;
} // namespace

StudioTheme currentStudioTheme() noexcept {
    return g_theme;
}

ImVec4 themeClearColor(StudioTheme theme) noexcept {
    if (theme == StudioTheme::ClassicNavy) {
        return ImVec4(0.065f, 0.072f, 0.092f, 1.00f);
    }
    return ImVec4(0.043f, 0.047f, 0.059f, 1.00f); // Obsidian #0B0C0F
}

void applyStudioTheme(StudioTheme theme, float dpi_scale) {
    if (dpi_scale > 0.0f) {
        g_dpi_scale = dpi_scale;
    }
    g_theme = theme;

    // Reset style before applying & scaling so switching themes at runtime never double-scales.
    ImGui::GetStyle() = ImGuiStyle{};
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    ImVec4* c = s.Colors;

    if (theme == StudioTheme::ClassicNavy) {
        s.WindowRounding = 7.0f;
        s.ChildRounding = 6.0f;
        s.FrameRounding = 5.0f;
        s.PopupRounding = 7.0f;
        s.ScrollbarRounding = 7.0f;
        s.GrabRounding = 4.0f;
        s.TabRounding = 6.0f;
        s.WindowBorderSize = 1.0f;
        s.ChildBorderSize = 1.0f;
        s.FrameBorderSize = 1.0f;
        s.PopupBorderSize = 1.0f;
        s.WindowPadding = ImVec2(10.0f, 8.0f);
        s.FramePadding = ImVec2(9.0f, 5.0f);
        s.ItemSpacing = ImVec2(8.0f, 6.0f);
        s.IndentSpacing = 16.0f;
        s.ScrollbarSize = 11.0f;
        s.GrabMinSize = 10.0f;

        c[ImGuiCol_Text]                 = ImVec4(0.93f, 0.95f, 0.98f, 1.00f);
        c[ImGuiCol_TextDisabled]         = ImVec4(0.50f, 0.55f, 0.64f, 1.00f);
        c[ImGuiCol_WindowBg]             = ImVec4(0.075f, 0.082f, 0.105f, 1.00f);
        c[ImGuiCol_ChildBg]              = ImVec4(0.098f, 0.108f, 0.138f, 1.00f);
        c[ImGuiCol_PopupBg]              = ImVec4(0.110f, 0.122f, 0.160f, 0.98f);
        c[ImGuiCol_Border]               = ImVec4(0.20f, 0.23f, 0.31f, 0.80f);
        c[ImGuiCol_BorderShadow]         = ImVec4(0.00f, 0.00f, 0.00f, 0.25f);
        c[ImGuiCol_FrameBg]              = ImVec4(0.135f, 0.150f, 0.195f, 1.00f);
        c[ImGuiCol_FrameBgHovered]       = ImVec4(0.185f, 0.215f, 0.285f, 1.00f);
        c[ImGuiCol_FrameBgActive]        = ImVec4(0.22f, 0.28f, 0.39f, 1.00f);
        c[ImGuiCol_TitleBg]              = ImVec4(0.062f, 0.068f, 0.088f, 1.00f);
        c[ImGuiCol_TitleBgActive]        = ImVec4(0.105f, 0.120f, 0.160f, 1.00f);
        c[ImGuiCol_MenuBarBg]            = ImVec4(0.068f, 0.075f, 0.098f, 1.00f);
        c[ImGuiCol_ScrollbarBg]          = ImVec4(0.065f, 0.072f, 0.092f, 0.85f);
        c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.22f, 0.25f, 0.34f, 1.00f);
        c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.30f, 0.36f, 0.48f, 1.00f);
        c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.32f, 0.72f, 0.78f, 1.00f);
        c[ImGuiCol_Header]               = ImVec4(0.16f, 0.19f, 0.26f, 1.00f);
        c[ImGuiCol_HeaderHovered]        = ImVec4(0.22f, 0.32f, 0.48f, 1.00f);
        c[ImGuiCol_HeaderActive]         = ImVec4(0.26f, 0.44f, 0.66f, 1.00f);
        c[ImGuiCol_Button]               = ImVec4(0.155f, 0.180f, 0.240f, 1.00f);
        c[ImGuiCol_ButtonHovered]        = ImVec4(0.225f, 0.285f, 0.405f, 1.00f);
        c[ImGuiCol_ButtonActive]         = ImVec4(0.26f, 0.46f, 0.70f, 1.00f);
        c[ImGuiCol_Tab]                  = ImVec4(0.095f, 0.110f, 0.148f, 1.00f);
        c[ImGuiCol_TabHovered]           = ImVec4(0.22f, 0.36f, 0.56f, 1.00f);
        c[ImGuiCol_TabSelected]          = ImVec4(0.19f, 0.32f, 0.52f, 1.00f);
        c[ImGuiCol_CheckMark]            = ImVec4(0.32f, 0.86f, 0.78f, 1.00f);
        c[ImGuiCol_SliderGrab]           = ImVec4(0.32f, 0.80f, 0.84f, 1.00f);
        c[ImGuiCol_SliderGrabActive]     = ImVec4(0.48f, 0.92f, 0.95f, 1.00f);
        c[ImGuiCol_Separator]            = ImVec4(0.20f, 0.23f, 0.31f, 0.75f);
        c[ImGuiCol_DockingPreview]       = ImVec4(0.30f, 0.72f, 0.86f, 0.72f);
        c[ImGuiCol_DockingEmptyBg]       = ImVec4(0.055f, 0.062f, 0.082f, 1.00f);
    } else {
        // Obsidian Studio (1.3): neutral charcoal elevation for accurate color grading
        s.WindowRounding = 6.0f;
        s.ChildRounding = 5.0f;
        s.FrameRounding = 4.0f;
        s.PopupRounding = 6.0f;
        s.ScrollbarRounding = 6.0f;
        s.GrabRounding = 4.0f;
        s.TabRounding = 5.0f;
        s.WindowBorderSize = 1.0f;
        s.ChildBorderSize = 1.0f;
        s.FrameBorderSize = 0.0f;
        s.PopupBorderSize = 1.0f;
        s.TabBarOverlineSize = 2.0f;
        s.WindowPadding = ImVec2(10.0f, 8.0f);
        s.FramePadding = ImVec2(9.0f, 5.0f);
        s.ItemSpacing = ImVec2(8.0f, 6.0f);
        s.IndentSpacing = 16.0f;
        s.ScrollbarSize = 11.0f;
        s.GrabMinSize = 10.0f;

        c[ImGuiCol_Text]                 = ImVec4(0.925f, 0.937f, 0.961f, 1.00f); // #ECEFF5
        c[ImGuiCol_TextDisabled]         = ImVec4(0.541f, 0.573f, 0.651f, 1.00f); // #8A92A6
        c[ImGuiCol_WindowBg]             = ImVec4(0.075f, 0.078f, 0.094f, 1.00f); // #131418
        c[ImGuiCol_ChildBg]              = ImVec4(0.102f, 0.110f, 0.133f, 1.00f); // #1A1C22
        c[ImGuiCol_PopupBg]              = ImVec4(0.110f, 0.118f, 0.149f, 0.98f); // #1C1E26
        c[ImGuiCol_Border]               = ImVec4(0.165f, 0.180f, 0.224f, 0.85f); // #2A2E39
        c[ImGuiCol_BorderShadow]         = ImVec4(0.00f, 0.00f, 0.00f, 0.30f);
        c[ImGuiCol_FrameBg]              = ImVec4(0.137f, 0.149f, 0.184f, 1.00f); // #23262F
        c[ImGuiCol_FrameBgHovered]       = ImVec4(0.176f, 0.192f, 0.239f, 1.00f); // #2D313D
        c[ImGuiCol_FrameBgActive]        = ImVec4(0.212f, 0.235f, 0.294f, 1.00f); // #363C4B
        c[ImGuiCol_TitleBg]              = ImVec4(0.055f, 0.059f, 0.075f, 1.00f); // #0E0F13
        c[ImGuiCol_TitleBgActive]        = ImVec4(0.094f, 0.102f, 0.129f, 1.00f); // #181A21
        c[ImGuiCol_MenuBarBg]            = ImVec4(0.059f, 0.063f, 0.078f, 1.00f); // #0F1014
        c[ImGuiCol_ScrollbarBg]          = ImVec4(0.051f, 0.055f, 0.071f, 0.85f);
        c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.200f, 0.220f, 0.275f, 1.00f);
        c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.267f, 0.294f, 0.369f, 1.00f);
        c[ImGuiCol_ScrollbarGrabActive]  = palette::kAccentPrimary;
        c[ImGuiCol_Header]               = ImVec4(0.137f, 0.153f, 0.200f, 1.00f); // #232733
        c[ImGuiCol_HeaderHovered]        = ImVec4(0.176f, 0.200f, 0.267f, 1.00f); // #2D3344
        c[ImGuiCol_HeaderActive]         = ImVec4(0.208f, 0.239f, 0.329f, 1.00f); // #353D54
        c[ImGuiCol_Button]               = ImVec4(0.137f, 0.149f, 0.184f, 1.00f); // #23262F
        c[ImGuiCol_ButtonHovered]        = ImVec4(0.180f, 0.200f, 0.251f, 1.00f); // #2E3340
        c[ImGuiCol_ButtonActive]         = ImVec4(0.220f, 0.251f, 0.322f, 1.00f); // #384052
        c[ImGuiCol_Tab]                  = ImVec4(0.078f, 0.086f, 0.106f, 1.00f); // #14161B
        c[ImGuiCol_TabHovered]           = ImVec4(0.165f, 0.184f, 0.239f, 1.00f); // #2A2F3D
        c[ImGuiCol_TabSelected]          = ImVec4(0.133f, 0.153f, 0.204f, 1.00f); // #222734
        c[ImGuiCol_TabSelectedOverline]  = palette::kAccentPrimary;
        c[ImGuiCol_TabDimmed]            = ImVec4(0.063f, 0.067f, 0.086f, 1.00f); // #101116
        c[ImGuiCol_TabDimmedSelected]    = ImVec4(0.102f, 0.114f, 0.149f, 1.00f); // #1A1D26
        c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.22f, 0.85f, 0.78f, 0.35f);
        c[ImGuiCol_CheckMark]            = palette::kAccentPrimary;
        c[ImGuiCol_SliderGrab]           = palette::kAccentPrimary;
        c[ImGuiCol_SliderGrabActive]     = ImVec4(0.361f, 0.918f, 0.878f, 1.00f); // #5CEAE0
        c[ImGuiCol_Separator]            = ImVec4(0.165f, 0.180f, 0.224f, 0.80f); // #2A2E39
        c[ImGuiCol_SeparatorHovered]     = ImVec4(0.22f, 0.85f, 0.78f, 0.65f);
        c[ImGuiCol_SeparatorActive]      = palette::kAccentPrimary;
        c[ImGuiCol_ResizeGrip]           = ImVec4(0.22f, 0.85f, 0.78f, 0.18f);
        c[ImGuiCol_ResizeGripHovered]    = ImVec4(0.22f, 0.85f, 0.78f, 0.55f);
        c[ImGuiCol_ResizeGripActive]     = palette::kAccentPrimary;
        c[ImGuiCol_DockingPreview]       = ImVec4(0.22f, 0.85f, 0.78f, 0.55f);
        c[ImGuiCol_DockingEmptyBg]       = ImVec4(0.043f, 0.047f, 0.059f, 1.00f); // #0B0C0F
    }

    if (g_dpi_scale > 1.0f) {
        s.ScaleAllSizes(g_dpi_scale);
    }
}

void applyDawDarkTheme(float dpi_scale) {
    applyStudioTheme(StudioTheme::Obsidian, dpi_scale);
}

} // namespace melovio::app
