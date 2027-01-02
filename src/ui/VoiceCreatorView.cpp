#include "VoiceCreatorView.hpp"
#include "../app/Skin.hpp"
#include "VoicebankEulaModal.hpp"
#include "Widgets.hpp"

#include "../voice/VoicebankTools.hpp"
#include <wauvio/vocal/v3.hpp>

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>

namespace melovio::ui {

namespace {
constexpr const char* kVowelNames[5] = {"a (あ)", "i (い)", "u (う)", "e (え)", "o (お)"};
constexpr const char* kFxNames[5] = {"none", "natural", "pop", "intimate", "hall"};
} // namespace

VoiceCreatorView::VoiceCreatorView(melovio::app::Studio& studio, melovio::engine::VocalRenderWorker& vocal_worker,
                                   std::function<void(const std::string&)> apply)
    : studio_(studio)
    , vocal_worker_(vocal_worker)
    , apply_(std::move(apply))
    , voice_(melovio::format::makeMvcFromBase("yune"))
    , retune_(studio) {
    syncBuffersFromVoice();
}

void VoiceCreatorView::syncBuffersFromVoice() {
    auto copyStr = [](char* dst, std::size_t n, const std::string& s) {
        std::strncpy(dst, s.c_str(), n - 1u);
        dst[n - 1u] = '\0';
    };
    copyStr(id_buf_, sizeof(id_buf_), voice_.id);
    copyStr(name_buf_, sizeof(name_buf_), voice_.display_name);
    copyStr(author_buf_, sizeof(author_buf_), voice_.author);
    copyStr(notes_buf_, sizeof(notes_buf_), voice_.notes);
}

void VoiceCreatorView::createCleanVoice() {
    voice_ = melovio::format::makeCleanMvc();
    syncBuffersFromVoice();
    status_msg_ = "Created clean .mvc (scratch-built, no style parameters)";
}

bool VoiceCreatorView::convertWvcFromFile(const std::string& wvc_path) {
    melovio::format::MvcVoice converted;
    std::string err;
    if (!melovio::format::importWvcToMvc(wvc_path, converted, &err)) {
        status_msg_ = "Convert .wvc failed: " + err;
        return false;
    }
    voice_ = std::move(converted);
    syncBuffersFromVoice();
    status_msg_ = "Converted .wvc -> .mvc: " + std::filesystem::path(wvc_path).filename().string();
    return true;
}

bool VoiceCreatorView::loadFromFile(const std::string& path) {
    if (melovio::format::isWvcPath(path)) {
        return convertWvcFromFile(path);
    }
    auto r = melovio::format::loadMvc(path);
    if (!r.ok()) {
        status_msg_ = "Load .mvc failed: " + r.error();
        return false;
    }
    voice_ = r.value();
    syncBuffersFromVoice();
    status_msg_ = "Loaded " + path;
    return true;
}

bool VoiceCreatorView::saveMvcToFile(const std::string& path) {
    auto r = melovio::format::saveMvc(path, voice_);
    if (!r.ok()) {
        status_msg_ = "Save .mvc failed: " + r.error();
        return false;
    }
    status_msg_ = "Saved .mvc: " + path;
    return true;
}

bool VoiceCreatorView::exportWvcToFile(const std::string& path) {
    if (!melovio::format::exportMvcToWvc(path, voice_)) {
        status_msg_ = "Export .wvc failed: " + path;
        return false;
    }
    status_msg_ = "Exported .wvc: " + path;
    return true;
}

/// The track keeps a file of its own for every version of the voice, so changing the voice here later doesn't change
/// songs that already use it.
void VoiceCreatorView::applyToTrack() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec);
    if (char* pref = SDL_GetPrefPath("Melovio", "Studio")) {
        dir = fs::path(reinterpret_cast<const char8_t*>(pref));
        SDL_free(pref);
    }
    dir /= "voices";
    fs::create_directories(dir, ec);
    const fs::path draft = dir / "draft.mvc";
    if (!saveMvcToFile(draft.string())) return;
    std::ifstream in(draft, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    std::string id;
    for (char c : voice_.id) id += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    char tag[24];
    std::snprintf(tag, sizeof(tag), "-%08zx.mvc", std::hash<std::string>{}(bytes) & 0xffffffffu);
    const fs::path file = dir / (id + tag);
    fs::rename(draft, file, ec);
    if (ec) { status_msg_ = "Apply failed: " + ec.message(); return; }
    apply_(file.string());
    status_msg_ = "The vocal track now sings with this voice.";
}

void VoiceCreatorView::render() {
    namespace files = melovio::app::files;
    in_front_ = ImGui::Begin("Voice Creator###Melovio Voice Creator (.mvc)");
    if (!in_front_) {
        ImGui::End();
        return;
    }

    // ---- Top Action Bar ----
    if (ImGui::Button("New Clean .mvc")) {
        createCleanVoice();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Create a blank scratch-built .mvc voice with zero style parameters");
    }

    ImGui::SameLine();
    const auto v3_ids = melovio::format::availableV3VoiceIds();
    const char* derive_preview = !voice_.base_voice_id.empty()
        ? voice_.base_voice_id.c_str()
        : (!voice_.embedded_base_wvc.empty() ? "(from .wvc)" : "(clean)");
    ImGui::SetNextItemWidth(120.0f);
    if (ImGui::BeginCombo("Derive From", derive_preview)) {
        if (ImGui::Selectable("(Clean / No Base)", voice_.base_voice_id.empty() && voice_.embedded_base_wvc.empty())) {
            createCleanVoice();
        }
        for (const auto& vid : v3_ids) {
            if (ImGui::Selectable(vid.c_str(), voice_.base_voice_id == vid)) {
                voice_ = melovio::format::makeMvcFromBase(vid);
                syncBuffersFromVoice();
                status_msg_ = "Derived from " + vid;
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    if (ImGui::Button("Open...")) studio_.dialogs.open({{"Voices", "mvc;wvc"}}, [this](const std::string& p) { loadFromFile(p); });
    hint("Opens a .mvc, or turns a .wvc of Wauvio into one.");
    ImGui::SameLine();
    if (ImGui::Button("Save .mvc...")) studio_.dialogs.save(files::mvc, [this](const std::string& p) { saveMvcToFile(p); }, voice_.display_name);
    ImGui::SameLine();
    if (ImGui::Button("Export .wvc...")) studio_.dialogs.save(files::wvc, [this](const std::string& p) { exportWvcToFile(p); }, voice_.display_name);
    hint("For use in Wauvio.");
    ImGui::SameLine();
    if (primaryButton("Use on the vocal track")) applyToTrack();
    ImGui::SameLine();
    if (ImGui::Button("Voicebank EULA")) open_eula_modal_ = true;

    if (!status_msg_.empty()) {
        const bool is_err = (status_msg_.find("failed") != std::string::npos);
        const ImVec4 col = is_err ? skin4(0.95f, 0.38f, 0.38f, 1.0f) : skin4(0.45f, 0.86f, 0.72f, 1.0f);
        ImGui::TextColored(col, "%s", status_msg_.c_str());
    }

    ImGui::Separator();

    // ---- Live Audition Bar ----
    ImGui::SetNextItemWidth(320.0f);
    ImGui::InputText("Test Phrase", test_lyric_buf_, sizeof(test_lyric_buf_));
    ImGui::SameLine();
    const bool busy = vocal_worker_.isPreviewRendering();
    ImGui::BeginDisabled(busy);
    if (ImGui::Button(busy ? "Synthesizing..." : "Audition Voice")) {
        const auto& tel = studio_.engine.telemetry();
        vocal_worker_.requestVoicePreview(
            voice_, test_lyric_buf_,
            tel.bpm.load(std::memory_order_relaxed),
            tel.sample_rate.load(std::memory_order_relaxed));
        status_msg_ = "Rendering preview...";
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, 12.0f);
    if (voice_.base_voice_id.empty() && voice_.embedded_base_wvc.empty()) {
        ImGui::TextColored(skin4(0.48f, 0.85f, 0.65f, 1.0f),
                           "Made from nothing, %zu styles changed",
                           voice_.style_overrides.size());
    } else if (!voice_.embedded_base_wvc.empty()) {
        ImGui::TextColored(skin4(0.55f, 0.78f, 0.96f, 1.0f),
                           "Made from a .wvc voice, %zu styles changed",
                           voice_.style_overrides.size());
    } else {
        ImGui::TextDisabled("Based on %s (see VOICEBANK_EULA.md)",
                            voice_.base_voice_id.c_str());
    }

    ImGui::Separator();

    // ---- Two-Column Sculptor Layout ----
    if (ImGui::BeginTable("##MvcLayout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableNextColumn();

        if (ImGui::CollapsingHeader("Retune", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::PushID("retune");
            if (retune_.render(voice_)) syncBuffersFromVoice();
            ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("1. Identity & Metadata", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::InputText("Voice ID", id_buf_, sizeof(id_buf_))) voice_.id = id_buf_;
            if (ImGui::InputText("Display Name", name_buf_, sizeof(name_buf_))) voice_.display_name = name_buf_;
            if (ImGui::InputText("Author", author_buf_, sizeof(author_buf_))) voice_.author = author_buf_;
            if (ImGui::InputText("Notes", notes_buf_, sizeof(notes_buf_))) voice_.notes = notes_buf_;
            melovio::ui::sliderFloat("Natural Default", &voice_.natural_amount, 0.0f, 1.0f);
        }

        if (ImGui::CollapsingHeader("2. Vocal Tract & Formants", ImGuiTreeNodeFlags_DefaultOpen)) {
            melovio::ui::sliderFloat("Global Tract Scale", &voice_.model.formant_scale, 0.72f, 1.35f, "%.3f");
            melovio::ui::sliderFloat("F1 Scale (Jaw)", &voice_.model.f1_scale, 0.75f, 1.30f, "%.3f");
            melovio::ui::sliderFloat("F2 Scale (Tongue)", &voice_.model.f2_scale, 0.75f, 1.30f, "%.3f");
            melovio::ui::sliderFloat("F3 Scale (Color)", &voice_.model.f3_scale, 0.75f, 1.30f, "%.3f");
            melovio::ui::sliderFloat("Bandwidth Scale", &voice_.model.bw_scale, 0.50f, 1.80f, "%.2f");
            melovio::ui::sliderFloat("Singer Formant Hz", &voice_.model.singer_formant_hz, 2200.f, 4200.f, "%.0f Hz");
            melovio::ui::sliderFloat("F4 Hz", &voice_.model.f4, 3200.f, 5200.f, "%.0f Hz");
            melovio::ui::sliderFloat("F5 Hz", &voice_.model.f5, 4200.f, 6800.f, "%.0f Hz");
        }

        if (ImGui::CollapsingHeader("3. Glottal Source & Vibrato", ImGuiTreeNodeFlags_DefaultOpen)) {
            melovio::ui::sliderFloat("Rd Base (Tenseness)", &voice_.model.rd_base, 0.45f, 1.80f, "%.2f");
            melovio::ui::sliderFloat("Aspiration Floor", &voice_.model.aspiration, 0.0f, 0.12f, "%.4f");
            melovio::ui::sliderFloat("Tilt Min Hz", &voice_.model.tilt_hz_min, 1200.f, 5000.f, "%.0f Hz");
            melovio::ui::sliderFloat("Tilt Max Hz", &voice_.model.tilt_hz_max, 5000.f, 16000.f, "%.0f Hz");
            melovio::ui::sliderFloat("Synthetic Axis", &voice_.model.synthetic, 0.0f, 1.0f, "%.2f");
            melovio::ui::sliderFloat("Vib Depth (st)", &voice_.model.vib_depth_st, 0.0f, 1.2f, "%.2f");
            melovio::ui::sliderFloat("Vib Rate (Hz)", &voice_.model.vib_rate_hz, 3.5f, 8.5f, "%.2f");
        }

        ImGui::TableNextColumn();

        // ---- Interactive 2D Vowel Formant Space (F2 horizontal, F1 vertical) ----
        ImGui::TextUnformatted("2D Vowel Formant Space (F1 vs F2)");
        const auto resolved = melovio::format::resolveMvcToProfile(voice_);
        const ImVec2 plot_sz(ImGui::GetContentRegionAvail().x, 190.0f);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, ImVec2(p0.x + plot_sz.x, p0.y + plot_sz.y), skin32(16, 19, 25, 255), 4.0f);
        dl->AddRect(p0, ImVec2(p0.x + plot_sz.x, p0.y + plot_sz.y), skin32(55, 62, 78, 255), 4.0f);

        auto toPlot = [&](float f1, float f2) -> ImVec2 {
            const float nx = 1.0f - std::clamp((f2 - 600.f) / 2400.f, 0.0f, 1.0f);
            const float ny = std::clamp((f1 - 200.f) / 900.f, 0.0f, 1.0f);
            return ImVec2(p0.x + 16.f + nx * (plot_sz.x - 32.f), p0.y + 16.f + ny * (plot_sz.y - 32.f));
        };

        ImVec2 pts[5];
        for (int v = 0; v < 5; ++v) {
            pts[v] = toPlot(resolved.model.vowel[v].f1, resolved.model.vowel[v].f2);
        }
        // Connect vowel polygon i-e-a-o-u-i
        static constexpr int kOrder[6] = {1, 3, 0, 4, 2, 1};
        for (int k = 0; k < 5; ++k) {
            dl->AddLine(pts[kOrder[k]], pts[kOrder[k + 1]], skin32(82, 188, 212, 180), 1.8f);
        }
        for (int v = 0; v < 5; ++v) {
            dl->AddCircleFilled(pts[v], 6.0f, skin32(236, 102, 158, 255));
            char lbl[48];
            std::snprintf(lbl, sizeof(lbl), "%s %.0f/%.0f", kVowelNames[v],
                          resolved.model.vowel[v].f1, resolved.model.vowel[v].f2);
            const float label_w = ImGui::CalcTextSize(lbl).x;
            const float label_x = pts[v].x + 8.f + label_w > p0.x + plot_sz.x ? pts[v].x - 8.f - label_w : pts[v].x + 8.f;
            dl->AddText(ImVec2(label_x, pts[v].y - 7.f), skin32(230, 238, 250, 255), lbl);
        }
        ImGui::Dummy(plot_sz);

        if (ImGui::CollapsingHeader("4. Default Style Overrides", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (!voice_.style_overrides.empty()) {
                if (ImGui::SmallButton("Clear All Style Overrides")) {
                    voice_.style_overrides.clear();
                    status_msg_ = "All styles are as they were";
                }
            }
            auto styleSlider = [&](const char* label, const char* key, float lo, float hi, float def_val) {
                float v = voice_.style_overrides.count(key) ? voice_.style_overrides[key] : def_val;
                if (melovio::ui::sliderFloat(label, &v, lo, hi, "%.2f")) {
                    voice_.style_overrides[key] = v;
                }
            };
            styleSlider("Brightness", "brightness", 0.0f, 1.0f, 0.5f);
            styleSlider("Breathiness", "breathiness", 0.0f, 1.0f, 0.0f);
            styleSlider("Tension", "tension", 0.0f, 1.0f, 0.5f);
            styleSlider("Power", "power", 0.0f, 1.0f, 0.5f);
            styleSlider("Resonance", "resonance", 0.0f, 1.0f, 0.5f);
            styleSlider("Femininity", "femininity", 0.0f, 1.0f, 0.5f);
            styleSlider("Formant Shift (st)", "formant_shift", -6.0f, 6.0f, 0.0f);
            styleSlider("Growl", "growl", 0.0f, 1.0f, 0.0f);
            styleSlider("Vocal Fry", "fry", 0.0f, 1.0f, 0.0f);
            styleSlider("Air", "air", 0.0f, 1.0f, 0.0f);
            styleSlider("Register", "reg", 0.0f, 1.0f, 0.5f);
        }

        if (ImGui::CollapsingHeader("5. Default Post Stage (Mic + Vocal FX)")) {
            int fx_i = 0;
            for (int i = 0; i < 5; ++i) {
                if (voice_.post.vocal_fx_preset == kFxNames[i]) fx_i = i;
            }
            if (ImGui::Combo("Default Vocal FX", &fx_i, kFxNames, 5)) {
                voice_.post.vocal_fx_preset = kFxNames[fx_i];
            }
            melovio::ui::sliderFloat("Mic Proximity", &voice_.post.mic_proximity, 0.0f, 1.0f);
            melovio::ui::sliderFloat("Mic Air", &voice_.post.mic_air, 0.0f, 1.0f);
            melovio::ui::sliderFloat("Mic De-Ess", &voice_.post.mic_de_ess, 0.0f, 1.0f);
            melovio::ui::sliderFloat("Mic Mouth Noise", &voice_.post.mic_mouth_noise, 0.0f, 1.0f);
        }

        ImGui::EndTable();
    }

    renderVoicebankEulaModal("Voicebank EULA (Voice Creator)", open_eula_modal_, cached_eula_text_);

    ImGui::End();
}

} // namespace melovio::ui
