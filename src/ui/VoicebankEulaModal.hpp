#pragma once

#include <imgui.h>
#include "../app/Skin.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace melovio::ui {

/// Loads VOICEBANK_EULA.md from common runtime paths, or falls back to a concise embedded notice.
inline std::string loadVoicebankEulaText() {
    namespace fs = std::filesystem;
    const fs::path candidates[] = {
        fs::path("VOICEBANK_EULA.md"),
        fs::path("third_party") / "wauvio" / "VOICEBANK_EULA.md",
        fs::path("voicebanks") / "VOICEBANK_EULA.md",
        fs::path("..") / "VOICEBANK_EULA.md",
        fs::path("..") / "third_party" / "wauvio" / "VOICEBANK_EULA.md"
    };
    for (const auto& p : candidates) {
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) {
            std::ifstream ifs(p, std::ios::binary);
            if (ifs) {
                std::ostringstream oss;
                oss << ifs.rdbuf();
                std::string text = oss.str();
                if (!text.empty()) return text;
            }
        }
    }

    return
        "# Wauvio Official Voicebank End-User License Agreement (EULA)\n\n"
        "IMPORTANT - SEPARATE LICENSING TERMS:\n"
        "The GNU General Public License v3.0 (LICENSE) applies ONLY to engine source code,\n"
        "libraries, documentation, and build tools. It does NOT apply to official voicebanks.\n\n"
        "All official Wauvio / Yune voicebanks across all formats and generations\n"
        "(.wvc, .wvb, .mvc, Yune V2/V3/V4, and associated character identities: Yune, Akari,\n"
        "Itsuki, Koharu, Mio, Reiha, Yune-Old) are proprietary assets licensed under VOICEBANK_EULA.md.\n\n"
        "Summary of Key Terms:\n"
        "- Commercial Audio Allowed (Individuals & Studios): Royalty-free commercial release\n"
        "  of finished audio works rendered through an Authorized Runtime (official Wauvio-CPP /\n"
        "  Melovio-Studio builds or compliant local apps linking unmodified Wauvio-CPP).\n"
        "- Custom Derivative Voicebanks: Allowed strictly to create standalone custom voicebanks\n"
        "  under the same EULA terms with clear unofficial attribution and VOICEBANK_EULA.md included.\n"
        "- Original Scratch-Built Voicebanks: Clean voicebanks created from scratch without\n"
        "  official voicebank data are NOT governed by this EULA.\n"
        "- Prohibited: AI/ML training or dataset extraction, extracting/reverse-engineering\n"
        "  underlying acoustic/spectral data, running in unauthorized forks/engines or hosted\n"
        "  cloud/SaaS services, or redistributing official voicebanks without permission.\n\n"
        "See VOICEBANK_EULA.md in the repository or release archive for the full legal text.\n";
}

/// Renders the shared Voicebank EULA popup modal when open_requested is triggered.
inline void renderVoicebankEulaModal(const char* popup_id, bool& open_requested, std::string& cached_text) {
    if (open_requested) {
        if (cached_text.empty()) cached_text = loadVoicebankEulaText();
        ImGui::OpenPopup(popup_id);
        open_requested = false;
    }

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(720.0f, 520.0f), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(popup_id, nullptr, ImGuiWindowFlags_None)) {
        ImGui::TextColored(skin4(0.95f, 0.78f, 0.38f, 1.0f),
                           "Wauvio / Melovio Official Voicebank EULA (.wvb / .wvc / .mvc)");
        ImGui::TextDisabled("GPL-3.0 applies to engine code only. Official voicebanks are governed by VOICEBANK_EULA.md.");
        ImGui::Separator();

        const float footer_h = ImGui::GetFrameHeightWithSpacing() + 8.0f;
        if (ImGui::BeginChild("##EulaScroll", ImVec2(0.0f, -footer_h), true)) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(cached_text.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::EndChild();

        ImGui::Separator();
        if (ImGui::Button("Close", ImVec2(120.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace melovio::ui
