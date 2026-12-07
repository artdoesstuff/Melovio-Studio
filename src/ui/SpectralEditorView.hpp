#pragma once

#include "../app/GlTexture2D.hpp"
#include "../dsp/LiveAnalyzers.hpp"
#include "../dsp/PeakCacheWorker.hpp"
#include "../dsp/StftWorker.hpp"
#include "../engine/EngineBridge.hpp"
#include "../state/ProjectState.hpp"

#include <wauvio/fx/mastering/master.hpp>

#include <cstdint>
#include <string>

namespace melovio::ui {

class SpectralEditorView {
public:
    SpectralEditorView(melovio::state::Project& project,
                       melovio::engine::EngineBridge& engine,
                       melovio::dsp::PeakCacheWorker& peak_worker,
                       melovio::dsp::StftWorker& stft_worker,
                       melovio::dsp::LiveAnalyzers& live_analyzers);

    /// Releases OpenGL texture before SDL_GL_DestroyContext is called.
    void shutdownGl() { spec_tex_.destroy(); }

    void render();

    const wauvio::fx::MasterSettings& masterSettings() const noexcept { return master_settings_; }
    wauvio::fx::MasterSettings& masterSettings() noexcept { return master_settings_; }

private:
    void renderSpectrogramAndWaveform();
    void renderLiveAnalyzers();
    void renderMasteringConsole();
    std::shared_ptr<melovio::state::AudioAsset> resolveActiveAsset(std::uint64_t* out_clip_id = nullptr);
    void commitEditedAsset(std::shared_ptr<melovio::state::AudioAsset> edited, std::uint64_t clip_id);

    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;
    melovio::dsp::PeakCacheWorker& peak_worker_;
    melovio::dsp::StftWorker& stft_worker_;
    melovio::dsp::LiveAnalyzers& live_analyzers_;

    melovio::app::GlTexture2D spec_tex_;
    melovio::dsp::SpectrogramSettings spec_settings_{};
    std::uint64_t last_spec_asset_id_ = 0u;
    bool spec_dirty_ = true;

    // Sample-accurate waveform view state
    double view_start_sample_ = 0.0;
    double samples_per_pixel_ = 128.0;
    bool zero_crossing_snap_ = true;
    std::size_t sel_anchor_ = 0u;
    std::size_t sel_start_ = 0u;
    std::size_t sel_end_ = 0u;
    float gain_edit_db_ = 0.0f;

    // Mastering Console state
    wauvio::fx::MasterSettings master_settings_ = wauvio::fx::MasterSettings::for_preset(wauvio::fx::MasterPreset::Clean);
    wauvio::fx::LoudnessReport last_loudness_{};
    std::string status_msg_;
};

} // namespace melovio::ui
