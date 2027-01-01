#pragma once

#include "../app/GlTexture2D.hpp"
#include "../app/Studio.hpp"
#include "../dsp/LiveAnalyzers.hpp"
#include "../dsp/StftWorker.hpp"

#include <chrono>
#include <cstdint>
#include <string>

namespace melovio::ui {

/// The audio that the Master tab works on: the selected clip, else the first one of the song.
std::shared_ptr<melovio::state::AudioAsset> clipOnShow(melovio::state::Project& project, std::uint64_t* clip_id = nullptr);

/// Spectrogram, waveform and meters.
class SpectralEditorView {
public:
    SpectralEditorView(melovio::app::Studio& studio,
                       melovio::dsp::StftWorker& stft_worker,
                       melovio::dsp::LiveAnalyzers& live_analyzers);

    /// Releases OpenGL texture before SDL_GL_DestroyContext is called.
    void shutdownGl() { spec_tex_.destroy(); }

    void render();

private:
    void renderSpectrogramAndWaveform();
    void renderLiveAnalyzers();
    void renderEditTools(const melovio::state::AudioAsset& asset, std::uint64_t clip_id);

    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::dsp::StftWorker& stft_worker_;
    melovio::dsp::LiveAnalyzers& live_analyzers_;

    melovio::app::GlTexture2D spec_tex_;
    melovio::dsp::SpectrogramSettings spec_settings_{};
    std::uint64_t last_spec_asset_id_ = 0u;
    bool spec_dirty_ = true;

    // Spectrogram zoom/pan state (linked to waveform time zoom by default)
    bool link_spec_wave_zoom_ = true;
    double spec_view_start_sample_ = 0.0;
    double spec_samples_per_pixel_ = 128.0;
    double spec_freq_min_hz_ = 20.0;
    double spec_freq_max_hz_ = 0.0; // 0 = Nyquist
    std::size_t rendered_spec_start_ = 0u;
    std::size_t rendered_spec_end_ = 0u;
    double rendered_spec_fmin_ = 20.0;
    double rendered_spec_fmax_ = 24000.0;
    melovio::dsp::FreqScale rendered_spec_scale_ = melovio::dsp::FreqScale::Logarithmic;
    std::size_t req_spec_start_ = 0u;
    std::size_t req_spec_end_ = 0u;
    double req_spec_fmin_ = 20.0;
    double req_spec_fmax_ = 0.0;
    bool spec_zoom_pending_ = false;
    std::chrono::steady_clock::time_point spec_zoom_dirty_at_{};
    float last_spec_canvas_w_ = 800.0f;
    bool need_initial_fit_ = true;

    // Sample-accurate waveform view state
    double view_start_sample_ = 0.0;
    double samples_per_pixel_ = 128.0;
    bool zero_crossing_snap_ = true;
    std::size_t sel_anchor_ = 0u;
    std::size_t sel_start_ = 0u;
    std::size_t sel_end_ = 0u;
    float gain_edit_db_ = 0.0f;
};

} // namespace melovio::ui
