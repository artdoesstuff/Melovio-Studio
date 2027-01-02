#pragma once

// The binary layouts of Studio's own .mvp files. Wauvio's .mvp layouts (v2 to v5) come from <wauvio/melovio/mvp_schema.hpp>.
//
// Cask puts a fingerprint of every struct's name, field names and field types into the file and refuses to load anything
// else. So a layout that has shipped must never change: to add a field, copy the old struct into a namespace of its own (as
// done for studio_v3 below), give it its old name with MELOVIO_CASK_STRUCT, and convert it in ProjectSerializer.cpp.

#include "ProjectState.hpp"

#include <wauvio/melovio/mvp_schema.hpp>

/// CASK_STRUCT with a name of its own in the file, so C++ names can change and old layouts can keep theirs.
#define MELOVIO_CASK_STRUCT(TYPE, FILE_NAME, ...) \
    namespace cask { \
    template <> \
    struct TypeTag<TYPE> { \
        using _cask_type = TYPE; \
        static std::uint64_t hash() noexcept { \
            std::uint64_t h = ::cask::detail::fnv1a_str(::cask::detail::FNV1A64_OFFSET, "struct:" FILE_NAME "{"); \
            CASK_DETAIL_FOR_EACH(CASK_DETAIL_HASH_FIELD, __VA_ARGS__) \
            return ::cask::detail::fnv1a_update(h, '}'); \
        } \
    }; \
    template <> \
    struct Serializer<TYPE> { \
        static void write(::cask::detail::ByteWriter& _cask_w, const TYPE& _cask_v) { \
            ::cask::detail::ScopeGuard _cask_guard(_cask_w); \
            CASK_DETAIL_FOR_EACH(CASK_DETAIL_WRITE_FIELD, __VA_ARGS__) \
        } \
        static TYPE read(::cask::detail::ByteReader& _cask_in) { \
            ::cask::detail::ScopeGuard _cask_guard(_cask_in); \
            TYPE _cask_r{}; \
            CASK_DETAIL_FOR_EACH(CASK_DETAIL_READ_FIELD, __VA_ARGS__) \
            return _cask_r; \
        } \
    }; \
    }

namespace melovio::project {

struct Singer {
    std::string id;
    std::uint8_t gen = 0u;
};

struct Asset {
    std::string display_name;
    std::string source_path;
    std::uint32_t sample_rate = 48000u;
    bool is_edited = false;
    std::uint8_t provenance = 0u;
    std::uint8_t sub_flags = 0u;
    bool watermarked = false;
    std::vector<Singer> singers;
    std::vector<std::int16_t> left;
    std::vector<std::int16_t> right;    ///< empty = the same as left
};

struct Track {
    std::string name;
    state::TrackType type = state::TrackType::Audio;
    std::array<float, 4> color{};
    float gain = 0.85f;
    float pan = 0.0f;
    bool mute = false;
    bool solo = false;
    bool record_arm = false;
    bool in_front = false;
    float send_reverb = 0.0f;
    float send_delay = 0.0f;
    std::vector<format::MvpClip> clips;
    std::vector<state::FxSlotState> fx_chain;
    std::int32_t vocoder_voice = -1;    ///< index in Document::tracks
    state::VocoderData vocoder;
    std::int32_t sidechain_key = -1;    ///< index in Document::tracks
    state::SidechainData sidechain;
    state::VocalTrackData vocal;
    state::MidiTrackData midi;
};

/// What came after Studio 1.3, by name, so that new settings no longer need a new layout. Names that a version doesn't know
/// are left alone.
struct Extra {
    std::int32_t track = -1;            ///< index in Document::tracks; -1 = the whole project
    std::string name;                   ///< for example "retune.intensity"
    double number = 0.0;
    std::string text;
};

struct Document {
    std::uint32_t schema_version = 8u;
    std::string name;
    double bpm = 120.0;
    std::int32_t time_sig_num = 4;
    std::int32_t time_sig_den = 4;
    std::uint32_t sample_rate = 48000u;
    float master_gain = 0.85f;
    float smart_duck = 0.0f;
    std::vector<Asset> assets;
    std::vector<Track> tracks;
    std::vector<state::FxSlotState> master_fx_chain;
    state::MasterData mastering;
    std::string score_text;
    std::string score_dir;
    state::MaslAnimationState masl;
    state::ExportMetadata export_metadata;
    std::vector<Extra> extras;
};

/// Studio 1.2.1's to 1.3.1's layout (schema v7).
namespace studio_v7 {
struct Document {
    std::uint32_t schema_version = 7u;
    std::string name;
    double bpm = 120.0;
    std::int32_t time_sig_num = 4;
    std::int32_t time_sig_den = 4;
    std::uint32_t sample_rate = 48000u;
    float master_gain = 0.85f;
    float smart_duck = 0.0f;
    std::vector<Asset> assets;
    std::vector<Track> tracks;
    std::vector<state::FxSlotState> master_fx_chain;
    state::MasterData mastering;
    std::string score_text;
    std::string score_dir;
    state::MaslAnimationState masl;
    state::ExportMetadata export_metadata;
};
} // namespace studio_v7

/// Studio 1.2's layout (schema v6), kept for seamless upgrades.
namespace studio_v6 {
struct MaslLink {
    std::string script_path;
    bool enabled = true;
    double time_offset_sec = 0.0;
    int preview_width = 1280;
    int preview_height = 720;
};
struct Document {
    std::uint32_t schema_version = 6u;
    std::string name;
    double bpm = 120.0;
    std::int32_t time_sig_num = 4;
    std::int32_t time_sig_den = 4;
    std::uint32_t sample_rate = 48000u;
    float master_gain = 0.85f;
    float smart_duck = 0.0f;
    std::vector<Asset> assets;
    std::vector<Track> tracks;
    std::vector<state::FxSlotState> master_fx_chain;
    state::MasterData mastering;
    std::string score_text;
    std::string score_dir;
    MaslLink masl;
};
} // namespace studio_v6

/// Studio 1.0's layout, the same field for field as its own schema header had it.
namespace studio_v3 {
struct Asset {
    std::string display_name;
    std::string source_path;
    std::uint32_t sample_rate = 48000u;
    bool is_edited = false;
    std::vector<float> left;
    std::vector<float> right;
    std::vector<std::int16_t> left_pcm16;
    std::vector<std::int16_t> right_pcm16;
};
struct VocalNote : format::legacy_v2::MvpVocalNote {};
struct VocalTrack {
    int vocal_generation = 3;
    std::string voice_id = "yune";
    std::string external_voicebank_path;
    std::string persona_name = "Normal";
    float persona_amount = 1.0f;
    float natural_amount = 0.6f;
    bool auto_expression = true;
    bool humanize_on = false;
    std::string vocal_fx_preset = "natural";
    float mic_proximity = 0.0f;
    float mic_air = 0.0f;
    float mic_de_ess = 0.0f;
    float mic_mouth_noise = 0.0f;
    int ensemble_doubles = 0;
    int ensemble_harmony_semitones = 0;
    float ensemble_harmony_gain = 0.55f;
    std::vector<VocalNote> notes;
    std::vector<std::pair<double, double>> phrase_pitch_curve;
    std::array<std::vector<std::pair<double, double>>, 13> expr_lanes;
};
struct Track {
    std::string name;
    std::uint8_t type = 0u;
    std::array<float, 4> color{};
    float gain = 0.85f;
    float pan = 0.0f;
    bool mute = false;
    bool solo = false;
    bool record_arm = false;
    float send_reverb = 0.0f;
    float send_delay = 0.0f;
    std::vector<format::MvpClip> clips;
    std::vector<format::MvpFxSlot> fx_chain;
    VocalTrack vocal;
    format::MvpMidiTrack midi;
};
struct MaslLink {
    std::string script_path;
    bool enabled = true;
    double time_offset_sec = 0.0;
    int preview_width = 1280;
    int preview_height = 720;
};
struct Document {
    std::uint32_t schema_version = 3u;
    std::string name;
    std::string author;
    double bpm = 120.0;
    std::int32_t time_sig_num = 4;
    std::int32_t time_sig_den = 4;
    std::uint32_t sample_rate = 48000u;
    float master_gain = 0.85f;
    std::vector<Asset> embedded_assets;
    std::vector<Track> tracks;
    std::vector<format::MvpFxSlot> master_fx_chain;
    format::MvpMasterSettings master_settings;
    MaslLink masl;
};
} // namespace studio_v3

} // namespace melovio::project

MELOVIO_CASK_STRUCT(melovio::state::FxSlotState, "melovio.FxSlot", type, bypass, params, extra_path)
MELOVIO_CASK_STRUCT(melovio::state::VocalNoteData, "melovio.VocalNote",
                    start_sec, duration_sec, midi_note, lyric, velocity, ornament, ornament_depth, vibrato_depth, vibrato_rate,
                    vibrato_delay, vibrato_fade, portamento, speech_mode, speech_kind, speech_accent, phrasing_preset, phrasing_amount,
                    pitch_bend, articulation, persona, persona_amount, style)
MELOVIO_CASK_STRUCT(melovio::state::HarmonyData, "melovio.Harmony", semitones, pan, gain)
MELOVIO_CASK_STRUCT(melovio::state::VocalTrackData, "melovio.VocalTrack",
                    vocal_generation, voice_id, external_voicebank_path, persona_name, persona_amount, persona_b, persona_blend,
                    natural_amount, auto_expression, humanize_on, take, controls_custom, controls, noise_blend, realism_on, realism,
                    phrasing_preset, phrasing_amount, vocal_fx_preset, mic_proximity, mic_air, mic_de_ess, mic_mouth_noise,
                    ensemble_doubles, ensemble_harmony_semitones, ensemble_harmony_gain, ensemble_harmony_pan, more_harmonies,
                    style, notes, phrase_pitch_curve, expr_lanes)
MELOVIO_CASK_STRUCT(melovio::state::MidiNoteData, "melovio.MidiNote",
                    start_sec, duration_sec, midi_note, velocity, volume, expression, pan, articulation, glide_from, bend, bend_curve,
                    level_curve)
MELOVIO_CASK_STRUCT(melovio::state::SamplerData, "melovio.Sampler",
                    path, root_note, slice_mode, slices, slice_base, pitch_lock, reverse, loop, loop_start, loop_end, loop_fade, coarse,
                    fine, attack, decay, sustain, release, cutoff_hz, resonance)
MELOVIO_CASK_STRUCT(melovio::state::MidiTrackData, "melovio.MidiTrack",
                    source, instrument_name, sf2_path, sf2_bank, sf2_program, preset_path, sampler, gm_program, percussion, gm_levels,
                    genre, genre_strength, genre_bass, notes)
MELOVIO_CASK_STRUCT(melovio::state::VocoderData, "melovio.Vocoder",
                    enabled, bands, low_hz, high_hz, follow_hz, even, breath, gain_db, mix)
MELOVIO_CASK_STRUCT(melovio::state::SidechainData, "melovio.Sidechain",
                    enabled, threshold_db, ratio, attack_ms, release_ms, knee_db, makeup_db)
MELOVIO_CASK_STRUCT(melovio::state::MasterData, "melovio.Mastering",
                    enabled, preset, target_lufs, ceiling_dbtp, glue, saturation, width, tilt_db, bass_mono)
MELOVIO_CASK_STRUCT(melovio::state::ExportMetadata, "melovio.ExportMetadata",
                    title, artist, composer, album, album_artist, genre, year, track, copyright, comment)
MELOVIO_CASK_STRUCT(melovio::state::MaslAnimationState, "melovio.Masl",
                    script_path, enabled, time_offset_sec, preview_width, preview_height, open_scripts)
MELOVIO_CASK_STRUCT(melovio::project::Singer, "melovio.Singer", id, gen)
MELOVIO_CASK_STRUCT(melovio::project::Asset, "melovio.Asset",
                    display_name, source_path, sample_rate, is_edited, provenance, sub_flags, watermarked, singers, left, right)
MELOVIO_CASK_STRUCT(melovio::project::Track, "melovio.Track",
                    name, type, color, gain, pan, mute, solo, record_arm, in_front, send_reverb, send_delay, clips, fx_chain,
                    vocoder_voice, vocoder, sidechain_key, sidechain, vocal, midi)
MELOVIO_CASK_STRUCT(melovio::project::Extra, "melovio.Extra", track, name, number, text)
MELOVIO_CASK_STRUCT(melovio::project::Document, "melovio.Project",
                    schema_version, name, bpm, time_sig_num, time_sig_den, sample_rate, master_gain, smart_duck, assets, tracks,
                    master_fx_chain, mastering, score_text, score_dir, masl, export_metadata, extras)
MELOVIO_CASK_STRUCT(melovio::project::studio_v7::Document, "melovio.Project",
                    schema_version, name, bpm, time_sig_num, time_sig_den, sample_rate, master_gain, smart_duck, assets, tracks,
                    master_fx_chain, mastering, score_text, score_dir, masl, export_metadata)

MELOVIO_CASK_STRUCT(melovio::project::studio_v6::MaslLink, "melovio.Masl",
                    script_path, enabled, time_offset_sec, preview_width, preview_height)
MELOVIO_CASK_STRUCT(melovio::project::studio_v6::Document, "melovio.Project",
                    schema_version, name, bpm, time_sig_num, time_sig_den, sample_rate, master_gain, smart_duck, assets, tracks,
                    master_fx_chain, mastering, score_text, score_dir, masl)

MELOVIO_CASK_STRUCT(melovio::project::studio_v3::Asset, "melovio::format::MvpEmbeddedAsset",
                    display_name, source_path, sample_rate, is_edited, left, right, left_pcm16, right_pcm16)
MELOVIO_CASK_STRUCT(melovio::project::studio_v3::VocalNote, "melovio::format::MvpVocalNote",
                    start_sec, duration_sec, midi_note, lyric, velocity, ornament, ornament_depth, vibrato_depth, vibrato_rate,
                    vibrato_delay, vibrato_fade, portamento, speech_mode, speech_kind, speech_accent, pitch_bend)
MELOVIO_CASK_STRUCT(melovio::project::studio_v3::VocalTrack, "melovio::format::MvpVocalTrack",
                    vocal_generation, voice_id, external_voicebank_path, persona_name, persona_amount, natural_amount, auto_expression,
                    humanize_on, vocal_fx_preset, mic_proximity, mic_air, mic_de_ess, mic_mouth_noise, ensemble_doubles,
                    ensemble_harmony_semitones, ensemble_harmony_gain, notes, phrase_pitch_curve, expr_lanes)
MELOVIO_CASK_STRUCT(melovio::project::studio_v3::Track, "melovio::format::MvpTrack",
                    name, type, color, gain, pan, mute, solo, record_arm, send_reverb, send_delay, clips, fx_chain, vocal, midi)
MELOVIO_CASK_STRUCT(melovio::project::studio_v3::MaslLink, "melovio::format::MvpMaslLink",
                    script_path, enabled, time_offset_sec, preview_width, preview_height)
MELOVIO_CASK_STRUCT(melovio::project::studio_v3::Document, "melovio::format::MvpDocument",
                    schema_version, name, author, bpm, time_sig_num, time_sig_den, sample_rate, master_gain, embedded_assets, tracks,
                    master_fx_chain, master_settings, masl)
