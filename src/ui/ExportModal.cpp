#include "ExportModal.hpp"

#include <imgui.h>

#include <cstring>

namespace melovio::ui {

namespace {
constexpr int kBitDepths[3] = {16, 24, 32};
constexpr const char* kBitLabels[3] = {"16-bit PCM WAV", "24-bit PCM WAV", "32-bit Float WAV"};
} // namespace

ExportModal::ExportModal(melovio::state::Project& project,
                         melovio::engine::OfflineExporter& exporter)
    : project_(project), exporter_(exporter) {}

void ExportModal::open(const wauvio::fx::MasterSettings& master_settings) {
    master_settings_ = master_settings;
    should_open_ = true;
}

void ExportModal::setOutputPath(const std::string& path) {
    std::strncpy(path_buf_, path.c_str(), sizeof(path_buf_) - 1u);
    path_buf_[sizeof(path_buf_) - 1u] = '\0';
}

ExportModalActions ExportModal::render() {
    ExportModalActions actions{};
    if (should_open_) {
        ImGui::OpenPopup("Export Audio Mixdown");
        should_open_ = false;
    }

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(500.0f, 260.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("Export Audio Mixdown", nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::SetNextItemWidth(340.0f);
        ImGui::InputText("##ExportPath", path_buf_, sizeof(path_buf_));
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) actions.request_browse_output = true;

        ImGui::Combo("Bit Depth", &bit_depth_idx_, kBitLabels, 3);
        ImGui::Checkbox("Also Export Individual Track Stems", &export_stems_);
        ImGui::Checkbox("Apply Mastering Console Settings", &apply_master_);

        ImGui::Spacing();
        const bool running = exporter_.isRunning();
        ImGui::ProgressBar(exporter_.progress(), ImVec2(-1.0f, 18.0f));
        if (!exporter_.statusText().empty()) {
            ImGui::TextWrapped("%s", exporter_.statusText().c_str());
        }

        ImGui::Spacing();
        ImGui::BeginDisabled(running);
        if (ImGui::Button("Export")) {
            melovio::engine::ExportOptions opts;
            opts.output_path = path_buf_;
            opts.bit_depth = kBitDepths[bit_depth_idx_];
            opts.sample_rate = project_.sample_rate;
            opts.export_stems = export_stems_;
            opts.apply_mastering = apply_master_;
            opts.master_settings = master_settings_;
            exporter_.startExport(project_, opts);
        }
        ImGui::SameLine();
        if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
        ImGui::EndDisabled();

        ImGui::EndPopup();
    }
    return actions;
}

} // namespace melovio::ui
