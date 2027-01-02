#include "dsp/PeakCacheWorker.hpp"
#include "engine/AudioImporter.hpp"
#include "engine/EngineBridge.hpp"
#include "state/ProjectCommands.hpp"
#include "state/ProjectState.hpp"
#include "state/UndoStack.hpp"

#include <wauvio.hpp>

#define MELOVIO_CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #expr); \
    return 1; } } while (0)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <vector>

int main() {
    using namespace melovio;

    // 1. Generate a test WAV using Wauvio-CPP at 44100 Hz and import it at 48000 Hz
    const std::filesystem::path tmp_wav =
        std::filesystem::temp_directory_path() / "melovio_phase2_test.wav";
    {
        wauvio::StereoBuffer wav(44100u);
        for (std::size_t i = 0u; i < wav.L.size(); ++i) {
            const double ph = wauvio::TWO_PI * 440.0 * static_cast<double>(i) / 44100.0;
            const float s = 0.5f * wauvio::osc::wave::sine(ph);
            wav.L[i] = s;
            wav.R[i] = s;
        }
        wauvio::save_wav_stereo(wav, tmp_wav.string(), 44100);
    }

    auto imp = engine::importAudioFile(tmp_wav.string(), 48000u);
    std::error_code ec;
    std::filesystem::remove(tmp_wav, ec);
    MELOVIO_CHECK(imp.ok());
    MELOVIO_CHECK(imp.asset->sample_rate == 48000u);
    MELOVIO_CHECK(imp.asset->numFrames() >= 47990u && imp.asset->numFrames() <= 48010u);

    // 2. Test async PeakCacheWorker multi-LOD computation
    dsp::PeakCacheWorker peak_worker;
    state::Project project;
    project.registerAsset(imp.asset);
    peak_worker.requestPeaks(imp.asset);

    std::shared_ptr<const dsp::WaveformPeaks> peaks;
    for (int attempt = 0; attempt < 200 && !peaks; ++attempt) {
        peaks = peak_worker.getPeaks(imp.asset->id);
        if (!peaks) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    MELOVIO_CHECK(peaks != nullptr);
    MELOVIO_CHECK(!peaks->levels[0].bins.empty());
    MELOVIO_CHECK(peaks->levels[0].bins[0].max_val > 0.45f);

    // 3. Test UndoStack: AddTrack, AddClip, Split, Duplicate, Delete, Undo/Redo
    state::UndoStack undo;
    auto add_tr = std::make_unique<state::AddTrackCommand>(project, state::TrackType::Audio, "Lead");
    const std::uint64_t tr_id = add_tr->createdTrackId();
    undo.pushAndExecute(std::move(add_tr));
    MELOVIO_CHECK(project.tracks.size() == 1u);

    state::Clip clip;
    clip.name = "Sine";
    clip.asset_id = imp.asset->id;
    clip.start_sec = 0.0;
    clip.duration_sec = 1.0;
    clip.fade_in_sec = 0.05;
    clip.fade_out_sec = 0.05;
    auto add_cl = std::make_unique<state::AddClipCommand>(project, tr_id, clip);
    const std::uint64_t cl_id = add_cl->createdClipId();
    undo.pushAndExecute(std::move(add_cl));
    MELOVIO_CHECK(project.tracks[0].clips.size() == 1u);

    // Split at 0.5s
    {
        state::SongEdit edit(project);
        MELOVIO_CHECK(state::splitClips(project, {cl_id}, 0.5).size() == 1u);
        MELOVIO_CHECK(edit.commit(undo, "Split"));
    }
    MELOVIO_CHECK(project.tracks[0].clips.size() == 2u);
    MELOVIO_CHECK(std::fabs(project.tracks[0].clips[0].duration_sec - 0.5) < 1e-6);
    MELOVIO_CHECK(std::fabs(project.tracks[0].clips[1].source_offset_sec - 0.5) < 1e-6);

    // Undo split -> back to 1 clip
    MELOVIO_CHECK(undo.undo());
    MELOVIO_CHECK(project.tracks[0].clips.size() == 1u);
    MELOVIO_CHECK(std::fabs(project.tracks[0].clips[0].duration_sec - 1.0) < 1e-6);

    // Redo split -> 2 clips
    MELOVIO_CHECK(undo.redo());
    MELOVIO_CHECK(project.tracks[0].clips.size() == 2u);

    // Duplicate & Delete
    const std::uint64_t right_id = project.tracks[0].clips[1].id;
    {
        state::SongEdit edit(project);
        const auto cargo = state::copyClips(project, {right_id});
        state::placeClips(project, cargo, state::repeatDistance(project, cargo), 0, true);
        MELOVIO_CHECK(edit.commit(undo, "Duplicate"));
    }
    MELOVIO_CHECK(project.tracks[0].clips.size() == 3u);

    {
        state::SongEdit edit(project);
        state::cutClips(project, {project.selected_clip_id});
        MELOVIO_CHECK(edit.commit(undo, "Delete"));
    }
    MELOVIO_CHECK(project.tracks[0].clips.size() == 2u);

    // 4. Test lock-free EngineBridge multi-track playback & snapshot reclamation
    engine::EngineBridge bridge;
    bridge.prepare(48000u);
    bridge.setMetronomeEnabled(false);
    bridge.syncArrangement(project);
    bridge.play();

    std::vector<float> buf(1024u * 2u, 0.0f);
    bridge.renderBlock(buf.data(), 1024u);
    MELOVIO_CHECK(bridge.telemetry().master_rms_l.load() > 0.02f);

    // Mute track -> re-sync -> old snapshot retired & reclaimed safely
    project.tracks[0].mute = true;
    bridge.syncArrangement(project);
    bridge.renderBlock(buf.data(), 1024u);
    bridge.reclaimRetired();
    MELOVIO_CHECK(bridge.telemetry().master_peak_l.load() < 1e-5f);

    std::printf("ALL PHASE 2 TIMELINE, PEAK CACHE, IMPORTER & ENGINE TESTS PASSED!\n");
    return 0;
}
