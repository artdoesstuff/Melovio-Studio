#include "SpectralEditorView.hpp"

#include "../dsp/SampleUtils.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace melovio::ui {

namespace {
constexpr int kFftSizes[5] = {512, 1024, 2048, 4096, 8192};
constexpr const char* kFftLabels[5] = {"512", "1024", "2048", "4096", "8192"};
constexpr const char* kWinLabels[3] = {"Hann", "Blackman", "Hamming"};
constexpr const char* kScaleLabels[2] = {"Linear", "Logarithmic"};
constexpr const char* kMapLabels[3] = {"Magma", "Viridis", "Grayscale"};
constexpr const char* kMasterPresetLabels[6] = {"Clean", "Warm", "Club", "Loud", "Gentle", "LoFi"};
} // namespace

SpectralEditorView::SpectralEditorView(melovio::state::Project& project,
                                       melovio::engine::EngineBridge& engine,
                                       melovio::dsp::PeakCacheWorker& peak_worker,
                                       melovio::dsp::StftWorker& stft_worker,
                                       melovio::dsp::LiveAnalyzers& live_analyzers)
    : project_(project)
    , engine_(engine)
    , peak_worker_(peak_worker)
    , stft_worker_(stft_worker)
    , live_analyzers_(live_analyzers) {}

std::shared_ptr<melovio::state::AudioAsset> SpectralEditorView::resolveActiveAsset(std::uint64_t* out_clip_id) {
    if (project_.selected_clip_id != 0u) {
        if (auto* c = project_.findClip(project_.selected_clip_id)) {
            if (auto a = project_.findAsset(c->asset_id)) {
                if (out_clip_id) *out_clip_id = c->id;
                return a;
            }
        }
    }
    for (const auto& t : project_.tracks) {
        for (const auto& c : t.clips) {
            if (auto a = project_.findAsset(c.asset_id)) {
                if (out_clip_id) *out_clip_id = c.id;
                return a;
            }
        }
    }
    return nullptr;
}

void SpectralEditorView::commitEditedAsset(std::shared_ptr<melovio::state::AudioAsset> edited,
                                           std::uint64_t clip_id) {
    project_.registerAsset(edited);
    peak_worker_.requestPeaks(edited);
    if (auto* c = project_.findClip(clip_id)) {
        c->asset_id = edited->id;
        c->duration_sec = std::min(c->duration_sec, edited->durationSeconds());
    }
    project_.markDirty();
    spec_dirty_ = true;
}

void SpectralEditorView::render() {
    renderSpectrogramAndWaveform();
    renderLiveAnalyzers();
    renderMasteringConsole();
}

void SpectralEditorView::renderSpectrogramAndWaveform() {
    if (!ImGui::Begin("Spectrogram & Waveform Editor")) {
        ImGui::End();
        return;
    }

    std::uint64_t clip_id = 0u;
    auto asset = resolveActiveAsset(&clip_id);
    if (!asset) {
        ImGui::TextDisabled("Select or import an audio/vocal clip to inspect its spectrogram & waveform.");
        ImGui::End();
        return;
    }

    if (asset->id != last_spec_asset_id_) {
        last_spec_asset_id_ = asset->id;
        view_start_sample_ = 0.0;
        samples_per_pixel_ = std::max(1.0, static_cast<double>(asset->numFrames()) / 800.0);
        sel_start_ = 0u;
        sel_end_ = asset->numFrames();
        spec_dirty_ = true;
    }

    // ---- Spectrogram Controls ----
    int fft_idx = 2;
    for (int i = 0; i < 5; ++i) if (kFftSizes[i] == spec_settings_.fft_size) fft_idx = i;
    ImGui::SetNextItemWidth(76.0f);
    if (ImGui::Combo("FFT", &fft_idx, kFftLabels, 5)) {
        spec_settings_.fft_size = kFftSizes[fft_idx];
        spec_dirty_ = true;
    }
    ImGui::SameLine();
    int win_i = static_cast<int>(spec_settings_.window);
    ImGui::SetNextItemWidth(92.0f);
    if (ImGui::Combo("Win", &win_i, kWinLabels, 3)) {
        spec_settings_.window = static_cast<melovio::dsp::WindowType>(win_i);
        spec_dirty_ = true;
    }
    ImGui::SameLine();
    int sc_i = static_cast<int>(spec_settings_.scale);
    ImGui::SetNextItemWidth(96.0f);
    if (ImGui::Combo("Scale", &sc_i, kScaleLabels, 2)) {
        spec_settings_.scale = static_cast<melovio::dsp::FreqScale>(sc_i);
        spec_dirty_ = true;
    }
    ImGui::SameLine();
    int cm_i = static_cast<int>(spec_settings_.colormap);
    ImGui::SetNextItemWidth(92.0f);
    if (ImGui::Combo("Map", &cm_i, kMapLabels, 3)) {
        spec_settings_.colormap = static_cast<melovio::dsp::ColorMap>(cm_i);
        spec_dirty_ = true;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(64.0f);
    if (ImGui::DragFloat("Floor", &spec_settings_.db_floor, 1.0f, -120.0f, -20.0f, "%.0fdB")) {
        if (spec_settings_.db_floor >= spec_settings_.db_ceil - 6.0f) {
            spec_settings_.db_ceil = std::min(0.0f, spec_settings_.db_floor + 6.0f);
        }
        spec_dirty_ = true;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(64.0f);
    if (ImGui::DragFloat("Ceil", &spec_settings_.db_ceil, 1.0f, -40.0f, 0.0f, "%.0fdB")) {
        if (spec_settings_.db_ceil <= spec_settings_.db_floor + 6.0f) {
            spec_settings_.db_floor = std::max(-120.0f, spec_settings_.db_ceil - 6.0f);
        }
        spec_dirty_ = true;
    }

    if (spec_dirty_) {
        stft_worker_.request(asset, spec_settings_);
        spec_dirty_ = false;
    }
    if (auto img = stft_worker_.pollLatest()) {
        if (img->width > 0 && img->height > 0 && !img->rgba.empty()) {
            spec_tex_.uploadRGBA(img->width, img->height, img->rgba.data());
        }
    }

    // ---- GPU Spectrogram Image ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float spec_h = std::max(110.0f, avail.y * 0.44f);
    if (spec_tex_.valid()) {
        ImGui::Image(static_cast<ImTextureID>(static_cast<std::uintptr_t>(spec_tex_.id())),
                     ImVec2(avail.x, spec_h));
    } else {
        ImGui::Dummy(ImVec2(avail.x, spec_h));
    }

    // ---- Sample-Accurate Editing Utilities Bar ----
    ImGui::Separator();
    ImGui::Checkbox("Zero-X Snap", &zero_crossing_snap_);
    ImGui::SameLine();
    if (ImGui::Button("Normalize")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleNormalize(*copy, sel_start_, sel_end_);
        commitEditedAsset(copy, clip_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reverse")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleReverse(*copy, sel_start_, sel_end_);
        commitEditedAsset(copy, clip_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Invert")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleInvertPhase(*copy, sel_start_, sel_end_);
        commitEditedAsset(copy, clip_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Fade In")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleFade(*copy, sel_start_, sel_end_, true);
        commitEditedAsset(copy, clip_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Fade Out")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleFade(*copy, sel_start_, sel_end_, false);
        commitEditedAsset(copy, clip_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("DC Remove")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleRemoveDcOffset(*copy, sel_start_, sel_end_);
        commitEditedAsset(copy, clip_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Silence")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleSilence(*copy, sel_start_, sel_end_);
        commitEditedAsset(copy, clip_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Trim")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleTrimToRegion(*copy, sel_start_, sel_end_);
        sel_anchor_ = 0u;
        sel_start_ = 0u;
        sel_end_ = copy->numFrames();
        if (auto* c = project_.findClip(clip_id)) {
            c->source_offset_sec = 0.0;
        }
        commitEditedAsset(copy, clip_id);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(68.0f);
    ImGui::DragFloat("##GainDb", &gain_edit_db_, 0.25f, -24.0f, 24.0f, "%+.1fdB");
    ImGui::SameLine();
    if (ImGui::Button("Apply Gain")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        melovio::dsp::sampleApplyGainDb(*copy, sel_start_, sel_end_, gain_edit_db_);
        commitEditedAsset(copy, clip_id);
    }

    // ---- Sample-Accurate Waveform Canvas ----
    const ImVec2 wave_avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##SampleWave", ImVec2(wave_avail.x, std::max(100.0f, wave_avail.y)), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 sz = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##SampleWaveInteract", sz,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);

    const bool hov = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;

    if (hov && io.MouseWheel != 0.0f) {
        if (io.KeyCtrl) {
            const double focus = view_start_sample_ + static_cast<double>(mouse.x - p0.x) * samples_per_pixel_;
            const double factor = (io.MouseWheel > 0.0f) ? 0.75 : 1.33;
            samples_per_pixel_ = std::clamp(samples_per_pixel_ * factor, 0.05,
                                            std::max(1.0, static_cast<double>(asset->numFrames()) / 64.0));
            view_start_sample_ = std::max(0.0, focus - static_cast<double>(mouse.x - p0.x) * samples_per_pixel_);
        } else {
            view_start_sample_ = std::clamp(
                view_start_sample_ - static_cast<double>(io.MouseWheel) * 60.0 * samples_per_pixel_,
                0.0, static_cast<double>(asset->numFrames()));
        }
    }

    // Region selection drag (anchored at mouse-down so dragging left or right behaves smoothly)
    if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        std::size_t s = static_cast<std::size_t>(
            std::clamp(view_start_sample_ + static_cast<double>(mouse.x - p0.x) * samples_per_pixel_,
                       0.0, static_cast<double>(asset->numFrames())));
        if (zero_crossing_snap_) s = melovio::dsp::snapToZeroCrossing(asset->left, s);
        sel_anchor_ = s;
        sel_start_ = s;
        sel_end_ = s;
    } else if (hov && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        std::size_t s = static_cast<std::size_t>(
            std::clamp(view_start_sample_ + static_cast<double>(mouse.x - p0.x) * samples_per_pixel_,
                       0.0, static_cast<double>(asset->numFrames())));
        if (zero_crossing_snap_) s = melovio::dsp::snapToZeroCrossing(asset->left, s);
        sel_start_ = std::min(sel_anchor_, s);
        sel_end_ = std::max(sel_anchor_, s);
    }

    dl->PushClipRect(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), true);
    dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), IM_COL32(15, 17, 22, 255));
    const float mid_y = p0.y + sz.y * 0.5f;
    const float half_h = sz.y * 0.45f;
    dl->AddLine(ImVec2(p0.x, mid_y), ImVec2(p0.x + sz.x, mid_y), IM_COL32(55, 62, 78, 255), 1.0f);

    // Selection highlight
    if (sel_end_ > sel_start_) {
        const float sx0 = p0.x + static_cast<float>((static_cast<double>(sel_start_) - view_start_sample_) / samples_per_pixel_);
        const float sx1 = p0.x + static_cast<float>((static_cast<double>(sel_end_) - view_start_sample_) / samples_per_pixel_);
        dl->AddRectFilled(ImVec2(sx0, p0.y), ImVec2(sx1, p0.y + sz.y), IM_COL32(66, 150, 210, 64));
    }

    // Draw individual sample dots when zoomed in (< 0.5 samples/px), else min/max columns
    const std::size_t n = asset->numFrames();
    if (samples_per_pixel_ <= 0.5) {
        const std::size_t i0 = static_cast<std::size_t>(std::max(0.0, std::floor(view_start_sample_)));
        const std::size_t i1 = std::min(n, static_cast<std::size_t>(std::ceil(view_start_sample_ + sz.x * samples_per_pixel_)) + 1u);
        ImVec2 prev{};
        bool has_prev = false;
        for (std::size_t i = i0; i < i1; ++i) {
            const float x = p0.x + static_cast<float>((static_cast<double>(i) - view_start_sample_) / samples_per_pixel_);
            const float y = mid_y - std::clamp(asset->left[i], -1.0f, 1.0f) * half_h;
            if (has_prev) dl->AddLine(prev, ImVec2(x, y), IM_COL32(84, 214, 206, 230), 1.5f);
            dl->AddCircleFilled(ImVec2(x, y), 2.5f, IM_COL32(238, 248, 255, 255));
            prev = ImVec2(x, y);
            has_prev = true;
        }
    } else {
        for (int px = 0; px < static_cast<int>(sz.x); ++px) {
            const std::size_t s0 = static_cast<std::size_t>(view_start_sample_ + px * samples_per_pixel_);
            const std::size_t s1 = std::min(n, static_cast<std::size_t>(view_start_sample_ + (px + 1) * samples_per_pixel_) + 1u);
            if (s0 >= n) break;
            float mn = 1.0f, mx = -1.0f;
            for (std::size_t i = s0; i < s1; ++i) {
                const float v = asset->left[i];
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
            const float y0 = mid_y - std::clamp(mx, -1.0f, 1.0f) * half_h;
            const float y1 = mid_y - std::clamp(mn, -1.0f, 1.0f) * half_h;
            dl->AddLine(ImVec2(p0.x + static_cast<float>(px), y0),
                        ImVec2(p0.x + static_cast<float>(px), std::max(y0 + 1.0f, y1)),
                        IM_COL32(84, 214, 206, 220), 1.0f);
        }
    }

    char info[128];
    std::snprintf(info, sizeof(info), "%s | %zu samples | Sel: %zu..%zu | %.2f smp/px",
                  asset->display_name.c_str(), n, sel_start_, sel_end_, samples_per_pixel_);
    dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 6.0f), IM_COL32(210, 222, 238, 220), info);

    dl->PopClipRect();
    ImGui::EndChild();
    ImGui::End();
}

void SpectralEditorView::renderLiveAnalyzers() {
    if (!ImGui::Begin("Real-Time Analyzers")) {
        ImGui::End();
        return;
    }

    if (ImGui::BeginTable("##AnalyzerGrid", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        // 1. Live FFT Spectrum
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("Live FFT Spectrum (dB)");
        const auto& spec = live_analyzers_.spectrumDb();
        ImGui::PlotLines("##FFTPlot", spec.data(), static_cast<int>(spec.size() / 2u),
                         0, nullptr, -96.0f, 0.0f, ImVec2(-1.0f, 140.0f));

        // 2. Oscilloscope
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("Oscilloscope (L)");
        const auto& scope = live_analyzers_.scopeL();
        ImGui::PlotLines("##ScopePlot", scope.data(), static_cast<int>(scope.size()),
                         0, nullptr, -1.0f, 1.0f, ImVec2(-1.0f, 140.0f));

        // 3. Stereo Phase Correlation & BS.1770 LUFS
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("Loudness (BS.1770) & Phase");
        ImGui::Text("Momentary:  %6.1f LUFS", live_analyzers_.momentaryLufs());
        ImGui::Text("Short-Term: %6.1f LUFS", live_analyzers_.shortTermLufs());
        ImGui::Text("Integrated: %6.1f LUFS", live_analyzers_.integratedLufs());
        ImGui::Text("Peak:       %6.1f dBFS", live_analyzers_.samplePeakDb());
        if (ImGui::SmallButton("Reset Integrated")) {
            live_analyzers_.resetLoudness();
        }
        ImGui::Spacing();
        const float corr = live_analyzers_.phaseCorrelation();
        ImGui::Text("Phase Correlation: %+.2f", corr);
        ImGui::ProgressBar((corr + 1.0f) * 0.5f, ImVec2(-1.0f, 14.0f), "");

        ImGui::EndTable();
    }

    ImGui::End();
}

void SpectralEditorView::renderMasteringConsole() {
    if (!ImGui::Begin("Mastering Console")) {
        ImGui::End();
        return;
    }

    int preset_i = static_cast<int>(master_settings_.preset);
    if (ImGui::Combo("Master Preset", &preset_i, kMasterPresetLabels, 6)) {
        master_settings_ = wauvio::fx::MasterSettings::for_preset(
            static_cast<wauvio::fx::MasterPreset>(preset_i));
    }

    float target_lufs = static_cast<float>(master_settings_.target_lufs);
    if (ImGui::SliderFloat("Target LUFS", &target_lufs, -24.0f, -6.0f, "%.1f LUFS")) {
        master_settings_.target_lufs = target_lufs;
    }
    float ceil_db = static_cast<float>(master_settings_.ceiling_dbtp);
    if (ImGui::SliderFloat("True-Peak Ceiling", &ceil_db, -3.0f, -0.1f, "%.2f dBTP")) {
        master_settings_.ceiling_dbtp = ceil_db;
    }
    float glue = static_cast<float>(master_settings_.glue);
    if (ImGui::SliderFloat("Bus Glue", &glue, 0.0f, 2.0f, "%.2f")) master_settings_.glue = glue;
    float sat = static_cast<float>(master_settings_.saturation);
    if (ImGui::SliderFloat("Saturation", &sat, 0.0f, 2.0f, "%.2f")) master_settings_.saturation = sat;
    float width = static_cast<float>(master_settings_.width);
    if (ImGui::SliderFloat("Stereo Width", &width, 0.0f, 2.0f, "%.2f")) master_settings_.width = width;
    float tilt = static_cast<float>(master_settings_.tilt_db);
    if (ImGui::SliderFloat("Tilt EQ", &tilt, -6.0f, 6.0f, "%+.1f dB")) master_settings_.tilt_db = tilt;
    ImGui::Checkbox("Bass Mono (<120 Hz)", &master_settings_.bass_mono);

    ImGui::Separator();
    std::uint64_t clip_id = 0u;
    auto asset = resolveActiveAsset(&clip_id);
    ImGui::BeginDisabled(!asset);
    if (ImGui::Button("Measure Loudness")) {
        wauvio::StereoBuffer sb;
        sb.L = asset->left;
        sb.R = asset->right;
        last_loudness_ = wauvio::fx::measure_loudness(sb, static_cast<int>(asset->sample_rate));
        status_msg_ = "Measured loudness for " + asset->display_name;
    }
    ImGui::SameLine();
    if (ImGui::Button("Master Selected Clip")) {
        auto copy = melovio::dsp::cloneAsset(*asset, project_.allocateId());
        wauvio::StereoBuffer sb;
        sb.L = copy->left;
        sb.R = copy->right;
        auto rep = wauvio::fx::master(sb, static_cast<int>(copy->sample_rate), master_settings_);
        last_loudness_ = wauvio::fx::measure_loudness(sb, static_cast<int>(copy->sample_rate));
        copy->left = std::move(sb.L);
        copy->right = std::move(sb.R);
        commitEditedAsset(copy, clip_id);
        status_msg_ = rep.target_reached ? "Mastered (target LUFS reached)" : "Mastered clip";
    }
    ImGui::EndDisabled();

    if (last_loudness_.valid) {
        ImGui::Separator();
        ImGui::Text("Integrated: %.2f LUFS", last_loudness_.integrated_lufs);
        ImGui::Text("LRA:        %.2f LU", last_loudness_.loudness_range_lu);
        ImGui::Text("True Peak:  %.2f dBTP", last_loudness_.true_peak_db);
        ImGui::Text("Sample Pk:  %.2f dBFS", last_loudness_.sample_peak_db);
    }
    if (!status_msg_.empty()) {
        ImGui::TextDisabled("%s", status_msg_.c_str());
    }

    ImGui::End();
}

} // namespace melovio::ui
