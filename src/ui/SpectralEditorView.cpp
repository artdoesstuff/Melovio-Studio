#include "SpectralEditorView.hpp"
#include "../app/Skin.hpp"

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
    if (!ImGui::Begin("Audio Editor###Spectrogram & Waveform Editor")) {
        ImGui::End();
        return;
    }

    std::uint64_t clip_id = 0u;
    const auto asset = clipOnShow(project_, &clip_id);
    if (!asset) {
        const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
        emptyState(at, ImVec2(at.x + room.x, at.y + room.y), "No audio yet", "Add a recording or write some notes, and their sound can be seen and edited here.");
        ImGui::End();
        return;
    }

    // The clip can be chosen here too, without a way back to the Arrange tab.
    const auto label = [this](const melovio::state::Track& t, const melovio::state::Clip& c) {
        const double bar = 60.0 / std::max(1.0, project_.bpm) * 4.0 / std::max(1, project_.time_sig_den) * std::max(1, project_.time_sig_num);
        const std::string where = ", bar " + std::to_string(static_cast<int>(c.start_sec / bar + 1e-6) + 1);
        return t.name + (t.type == melovio::state::TrackType::Audio && c.name != t.name ? ": " + c.name : "") + where;
    };
    std::uint64_t on_track = 0u;
    const auto* shown = project_.findClip(clip_id, &on_track);
    const auto* shown_track = project_.findTrack(on_track);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
    if (ImGui::BeginCombo("Clip", shown && shown_track ? label(*shown_track, *shown).c_str() : "", ImGuiComboFlags_HeightLarge)) {
        std::uint64_t chosen = 0u;
        for (const auto& t : project_.tracks)
            for (const auto& c : t.clips) {
                if (!project_.findAsset(c.asset_id)) continue;
                if (ImGui::Selectable((label(t, c) + "##" + std::to_string(c.id)).c_str(), c.id == clip_id)) chosen = c.id;
            }
        if (chosen != 0u) project_.selectSingleClip(chosen);
        ImGui::EndCombo();
    }
    const std::size_t n = asset->numFrames();
    const double sr = static_cast<double>(std::max<std::uint32_t>(1u, asset->sample_rate));
    const double nyquist = sr * 0.5;
    const double min_f_floor = (spec_settings_.scale == melovio::dsp::FreqScale::Logarithmic) ? 20.0 : 0.0;
    double max_spp = std::max(0.05, static_cast<double>(n) / std::max(64.0, static_cast<double>(last_spec_canvas_w_)));

    if (asset->id != last_spec_asset_id_) {
        last_spec_asset_id_ = asset->id;
        view_start_sample_ = 0.0;
        samples_per_pixel_ = max_spp;
        spec_view_start_sample_ = view_start_sample_;
        spec_samples_per_pixel_ = samples_per_pixel_;
        spec_freq_min_hz_ = min_f_floor;
        spec_freq_max_hz_ = 0.0;
        rendered_spec_start_ = 0u;
        rendered_spec_end_ = n;
        rendered_spec_fmin_ = min_f_floor;
        rendered_spec_fmax_ = nyquist;
        rendered_spec_scale_ = spec_settings_.scale;
        sel_start_ = 0u;
        sel_end_ = n;
        spec_dirty_ = true;
        need_initial_fit_ = true;
    }

    auto& active_spec_start = link_spec_wave_zoom_ ? view_start_sample_ : spec_view_start_sample_;
    auto& active_spec_spp = link_spec_wave_zoom_ ? samples_per_pixel_ : spec_samples_per_pixel_;
    const auto zoomSpecTime = [&](double factor, double focus_ratio) {
        const double focus = active_spec_start + focus_ratio * last_spec_canvas_w_ * active_spec_spp;
        active_spec_spp = std::clamp(active_spec_spp * factor, 0.05, max_spp);
        const double vis = static_cast<double>(last_spec_canvas_w_) * active_spec_spp;
        active_spec_start = std::clamp(focus - focus_ratio * vis, 0.0, std::max(0.0, static_cast<double>(n) - vis));
    };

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
        if (spec_settings_.scale == melovio::dsp::FreqScale::Logarithmic && spec_freq_min_hz_ < 20.0)
            spec_freq_min_hz_ = 20.0;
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
    flow("Link zoom", 12.0f);
    if (ImGui::Checkbox("Link zoom", &link_spec_wave_zoom_)) {
        if (link_spec_wave_zoom_) {
            view_start_sample_ = spec_view_start_sample_;
            samples_per_pixel_ = spec_samples_per_pixel_;
        } else {
            spec_view_start_sample_ = view_start_sample_;
            spec_samples_per_pixel_ = samples_per_pixel_;
        }
    }
    hint("Keep spectrogram and waveform horizontal zoom locked together.");
    flow("Zoom -");
    if (ImGui::Button("Zoom -")) zoomSpecTime(1.5, 0.5);
    flow("Zoom +");
    if (ImGui::Button("Zoom +")) zoomSpecTime(1.0 / 1.5, 0.5);
    flow("Fit");
    if (ImGui::Button("Fit")) {
        active_spec_start = 0.0;
        active_spec_spp = max_spp;
        spec_freq_min_hz_ = min_f_floor;
        spec_freq_max_hz_ = 0.0;
        spec_dirty_ = true;
    }
    hint("Reset spectrogram time and frequency zoom to fit the whole clip.");

    // ---- GPU Spectrogram Interactive Canvas ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float spec_h = std::max(110.0f, avail.y * 0.44f);
    ImGui::BeginChild("##SpecCanvas", ImVec2(avail.x, spec_h), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* spec_dl = ImGui::GetWindowDrawList();
    const ImVec2 sp0 = ImGui::GetCursorScreenPos();
    const ImVec2 ssz = ImGui::GetContentRegionAvail();
    // What shows the whole clip still does when the window gets another size.
    const float wide = std::max(64.0f, ssz.x);
    if (wide != last_spec_canvas_w_ && samples_per_pixel_ >= 0.99 * static_cast<double>(n) / static_cast<double>(last_spec_canvas_w_)) need_initial_fit_ = true;
    last_spec_canvas_w_ = wide;
    const double fit_spp = std::max(0.05, static_cast<double>(n) / static_cast<double>(last_spec_canvas_w_));
    max_spp = fit_spp;
    if (need_initial_fit_) {
        view_start_sample_ = 0.0;
        samples_per_pixel_ = fit_spp;
        spec_view_start_sample_ = 0.0;
        spec_samples_per_pixel_ = fit_spp;
        need_initial_fit_ = false;
    }
    ImGui::InvisibleButton("##SpecInteract", ssz,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);

    const bool spec_hov = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;

    // Helpers to map between normalized Y [0=bottom, 1=top] and frequency Hz
    auto curFMin = [&]() { return std::clamp(spec_freq_min_hz_, min_f_floor, std::max(min_f_floor, nyquist * 0.98)); };
    auto curFMax = [&]() {
        const double flo = curFMin();
        return (spec_freq_max_hz_ > flo && spec_freq_max_hz_ <= nyquist) ? spec_freq_max_hz_ : nyquist;
    };
    const auto yNormToHz = [&](double yn, double flo, double fhi) {
        yn = std::clamp(yn, 0.0, 1.0);
        if (spec_settings_.scale == melovio::dsp::FreqScale::Logarithmic)
            return std::max(20.0, flo) * std::exp(yn * std::log(std::max(1.001, fhi / std::max(20.0, flo))));
        return flo + yn * (fhi - flo);
    };
    const auto hzToYNorm = [&](double hz, double flo, double fhi) {
        if (spec_settings_.scale == melovio::dsp::FreqScale::Logarithmic) {
            const double lf0 = std::log(std::max(20.0, flo));
            const double lf1 = std::log(std::max(20.01, fhi));
            return (std::log(std::max(20.0, hz)) - lf0) / std::max(1e-6, lf1 - lf0);
        }
        return (hz - flo) / std::max(1e-6, fhi - flo);
    };

    if (spec_hov && io.MouseWheel != 0.0f) {
        if (io.KeyCtrl && io.KeyShift) {
            // Vertical frequency zoom around mouse Y
            const double flo = curFMin();
            const double fhi = curFMax();
            const double yn = std::clamp(1.0 - static_cast<double>(mouse.y - sp0.y) / std::max(1.0, static_cast<double>(ssz.y)), 0.0, 1.0);
            const double factor = (io.MouseWheel > 0.0f) ? 0.78 : 1.28;
            if (spec_settings_.scale == melovio::dsp::FreqScale::Logarithmic) {
                const double lf0 = std::log(std::max(20.0, flo));
                const double lf1 = std::log(std::max(20.01, fhi));
                const double lfocus = lf0 + yn * (lf1 - lf0);
                const double lspan = std::clamp((lf1 - lf0) * factor, 0.12, std::log(std::max(20.01, nyquist) / 20.0));
                double nlf0 = lfocus - yn * lspan;
                double nlf1 = nlf0 + lspan;
                const double lmin = std::log(20.0);
                const double lmax = std::log(std::max(20.01, nyquist));
                if (nlf0 < lmin) { nlf0 = lmin; nlf1 = std::min(lmax, nlf0 + lspan); }
                if (nlf1 > lmax) { nlf1 = lmax; nlf0 = std::max(lmin, nlf1 - lspan); }
                spec_freq_min_hz_ = std::exp(nlf0);
                spec_freq_max_hz_ = (nlf1 >= lmax - 1e-4) ? 0.0 : std::exp(nlf1);
            } else {
                const double focus = flo + yn * (fhi - flo);
                const double fspan = std::clamp((fhi - flo) * factor, 80.0, nyquist);
                double nf0 = focus - yn * fspan;
                double nf1 = nf0 + fspan;
                if (nf0 < 0.0) { nf0 = 0.0; nf1 = std::min(nyquist, nf0 + fspan); }
                if (nf1 > nyquist) { nf1 = nyquist; nf0 = std::max(0.0, nf1 - fspan); }
                spec_freq_min_hz_ = nf0;
                spec_freq_max_hz_ = (nf1 >= nyquist - 0.5) ? 0.0 : nf1;
            }
        } else if (io.KeyCtrl) {
            const double focus_ratio = std::clamp(static_cast<double>(mouse.x - sp0.x) / std::max(1.0, static_cast<double>(ssz.x)), 0.0, 1.0);
            zoomSpecTime((io.MouseWheel > 0.0f) ? 0.75 : 1.33, focus_ratio);
        } else {
            const double vis = static_cast<double>(ssz.x) * active_spec_spp;
            active_spec_start = std::clamp(
                active_spec_start - static_cast<double>(io.MouseWheel) * 60.0 * active_spec_spp,
                0.0, std::max(0.0, static_cast<double>(n) - vis));
        }
    }

    // Middle-drag or Alt+Left-drag pans time and frequency
    if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || (io.KeyAlt && ImGui::IsMouseDragging(ImGuiMouseButton_Left)))) {
        const double vis = static_cast<double>(ssz.x) * active_spec_spp;
        active_spec_start = std::clamp(
            active_spec_start - static_cast<double>(io.MouseDelta.x) * active_spec_spp,
            0.0, std::max(0.0, static_cast<double>(n) - vis));
        const double flo = curFMin();
        const double fhi = curFMax();
        const double dy_norm = static_cast<double>(io.MouseDelta.y) / std::max(1.0, static_cast<double>(ssz.y));
        if (spec_settings_.scale == melovio::dsp::FreqScale::Logarithmic && (fhi - flo) < nyquist * 0.99) {
            const double lf0 = std::log(std::max(20.0, flo));
            const double lf1 = std::log(std::max(20.01, fhi));
            const double lspan = lf1 - lf0;
            const double lmin = std::log(20.0);
            const double lmax = std::log(std::max(20.01, nyquist));
            const double nlf0 = std::clamp(lf0 + dy_norm * lspan, lmin, std::max(lmin, lmax - lspan));
            spec_freq_min_hz_ = std::exp(nlf0);
            spec_freq_max_hz_ = (nlf0 + lspan >= lmax - 1e-4) ? 0.0 : std::exp(nlf0 + lspan);
        } else if (spec_settings_.scale == melovio::dsp::FreqScale::Linear && (fhi - flo) < nyquist * 0.99) {
            const double fspan = fhi - flo;
            const double nf0 = std::clamp(flo + dy_norm * fspan, 0.0, std::max(0.0, nyquist - fspan));
            spec_freq_min_hz_ = nf0;
            spec_freq_max_hz_ = (nf0 + fspan >= nyquist - 0.5) ? 0.0 : (nf0 + fspan);
        }
    } else if (!io.KeyAlt && spec_hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        std::size_t s = static_cast<std::size_t>(
            std::clamp(active_spec_start + static_cast<double>(mouse.x - sp0.x) * active_spec_spp,
                       0.0, static_cast<double>(n)));
        if (zero_crossing_snap_) s = melovio::dsp::snapToZeroCrossing(asset->left, s);
        sel_anchor_ = s;
        sel_start_ = s;
        sel_end_ = s;
    } else if (!io.KeyAlt && spec_hov && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        std::size_t s = static_cast<std::size_t>(
            std::clamp(active_spec_start + static_cast<double>(mouse.x - sp0.x) * active_spec_spp,
                       0.0, static_cast<double>(n)));
        if (zero_crossing_snap_) s = melovio::dsp::snapToZeroCrossing(asset->left, s);
        sel_start_ = std::min(sel_anchor_, s);
        sel_end_ = std::max(sel_anchor_, s);
    }

    // Clamp viewport cleanly & compute desired STFT window.
    // Keep `canvas_vis_samples` unclamped so spectrogram UVs, selection overlay, and waveform always share the exact same sample->x scale.
    const double canvas_vis_samples = std::max(1.0, static_cast<double>(ssz.x) * active_spec_spp);
    active_spec_start = std::clamp(active_spec_start, 0.0, std::max(0.0, static_cast<double>(n) - canvas_vis_samples));
    const std::size_t want_s0 = static_cast<std::size_t>(std::floor(active_spec_start));
    const std::size_t want_s1 = std::min(n, std::max(want_s0 + 1u, static_cast<std::size_t>(std::ceil(active_spec_start + canvas_vis_samples))));
    const double want_fmin = curFMin();
    const double want_fmax = curFMax();

    const bool range_changed =
        (want_s0 != req_spec_start_ || want_s1 != req_spec_end_ ||
         std::fabs(want_fmin - req_spec_fmin_) > 1.0 || std::fabs(want_fmax - req_spec_fmax_) > 1.0);
    if (range_changed && !spec_dirty_) {
        if (!spec_zoom_pending_) {
            spec_zoom_pending_ = true;
            spec_zoom_dirty_at_ = std::chrono::steady_clock::now();
        }
    }
    const auto now = std::chrono::steady_clock::now();
    const bool debounce_elapsed = spec_zoom_pending_ && (now - spec_zoom_dirty_at_ >= std::chrono::milliseconds(90));
    if (spec_dirty_ || debounce_elapsed) {
        spec_settings_.start_sample = want_s0;
        spec_settings_.end_sample = want_s1;
        spec_settings_.min_freq_hz = want_fmin;
        spec_settings_.max_freq_hz = (want_fmax >= nyquist - 0.5) ? 0.0 : want_fmax;
        req_spec_start_ = want_s0;
        req_spec_end_ = want_s1;
        req_spec_fmin_ = want_fmin;
        req_spec_fmax_ = want_fmax;
        stft_worker_.request(asset, spec_settings_);
        spec_dirty_ = false;
        spec_zoom_pending_ = false;
    }
    if (auto img = stft_worker_.pollLatest()) {
        if (img->width > 0 && img->height > 0 && !img->rgba.empty()) {
            spec_tex_.uploadRGBA(img->width, img->height, img->rgba.data());
            rendered_spec_start_ = img->start_sample;
            rendered_spec_end_ = img->end_sample;
            rendered_spec_fmin_ = img->min_freq_hz;
            rendered_spec_fmax_ = img->max_freq_hz;
            rendered_spec_scale_ = spec_settings_.scale;
        }
    }

    // Draw spectrogram with instant UV projection relative to last rendered STFT texture
    spec_dl->PushClipRect(sp0, ImVec2(sp0.x + ssz.x, sp0.y + ssz.y), true);
    spec_dl->AddRectFilled(sp0, ImVec2(sp0.x + ssz.x, sp0.y + ssz.y), skin32(10, 10, 14, 255));
    if (spec_tex_.valid() && rendered_spec_end_ > rendered_spec_start_) {
        const double rspan = static_cast<double>(rendered_spec_end_ - rendered_spec_start_);
        const float u0 = static_cast<float>((active_spec_start - static_cast<double>(rendered_spec_start_)) / rspan);
        const float u1 = static_cast<float>((active_spec_start + canvas_vis_samples - static_cast<double>(rendered_spec_start_)) / rspan);
        float v0 = 0.0f;
        float v1 = 1.0f;
        if (rendered_spec_scale_ == spec_settings_.scale && rendered_spec_fmax_ > rendered_spec_fmin_) {
            const double top_yn = hzToYNorm(want_fmax, rendered_spec_fmin_, rendered_spec_fmax_);
            const double bot_yn = hzToYNorm(want_fmin, rendered_spec_fmin_, rendered_spec_fmax_);
            v0 = static_cast<float>(1.0 - top_yn);
            v1 = static_cast<float>(1.0 - bot_yn);
        }
        // Clamp draw rect to valid [0,1] UV bounds so zoomed-out edges stay black instead of smearing
        const float cu0 = std::clamp(u0, 0.0f, 1.0f);
        const float cu1 = std::clamp(u1, 0.0f, 1.0f);
        const float cv0 = std::clamp(v0, 0.0f, 1.0f);
        const float cv1 = std::clamp(v1, 0.0f, 1.0f);
        if (cu1 > cu0 && cv1 > cv0) {
            const float x0 = sp0.x + ((cu0 - u0) / std::max(1e-6f, u1 - u0)) * ssz.x;
            const float x1 = sp0.x + ((cu1 - u0) / std::max(1e-6f, u1 - u0)) * ssz.x;
            const float y0 = sp0.y + ((cv0 - v0) / std::max(1e-6f, v1 - v0)) * ssz.y;
            const float y1 = sp0.y + ((cv1 - v0) / std::max(1e-6f, v1 - v0)) * ssz.y;
            spec_dl->AddImage(static_cast<ImTextureID>(static_cast<std::uintptr_t>(spec_tex_.id())),
                              ImVec2(x0, y0), ImVec2(x1, y1), ImVec2(cu0, cv0), ImVec2(cu1, cv1));
        }
    }

    // Selection highlight overlay on spectrogram
    if (sel_end_ > sel_start_) {
        const float sx0 = sp0.x + static_cast<float>((static_cast<double>(sel_start_) - active_spec_start) / active_spec_spp);
        const float sx1 = sp0.x + static_cast<float>((static_cast<double>(sel_end_) - active_spec_start) / active_spec_spp);
        spec_dl->AddRectFilled(ImVec2(sx0, sp0.y), ImVec2(sx1, sp0.y + ssz.y), skin32(66, 150, 210, 56));
        spec_dl->AddLine(ImVec2(sx0, sp0.y), ImVec2(sx0, sp0.y + ssz.y), skin32(120, 210, 255, 160), 1.0f);
        spec_dl->AddLine(ImVec2(sx1, sp0.y), ImVec2(sx1, sp0.y + ssz.y), skin32(120, 210, 255, 160), 1.0f);
    }

    // Frequency axis labels on left edge
    for (int i = 0; i <= 4; ++i) {
        const double yn = static_cast<double>(i) * 0.25;
        const double hz = yNormToHz(yn, want_fmin, want_fmax);
        const float y = sp0.y + static_cast<float>((1.0 - yn) * ssz.y);
        char lbl[32];
        if (hz >= 1000.0) std::snprintf(lbl, sizeof(lbl), "%.1fkHz", hz / 1000.0);
        else std::snprintf(lbl, sizeof(lbl), "%.0fHz", hz);
        const float ly = std::clamp(y - 7.0f, sp0.y + 2.0f, sp0.y + ssz.y - 16.0f);
        spec_dl->AddLine(ImVec2(sp0.x, y), ImVec2(sp0.x + 6.0f, y), skin32(220, 232, 248, 160), 1.0f);
        spec_dl->AddText(ImVec2(sp0.x + 9.0f, ly), skin32(12, 14, 18, 220), lbl);
        spec_dl->AddText(ImVec2(sp0.x + 8.0f, ly - 1.0f), skin32(225, 235, 248, 220), lbl);
    }

    // HUD readout (time/freq range + zoom hint)
    char spec_hud[192];
    const double shown_end_sec = std::min<double>(static_cast<double>(n), active_spec_start + canvas_vis_samples) / sr;
    std::snprintf(spec_hud, sizeof(spec_hud), "%.2f–%.2fs | %.0f–%.0f Hz | Ctrl+Wheel: zoom | Ctrl+Shift+Wheel: freq | Wheel: pan",
                  active_spec_start / sr, shown_end_sec, want_fmin, want_fmax);
    spec_dl->AddText(ImVec2(sp0.x + 77.0f, sp0.y + 5.0f), skin32(10, 12, 16, 210), spec_hud);
    spec_dl->AddText(ImVec2(sp0.x + 76.0f, sp0.y + 4.0f), skin32(215, 226, 240, 225), spec_hud);

    spec_dl->PopClipRect();
    ImGui::EndChild();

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

    if (hov && io.MouseWheel != 0.0f) {
        if (io.KeyCtrl) {
            const double focus = view_start_sample_ + static_cast<double>(mouse.x - p0.x) * samples_per_pixel_;
            const double factor = (io.MouseWheel > 0.0f) ? 0.75 : 1.33;
            samples_per_pixel_ = std::clamp(samples_per_pixel_ * factor, 0.05, fit_spp);
            const double vis = static_cast<double>(sz.x) * samples_per_pixel_;
            view_start_sample_ = std::clamp(focus - static_cast<double>(mouse.x - p0.x) * samples_per_pixel_,
                                            0.0, std::max(0.0, static_cast<double>(n) - vis));
        } else {
            const double vis = static_cast<double>(sz.x) * samples_per_pixel_;
            view_start_sample_ = std::clamp(
                view_start_sample_ - static_cast<double>(io.MouseWheel) * 60.0 * samples_per_pixel_,
                0.0, std::max(0.0, static_cast<double>(n) - vis));
        }
    }

    // Region selection drag (anchored at mouse-down so dragging left or right behaves smoothly)
    if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        std::size_t s = static_cast<std::size_t>(
            std::clamp(view_start_sample_ + static_cast<double>(mouse.x - p0.x) * samples_per_pixel_,
                       0.0, static_cast<double>(n)));
        if (zero_crossing_snap_) s = melovio::dsp::snapToZeroCrossing(asset->left, s);
        sel_anchor_ = s;
        sel_start_ = s;
        sel_end_ = s;
    } else if (hov && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        std::size_t s = static_cast<std::size_t>(
            std::clamp(view_start_sample_ + static_cast<double>(mouse.x - p0.x) * samples_per_pixel_,
                       0.0, static_cast<double>(n)));
        if (zero_crossing_snap_) s = melovio::dsp::snapToZeroCrossing(asset->left, s);
        sel_start_ = std::min(sel_anchor_, s);
        sel_end_ = std::max(sel_anchor_, s);
    }

    dl->PushClipRect(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), true);
    dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), skin32(15, 17, 22, 255));
    const float mid_y = p0.y + sz.y * 0.5f;
    const float half_h = sz.y * 0.45f;
    dl->AddLine(ImVec2(p0.x, mid_y), ImVec2(p0.x + sz.x, mid_y), skin32(55, 62, 78, 255), 1.0f);

    // Selection highlight
    if (sel_end_ > sel_start_) {
        const float sx0 = p0.x + static_cast<float>((static_cast<double>(sel_start_) - view_start_sample_) / samples_per_pixel_);
        const float sx1 = p0.x + static_cast<float>((static_cast<double>(sel_end_) - view_start_sample_) / samples_per_pixel_);
        dl->AddRectFilled(ImVec2(sx0, p0.y), ImVec2(sx1, p0.y + sz.y), skin32(66, 150, 210, 64));
    }

    // Draw individual sample dots when zoomed in (< 0.5 samples/px), else min/max columns
    if (samples_per_pixel_ <= 0.5) {
        const std::size_t i0 = static_cast<std::size_t>(std::max(0.0, std::floor(view_start_sample_)));
        const std::size_t i1 = std::min(n, static_cast<std::size_t>(std::ceil(view_start_sample_ + sz.x * samples_per_pixel_)) + 1u);
        ImVec2 prev{};
        bool has_prev = false;
        for (std::size_t i = i0; i < i1; ++i) {
            const float x = p0.x + static_cast<float>((static_cast<double>(i) - view_start_sample_) / samples_per_pixel_);
            const float y = mid_y - std::clamp(asset->left[i], -1.0f, 1.0f) * half_h;
            if (has_prev) dl->AddLine(prev, ImVec2(x, y), skin32(84, 214, 206, 230), 1.5f);
            dl->AddCircleFilled(ImVec2(x, y), 2.5f, skin32(238, 248, 255, 255));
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
                        skin32(84, 214, 206, 220), 1.0f);
        }
    }

    char info[128];
    const double rate = std::max(1.0, static_cast<double>(asset->sample_rate));
    std::snprintf(info, sizeof(info), "%.2f s, chosen: %.2f s to %.2f s", static_cast<double>(n) / rate, static_cast<double>(sel_start_) / rate, static_cast<double>(sel_end_) / rate);
    dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 6.0f), skin32(210, 222, 238, 220), info);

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
    if (!ImGui::Begin("Meters###Real-Time Analyzers")) {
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
