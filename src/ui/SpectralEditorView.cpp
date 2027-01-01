#include "SpectralEditorView.hpp"

#include "Widgets.hpp"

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
} // namespace

std::shared_ptr<melovio::state::AudioAsset> clipOnShow(melovio::state::Project& project, std::uint64_t* clip_id) {
    const auto take = [&](const melovio::state::Clip& c) {
        auto a = project.findAsset(c.asset_id);
        if (a && clip_id) *clip_id = c.id;
        return a;
    };
    if (const auto* c = project.findClip(project.selected_clip_id))
        if (auto a = take(*c)) return a;
    for (const auto& t : project.tracks)
        for (const auto& c : t.clips)
            if (auto a = take(c)) return a;
    return nullptr;
}

SpectralEditorView::SpectralEditorView(melovio::app::Studio& studio,
                                       melovio::dsp::StftWorker& stft_worker,
                                       melovio::dsp::LiveAnalyzers& live_analyzers)
    : studio_(studio)
    , project_(studio.project)
    , stft_worker_(stft_worker)
    , live_analyzers_(live_analyzers) {}

void SpectralEditorView::render() {
    renderSpectrogramAndWaveform();
    renderLiveAnalyzers();
}

void SpectralEditorView::renderSpectrogramAndWaveform() {
    if (!ImGui::Begin("Spectrogram & Waveform Editor")) {
        ImGui::End();
        return;
    }

    std::uint64_t clip_id = 0u;
    const auto asset = clipOnShow(project_, &clip_id);
    if (!asset) {
        ImGui::TextDisabled("Select a clip on the Arrange tab to see and edit its audio here.");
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
    renderEditTools(*asset, clip_id);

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

void SpectralEditorView::renderEditTools(const melovio::state::AudioAsset& asset, std::uint64_t clip_id) {
    std::uint64_t track_id = 0u;
    const auto* clip = project_.findClip(clip_id, &track_id);
    const auto* track = project_.findTrack(track_id);
    if (!clip || !track) return;

    // The audio of a vocal or MIDI track is written anew whenever its notes change, so only a copy of it can be edited.
    if (track->type != melovio::state::TrackType::Audio) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("This audio follows the notes of \"%s\".", track->name.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Make an audio copy to edit")) {
            const double start = clip->start_sec;
            auto copy = melovio::dsp::cloneAsset(asset, project_.allocateId());
            copy->display_name += " (audio)";
            studio_.place(copy, start);
            studio_.say("The copy is on an audio track. Mute the first track to hear only the copy.");
        }
        return;
    }

    ImGui::Checkbox("Snap to zero", &zero_crossing_snap_);
    hint("Places the ends of the selection where the wave crosses zero, so cuts don't click.");

    const auto edit = [&](const char* label, const char* help, const auto& change) {
        flow(label);
        const bool pressed = ImGui::Button(label);
        hint(help);
        if (!pressed) return;
        auto copy = melovio::dsp::cloneAsset(asset, project_.allocateId());
        change(*copy);
        copy->modified_in_memory = true;
        project_.registerAsset(copy);
        studio_.peaks.requestPeaks(copy);
        auto after = *clip;
        after.asset_id = copy->id;
        if (copy->numFrames() == asset.numFrames()) {
            last_spec_asset_id_ = copy->id;   // keeps the selection
        } else {
            // Trimmed: what is left stays where it was heard.
            const double cut = static_cast<double>(sel_start_) / asset.sample_rate;
            after.start_sec = std::max(0.0, clip->start_sec + cut - clip->source_offset_sec);
            after.source_offset_sec = 0.0;
            after.duration_sec = std::max(0.01, copy->durationSeconds());
        }
        studio_.undo.pushAndExecute(std::make_unique<melovio::state::ModifyClipCommand>(project_, track_id, track_id, *clip, after, label));
        clip = project_.findClip(clip_id);
        spec_dirty_ = true;
    };
    edit("Normalize", "Makes the selection as loud as it goes without clipping.", [&](auto& a) { melovio::dsp::sampleNormalize(a, sel_start_, sel_end_); });
    edit("Reverse", "Plays the selection backwards.", [&](auto& a) { melovio::dsp::sampleReverse(a, sel_start_, sel_end_); });
    edit("Invert", "Turns the wave upside down.", [&](auto& a) { melovio::dsp::sampleInvertPhase(a, sel_start_, sel_end_); });
    edit("Fade in", "", [&](auto& a) { melovio::dsp::sampleFade(a, sel_start_, sel_end_, true); });
    edit("Fade out", "", [&](auto& a) { melovio::dsp::sampleFade(a, sel_start_, sel_end_, false); });
    edit("Remove DC", "Centres a wave that sits above or below zero.", [&](auto& a) { melovio::dsp::sampleRemoveDcOffset(a, sel_start_, sel_end_); });
    edit("Silence", "", [&](auto& a) { melovio::dsp::sampleSilence(a, sel_start_, sel_end_); });
    edit("Trim", "Keeps only the selection.", [&](auto& a) { melovio::dsp::sampleTrimToRegion(a, sel_start_, sel_end_); });
    flow("Gain +00.0 dB");
    ImGui::SetNextItemWidth(68.0f);
    ImGui::DragFloat("##GainDb", &gain_edit_db_, 0.25f, -24.0f, 24.0f, "%+.1f dB");
    edit("Apply gain", "", [&](auto& a) { melovio::dsp::sampleApplyGainDb(a, sel_start_, sel_end_, gain_edit_db_); });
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

} // namespace melovio::ui
