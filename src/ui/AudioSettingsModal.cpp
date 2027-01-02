#include "AudioSettingsModal.hpp"
#include "../app/Skin.hpp"

#include <imgui.h>

namespace melovio::ui {

namespace {
constexpr int kSampleRates[4] = {44100, 48000, 88200, 96000};
constexpr const char* kSampleRateLabels[4] = {"44100 Hz", "48000 Hz", "88200 Hz", "96000 Hz"};
constexpr int kBufferSizes[5] = {64, 128, 256, 512, 1024};
constexpr const char* kBufferSizeLabels[5] = {"64 frames", "128 frames", "256 frames", "512 frames", "1024 frames"};
} // namespace

AudioSettingsModal::AudioSettingsModal(melovio::engine::AudioDeviceSDL3& audio, melovio::engine::EngineBridge& engine)
    : audio_(audio), engine_(engine) {}

void AudioSettingsModal::open() {
    audio_.refreshDeviceLists();
    const auto& cfg = audio_.activeConfig();

    selected_output_idx_ = 0;
    const auto& outs = audio_.outputDevices();
    for (int i = 0; i < static_cast<int>(outs.size()); ++i) {
        if (outs[static_cast<std::size_t>(i)].id == cfg.output_device_id) {
            selected_output_idx_ = i;
            break;
        }
    }

    selected_input_idx_ = 0;
    const auto& ins = audio_.inputDevices();
    for (int i = 0; i < static_cast<int>(ins.size()); ++i) {
        if (ins[static_cast<std::size_t>(i)].id == cfg.input_device_id) {
            selected_input_idx_ = i;
            break;
        }
    }

    for (int i = 0; i < 4; ++i) {
        if (kSampleRates[i] == cfg.sample_rate) sample_rate_idx_ = i;
    }
    for (int i = 0; i < 5; ++i) {
        if (kBufferSizes[i] == cfg.buffer_frames) buffer_size_idx_ = i;
    }

    should_open_ = true;
}

void AudioSettingsModal::render() {
    if (should_open_) {
        ImGui::OpenPopup("Audio Device Settings");
        should_open_ = false;
    }

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480.0f, 300.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("Audio Device Settings", nullptr, ImGuiWindowFlags_NoResize)) {
        const auto& outs = audio_.outputDevices();
        const auto& ins = audio_.inputDevices();

        if (!outs.empty()) {
            const char* preview = outs[static_cast<std::size_t>(selected_output_idx_)].name.c_str();
            if (ImGui::BeginCombo("Output Device", preview)) {
                for (int i = 0; i < static_cast<int>(outs.size()); ++i) {
                    const bool is_sel = (i == selected_output_idx_);
                    if (ImGui::Selectable((outs[static_cast<std::size_t>(i)].name + "##" + std::to_string(i)).c_str(), is_sel)) {
                        selected_output_idx_ = i;
                    }
                    if (is_sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }

        if (!ins.empty()) {
            const char* preview = ins[static_cast<std::size_t>(selected_input_idx_)].name.c_str();
            if (ImGui::BeginCombo("Input Device", preview)) {
                for (int i = 0; i < static_cast<int>(ins.size()); ++i) {
                    const bool is_sel = (i == selected_input_idx_);
                    if (ImGui::Selectable((ins[static_cast<std::size_t>(i)].name + "##" + std::to_string(i)).c_str(), is_sel)) {
                        selected_input_idx_ = i;
                    }
                    if (is_sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }

        ImGui::Combo("Sample Rate", &sample_rate_idx_, kSampleRateLabels, 4);
        ImGui::Combo("Buffer Size", &buffer_size_idx_, kBufferSizeLabels, 5);

        ImGui::Spacing();
        const auto& active = audio_.activeConfig();
        const double latency_ms =
            (active.sample_rate > 0)
                ? (static_cast<double>(active.buffer_frames) * 1000.0 / active.sample_rate)
                : 0.0;
        ImGui::Text("Status: %s (%d Hz, %d frames, ~%.1f ms)",
                    audio_.isOpen() ? "Running" : "Stopped",
                    active.sample_rate, active.buffer_frames, latency_ms);

        if (!audio_.lastError().empty()) {
            ImGui::TextColored(skin4(0.95f, 0.38f, 0.38f, 1.0f),
                               "Error: %s", audio_.lastError().c_str());
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::Button("Refresh Devices")) {
            audio_.refreshDeviceLists();
            selected_output_idx_ = 0;
            selected_input_idx_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("Apply")) {
            melovio::engine::AudioConfig cfg;
            if (!outs.empty()) {
                cfg.output_device_id = outs[static_cast<std::size_t>(selected_output_idx_)].id;
            }
            if (!ins.empty()) {
                cfg.input_device_id = ins[static_cast<std::size_t>(selected_input_idx_)].id;
            }
            cfg.sample_rate = kSampleRates[sample_rate_idx_];
            cfg.buffer_frames = kBufferSizes[buffer_size_idx_];
            audio_.open(cfg);
        }
        ImGui::SameLine();
        if (ImGui::Button(test_tone_ ? "Stop the test tone" : "Play a test tone")) engine_.setTestToneEnabled(test_tone_ = !test_tone_);
        ImGui::SameLine();
        if (ImGui::Button("Close")) {
            if (test_tone_) engine_.setTestToneEnabled(test_tone_ = false);
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
}

} // namespace melovio::ui
