#pragma once

#include "FxState.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace melovio::state {

enum class TrackType : std::uint8_t {
    Audio = 0,
    VocalSynth,
    Midi
};

inline const char* trackTypeName(TrackType t) noexcept {
    switch (t) {
        case TrackType::Audio:      return "Audio";
        case TrackType::VocalSynth: return "Vocal Synth";
        case TrackType::Midi:       return "MIDI";
    }
    return "Audio";
}

/// Decoded or synthesized stereo audio buffer shared across UI, PeakCache, and Engine.
struct AudioAsset {
    std::uint64_t id = 0;
    std::string source_path;
    std::string display_name;
    std::uint32_t sample_rate = 48000;
    std::vector<float> left;
    std::vector<float> right;
    bool modified_in_memory = false; ///< True if destructively edited in Sample Editor (needs embedding in .mvp)

    std::size_t numFrames() const noexcept { return left.size(); }
    double durationSeconds() const noexcept {
        return (sample_rate > 0u) ? (static_cast<double>(left.size()) / static_cast<double>(sample_rate)) : 0.0;
    }
};

struct Clip {
    std::uint64_t id = 0;
    std::string name;
    std::uint64_t asset_id = 0;
    double start_sec = 0.0;
    double duration_sec = 4.0;
    double source_offset_sec = 0.0;
    double fade_in_sec = 0.0;
    double fade_out_sec = 0.0;
    float gain = 1.0f;
    bool selected = false;
};

/// Single vocal note on a Yune Vocal Synth track.
struct VocalNoteData {
    std::uint64_t id = 0;
    double start_sec = 0.0;
    double duration_sec = 0.5;
    int midi_note = 69;                 ///< A4
    std::string lyric = "あ";            ///< Kana, Romaji, Kanji, IPA, or <event> tag
    float velocity = 0.78f;

    std::string ornament;               ///< "", fall, doit, shakuri, scoop_in, kobushi, turn, trill, mordent
    float ornament_depth = 1.0f;

    float vibrato_depth = -1.0f;        ///< <0 = voice default
    float vibrato_rate = -1.0f;
    float vibrato_delay = -1.0f;
    float vibrato_fade = -1.0f;
    float portamento = 0.06f;

    bool speech_mode = false;           ///< Render via Singer::say()
    std::string speech_kind = "statement";
    int speech_accent = -1;             ///< Tokyo pitch-accent nucleus (-1 = none)

    std::vector<std::pair<double, double>> pitch_bend; ///< Relative seconds -> semitones
};

/// Complete Yune vocal synthesis parameters + score owned by a VocalSynth Track.
struct VocalTrackData {
    static constexpr std::size_t kNumExprChannels = 13u; // Matches wauvio::vocal::v3::Ch::N

    int vocal_generation = 3;            ///< 1 = Yune V1, 2 = Yune V2, 3 = Yune V3, 4 = Yune V4 (.wvb)
    std::string voice_id = "yune";
    std::string external_voicebank_path; ///< Optional .wvb, .mvc, or .wvc path (overrides voice_id when non-empty)
    std::string persona_name = "Normal";
    float persona_amount = 1.0f;
    float natural_amount = 0.6f;
    bool auto_expression = true;
    bool humanize_on = false;

    std::string vocal_fx_preset = "natural"; ///< none, natural, pop, intimate, hall
    float mic_proximity = 0.0f;
    float mic_air = 0.0f;
    float mic_de_ess = 0.0f;
    float mic_mouth_noise = 0.0f;

    int ensemble_doubles = 0;
    int ensemble_harmony_semitones = 0;
    float ensemble_harmony_gain = 0.55f;

    std::vector<VocalNoteData> notes;
    std::vector<std::pair<double, double>> phrase_pitch_curve; ///< Absolute seconds -> semitones
    std::array<std::vector<std::pair<double, double>>, kNumExprChannels> expr_lanes;

    std::uint64_t content_version = 1u;
    std::uint64_t rendered_version = 0u;
    std::uint64_t rendered_asset_id = 0u;
    std::vector<std::string> last_diagnostics;
};

/// Single MIDI note on an Instrument/SF2 MIDI track.
struct MidiNoteData {
    std::uint64_t id = 0;
    double start_sec = 0.0;
    double duration_sec = 0.5;
    int midi_note = 60;
    float velocity = 0.8f;
};

/// Instrument/SF2 MIDI track score & synth binding.
struct MidiTrackData {
    std::string instrument_name = "AcousticGrandPiano";
    std::string sf2_path;
    int sf2_bank = 0;
    int sf2_program = 0;
    std::vector<MidiNoteData> notes;

    std::uint64_t content_version = 1u;
    std::uint64_t rendered_version = 0u;
    std::uint64_t rendered_asset_id = 0u;
};

struct Track {
    std::uint64_t id = 0;
    std::string name;
    TrackType type = TrackType::Audio;
    std::array<float, 4> color = {0.26f, 0.58f, 0.78f, 1.0f};
    float gain = 0.85f;
    float pan = 0.0f;
    bool mute = false;
    bool solo = false;
    bool record_arm = false;
    float send_reverb = 0.0f;
    float send_delay = 0.0f;
    std::vector<Clip> clips;
    std::vector<FxSlotState> fx_chain;
    VocalTrackData vocal;
    MidiTrackData midi;
};

/// Linked MASL animation script metadata persisted in .mvp (animation script itself lives in .masl file).
struct MaslAnimationState {
    std::string script_path;
    bool enabled = true;
    double time_offset_sec = 0.0;
    int preview_width = 1280;
    int preview_height = 720;
};

inline std::array<float, 4> defaultColorForTrackType(TrackType t, std::size_t index) noexcept {
    switch (t) {
        case TrackType::Audio: {
            static constexpr std::array<std::array<float, 4>, 4> kAudio = {{
                {0.24f, 0.58f, 0.82f, 1.0f},
                {0.22f, 0.68f, 0.64f, 1.0f},
                {0.34f, 0.54f, 0.86f, 1.0f},
                {0.28f, 0.66f, 0.50f, 1.0f},
            }};
            return kAudio[index % kAudio.size()];
        }
        case TrackType::VocalSynth:
            return {0.82f, 0.36f, 0.58f, 1.0f};
        case TrackType::Midi:
            return {0.78f, 0.56f, 0.24f, 1.0f};
    }
    return {0.26f, 0.58f, 0.78f, 1.0f};
}

class Project {
public:
    std::string name = "Untitled Project";
    double bpm = 120.0;
    std::int32_t time_sig_num = 4;
    std::int32_t time_sig_den = 4;
    std::uint32_t sample_rate = 48000;
    std::vector<Track> tracks;
    std::unordered_map<std::uint64_t, std::shared_ptr<AudioAsset>> assets;
    float master_gain = 0.85f;
    std::vector<FxSlotState> master_fx_chain;
    MaslAnimationState masl;
    std::uint64_t selected_track_id = 0;
    std::uint64_t selected_clip_id = 0;
    bool follow_playhead = true;

    std::uint64_t allocateId() noexcept { return ++next_id_; }

    void registerAsset(std::shared_ptr<AudioAsset> asset) {
        if (!asset) return;
        if (asset->id == 0) asset->id = allocateId();
        assets[asset->id] = std::move(asset);
    }

    void releaseAsset(std::uint64_t id) {
        if (id != 0u) assets.erase(id);
    }

    std::shared_ptr<AudioAsset> findAsset(std::uint64_t id) const {
        auto it = assets.find(id);
        return (it != assets.end()) ? it->second : nullptr;
    }

    Track* findTrack(std::uint64_t track_id) noexcept {
        for (auto& t : tracks) {
            if (t.id == track_id) return &t;
        }
        return nullptr;
    }

    const Track* findTrack(std::uint64_t track_id) const noexcept {
        for (const auto& t : tracks) {
            if (t.id == track_id) return &t;
        }
        return nullptr;
    }

    Clip* findClip(std::uint64_t clip_id, std::uint64_t* out_track_id = nullptr) noexcept {
        for (auto& t : tracks) {
            for (auto& c : t.clips) {
                if (c.id == clip_id) {
                    if (out_track_id) *out_track_id = t.id;
                    return &c;
                }
            }
        }
        return nullptr;
    }

    void selectSingleClip(std::uint64_t clip_id) noexcept {
        selected_clip_id = clip_id;
        for (auto& t : tracks) {
            for (auto& c : t.clips) {
                c.selected = (c.id == clip_id);
                if (c.selected) selected_track_id = t.id;
            }
        }
    }

    void clearClipSelection() noexcept {
        selected_clip_id = 0;
        for (auto& t : tracks) {
            for (auto& c : t.clips) c.selected = false;
        }
    }

    /// Marks user-visible project state as modified (triggers save prompt, autosave, and engine sync).
    void markDirty() noexcept {
        ++revision_;
        ++engine_revision_;
    }

    /// Marks audio arrangement snapshot as needing engine resync without marking project unsaved.
    void markEngineDirty() noexcept { ++engine_revision_; }

    std::uint64_t revision() const noexcept { return revision_; }
    std::uint64_t engineRevision() const noexcept { return engine_revision_; }

private:
    std::uint64_t next_id_ = 0;
    std::uint64_t revision_ = 1;
    std::uint64_t engine_revision_ = 1;
};

} // namespace melovio::state
