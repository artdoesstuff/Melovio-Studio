#pragma once

#include "FxState.hpp"

#include <wauvio/core/common.hpp>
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

    // What Wauvio knows about where the audio comes from; exports pass it on to its watermark.
    std::uint8_t provenance = 0u;
    std::uint8_t sub_flags = 0u;
    bool watermarked = false;
    std::vector<wauvio::SingerTag> singers;

    /// Takes over the samples and the origin of a rendered buffer.
    void assign(wauvio::StereoBuffer&& b) {
        provenance = b.provenance;
        sub_flags = b.sub_flags;
        watermarked = b.watermarked;
        singers = std::move(b.singers);
        left = std::move(b.L);
        right = std::move(b.R);
    }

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

    bool operator==(const Clip&) const = default;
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
    float portamento = 0.06f;           ///< <0 = voice default

    bool speech_mode = false;           ///< Render via Singer::say()
    std::string speech_kind = "statement";
    int speech_accent = -1;             ///< Tokyo pitch-accent nucleus (-1 = none)

    std::string phrasing_preset;        ///< "", shakuri, breathy_onset, glottal_catch, fall_off, emotional_peak, whisper_tail
    float phrasing_amount = 1.0f;

    std::vector<std::pair<double, double>> pitch_bend; ///< Relative seconds -> semitones

    int articulation = 0;               ///< wauvio::music::Articulation, 0 = sustained
    std::string persona;                ///< Another persona for this note alone; "" = the track's
    float persona_amount = 1.0f;
    std::vector<std::pair<std::string, float>> style;   ///< Fields of the voice's Style, by name, for this note alone

    bool operator==(const VocalNoteData&) const = default;
};

/// Another harmony voice next to the first one.
struct HarmonyData {
    int semitones = 7;
    float pan = -0.35f;
    float gain = 0.55f;
};

/// One of the voice's fine controls (Yune 3.6 to 3.9): its name in Wauvio, a label and Wauvio's own setting.
struct VoiceControlInfo {
    const char* key;
    const char* label;
    float def;
    const char* help;
};

inline constexpr std::size_t kVoiceControls = 13u;
inline constexpr std::array<VoiceControlInfo, kVoiceControls> kVoiceControlInfo = {{
    {"elision", "Elision", 0.55f, "Softens vowels between voiceless consonants, as in fast speech"},
    {"phrase_shaping", "Phrase shaping", 0.60f, "Loud and soft follow the line of the phrase"},
    {"fast_clarity", "Fast clarity", 0.65f, "Keeps consonants clear in fast passages"},
    {"fricative_polish", "Fricative polish", 0.65f, "Smoother s, sh and h"},
    {"body_warmth", "Body warmth", 0.55f, "More chest in the low mids"},
    {"low_reg_identity", "Low register", 0.65f, "Keeps the voice's character on low notes"},
    {"transition_glue", "Transition glue", 0.60f, "Joins neighbouring notes"},
    {"glottal_realism", "Glottal realism", 0.60f, "Small irregularities of real vocal folds"},
    {"open_tract", "Open tract", 0.65f, "A more open throat on loud notes"},
    {"source_realism", "Source realism", 0.60f, "The voice changes with pitch and effort"},
    {"coart_bursts", "Consonant bursts", 0.65f, "k, t, p take on the colour of the next vowel"},
    {"head_bloom", "Head bloom", 0.65f, "High notes open up"},
    {"micro_prosody", "Micro prosody", 0.60f, "Consonants bend the pitch slightly"},
}};

/// The parts of Wauvio's Realism (Yune 3.11), in its own order, with the values it was tuned to.
struct RealismInfo {
    const char* label;
    float tuned;
    const char* help;
};
inline constexpr std::size_t kRealismParts = 11u;
inline constexpr std::array<RealismInfo, kRealismParts> kRealismInfo = {{
    {"Breath in the voice", 1.0f, "Breath noise in the voice above 2.5 kHz"},
    {"Phase scatter", 0.8f, "The highs land a little early or late in every cycle"},
    {"Breath through the throat", 0.5f, "Breath takes on the colour of the vowel"},
    {"Hollow at 4.7 kHz", 0.6f, "The dip a real throat has near 4.7 kHz"},
    {"Open damping", 0.6f, "The first formant is damped while the folds are open"},
    {"Exhale", 1.0f, "The last note before a rest runs out into breath"},
    {"Inhale", 1.0f, "A breath before a phrase"},
    {"Living vibrato", 1.0f, "Vibrato also moves the tone a little"},
    {"R sounds", 1.0f, "r is firmer at the start of a phrase, lighter between vowels"},
    {"S glide", 1.0f, "s and sh sink towards a following u or o"},
    {"Consonant click", 1.0f, "A short click at the release of k, t, p"},
}};

/// Complete Yune vocal synthesis parameters + score owned by a VocalSynth Track.
/// Wauvio Retune (2.23.0): fits the singing to the melody when the track is rendered. The notes themselves stay as they are.
struct RetuneData {
    bool enabled = false;
    int style = 0;                       ///< wauvio::retune::PerformanceStyle, see kRetuneStyles
    float intensity = 0.75f;
    float realism = 0.75f;               ///< Used while the track's own realism is off. 0 = none
    bool fit_range = false;              ///< Sings the melody in the octave that suits the voice
    bool lanes = true;                   ///< Shapes phrases with lanes, except where the track has drawn ones

    bool operator==(const RetuneData&) const = default;
};
inline constexpr std::array<const char*, 9> kRetuneStyles = {
    "Balanced", "Pop", "Ballad", "Rock", "Anisong", "Intimate", "Choir", "Electronic", "Speech-like"};

struct VocalTrackData {
    static constexpr std::size_t kNumExprChannels = 15u; ///< kExprLaneNames

    int vocal_generation = 3;            ///< 1 = Yune V1, 2 = Yune V2, 3 = Yune V3, 4 = Yune V4 (.wvb)
    std::string voice_id = "yune";
    std::string external_voicebank_path; ///< Optional .wvb, .mvc, or .wvc path (overrides voice_id when non-empty)
    std::string persona_name = "Normal";
    float persona_amount = 1.0f;
    float natural_amount = 0.6f;
    bool auto_expression = true;
    bool humanize_on = false;

    bool controls_custom = false;        ///< false = the fine controls stay as the voice sets them
    std::array<float, kVoiceControls> controls = defaultControls();
    float noise_blend = 0.0f;            ///< Yune 3.10: smoother mix of voice and noise. 0 = off
    bool realism_on = false;             ///< Yune 3.11
    std::array<float, kRealismParts> realism = tunedRealism();
    std::string phrasing_preset;         ///< "", jpop, ballad, fast_rock, intimate, classic_v36, classic_v37, classic_v38
    float phrasing_amount = 1.0f;
    int take = 1;                        ///< Another take of humanize and natural
    std::string persona_b;               ///< Second persona to blend towards
    float persona_blend = 0.0f;

    std::string vocal_fx_preset = "natural"; ///< none, natural, pop, intimate, hall
    float mic_proximity = 0.0f;
    float mic_air = 0.0f;
    float mic_de_ess = 0.0f;
    float mic_mouth_noise = 0.0f;

    int ensemble_doubles = 0;
    int ensemble_harmony_semitones = 0;
    float ensemble_harmony_gain = 0.55f;
    float ensemble_harmony_pan = 0.35f;
    std::vector<HarmonyData> more_harmonies;
    std::vector<std::pair<std::string, float>> style;   ///< Any other field of Wauvio's Style, by name (for example "vibrato_depth")

    RetuneData retune;

    std::vector<VocalNoteData> notes;
    std::vector<std::pair<double, double>> phrase_pitch_curve; ///< Absolute seconds -> semitones
    std::array<std::vector<std::pair<double, double>>, kNumExprChannels> expr_lanes;

    std::uint64_t content_version = 1u;
    std::uint64_t rendered_version = 0u;
    std::uint64_t rendered_asset_id = 0u;
    std::vector<std::string> last_diagnostics;

    static std::array<float, kVoiceControls> defaultControls() {
        std::array<float, kVoiceControls> a{};
        for (std::size_t i = 0u; i < a.size(); ++i) a[i] = kVoiceControlInfo[i].def;
        return a;
    }
    static std::array<float, kRealismParts> tunedRealism() {
        std::array<float, kRealismParts> a{};
        for (std::size_t i = 0u; i < a.size(); ++i) a[i] = kRealismInfo[i].tuned;
        return a;
    }
};

/// Wauvio's names of the expression lanes, in the order of VocalTrackData::expr_lanes.
inline constexpr std::array<const char*, VocalTrackData::kNumExprChannels> kExprLaneNames = {
    "volume", "brightness", "breath", "tension", "formant_shift", "mouth_open", "growl", "tremor",
    "fry", "air", "register", "reg_auto", "natural", "vib_depth", "vib_rate"};

/// Single MIDI note on a MIDI track.
struct MidiNoteData {
    std::uint64_t id = 0;
    double start_sec = 0.0;
    double duration_sec = 0.5;
    int midi_note = 60;
    float velocity = 0.8f;
    float volume = 1.0f;                ///< Turns the finished note up or down, never how hard it is played (CC 7)
    float expression = 1.0f;            ///< How hard the note is played, on top of its velocity (CC 11)
    float pan = 0.0f;
    int articulation = 0;               ///< wauvio::music::Articulation
    int glide_from = -1;                ///< Slides in from this MIDI note; -1 = no slide
    float bend = 0.0f;                  ///< Semitones, for the whole note
    std::vector<std::pair<double, double>> bend_curve;    ///< Seconds from the start -> semitones
    std::vector<std::pair<double, double>> level_curve;   ///< Seconds from the start -> factor on the level

    bool operator==(const MidiNoteData&) const = default;
};

/// Where a MIDI track's sound comes from. Stored by number: only append.
enum class MidiSource : std::uint8_t {
    Named = 0,      ///< A Wauvio instrument or drum kit, by name
    SoundFont,      ///< A preset of an .sf2 file
    PresetFile,     ///< A .winst file
    Sampler,        ///< A recording, played on the keys or cut into slices
    GeneralMidi     ///< The General MIDI sound of a program, or the GM drums
};

/// The sampler of a MIDI track: a recording played at any pitch, or cut into slices that sit on neighbouring keys.
struct SamplerData {
    std::string path;
    int root_note = 60;
    int slice_mode = 0;                 ///< 0 = whole recording on every key, 1 = equal slices, 2 = at every hit
    int slices = 8;
    int slice_base = 36;
    bool pitch_lock = true;             ///< Slices keep their own pitch
    bool reverse = false;
    bool loop = false;
    float loop_start = 0.0f;
    float loop_end = 0.0f;              ///< 0 = the end
    float loop_fade = 0.01f;
    float coarse = 0.0f;
    float fine = 0.0f;
    float attack = 0.002f;
    float decay = 0.0f;
    float sustain = 1.0f;
    float release = 0.025f;
    float cutoff_hz = 20000.0f;
    float resonance = 0.7f;
};

/// MIDI track score & instrument.
struct MidiTrackData {
    MidiSource source = MidiSource::Named;
    std::string instrument_name = "AcousticGrandPiano";
    std::string sf2_path;
    int sf2_bank = 0;
    int sf2_program = 0;
    std::string preset_path;            ///< .winst file
    SamplerData sampler;
    int gm_program = 0;                 ///< 0..127
    bool percussion = false;            ///< General MIDI drums instead of a program; for MIDI export also a drum kit
    bool gm_levels = false;             ///< Velocity and volume follow the General MIDI curve, as imported files expect
    std::string genre;                  ///< Genre preset or .wgp file that styles the instrument; "" = as it is
    float genre_strength = 1.0f;
    bool genre_bass = false;            ///< The genre treats the track as its bass
    std::vector<MidiNoteData> notes;

    std::uint64_t content_version = 1u;
    std::uint64_t rendered_version = 0u;
    std::uint64_t rendered_asset_id = 0u;
};

/// Makes a track speak with the words of another one.
struct VocoderData {
    bool enabled = false;
    std::uint64_t voice_track = 0u;     ///< The track whose words are used
    int bands = 40;
    float low_hz = 110.0f;
    float high_hz = 11500.0f;
    float follow_hz = 45.0f;
    float even = 1.0f;
    float breath = 1.0f;
    float gain_db = 0.0f;
    float mix = 1.0f;
};

/// Turns a track down while another one plays.
struct SidechainData {
    bool enabled = false;
    std::uint64_t key_track = 0u;
    float threshold_db = -30.0f;
    float ratio = 6.0f;
    float attack_ms = 5.0f;
    float release_ms = 150.0f;
    float knee_db = 4.0f;
    float makeup_db = 0.0f;
};

/// The settings of the mastering stage. `preset` is a wauvio::fx::MasterPreset.
struct MasterData {
    bool enabled = false;
    int preset = 0;
    double target_lufs = -14.0;
    double ceiling_dbtp = -1.0;
    double glue = 1.0;
    double saturation = 1.0;
    double width = 1.0;
    double tilt_db = 0.0;
    bool bass_mono = true;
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
    VocoderData vocoder;
    SidechainData sidechain;
    bool in_front = false;              ///< Smart ducking makes room for this track
    VocalTrackData vocal;
    MidiTrackData midi;
};

/// Optional artist/credit metadata written to exported audio files.
struct ExportMetadata {
    std::string title;
    std::string artist;
    std::string composer;
    std::string album;
    std::string album_artist;
    std::string genre;
    std::string year;
    std::string track;
    std::string copyright;
    std::string comment;

    bool empty() const noexcept {
        return title.empty() && artist.empty() && composer.empty() &&
               album.empty() && album_artist.empty() && genre.empty() &&
               year.empty() && track.empty() && copyright.empty() && comment.empty();
    }

    bool operator==(const ExportMetadata&) const = default;
};

/// Linked MASL animation script metadata persisted in .mvp (animation script itself lives in .masl file).
struct MaslAnimationState {
    std::string script_path;
    bool enabled = true;
    double time_offset_sec = 0.0;
    int preview_width = 1280;
    int preview_height = 720;
    std::vector<std::string> open_scripts; ///< Additional/all open .masl script paths for cross-script editing
    std::string node_graph_path;           ///< The .msvsm graph that is open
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
    double loop_start_sec = 0.0, loop_end_sec = 0.0;   ///< The part that loops; an end at the start = the whole song
    std::vector<Track> tracks;
    std::unordered_map<std::uint64_t, std::shared_ptr<AudioAsset>> assets;
    float master_gain = 0.85f;
    std::vector<FxSlotState> master_fx_chain;
    float smart_duck = 0.0f;            ///< 0 = off, 0.5 = the band dips by up to 6 dB, 1 = up to 12 dB
    MasterData mastering;
    std::string score_text;             ///< The .wscore page of the Write tab
    std::string score_dir;              ///< Folder that relative paths in the score start from
    MaslAnimationState masl;
    ExportMetadata export_metadata;     ///< Optional artist/credit tags written during export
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

    /// A track of this kind with nothing in it yet, ready for AddTrackCommand.
    Track makeTrack(TrackType type, std::string track_name) {
        Track t;
        t.id = allocateId();
        t.type = type;
        t.name = std::move(track_name);
        t.color = defaultColorForTrackType(type, tracks.size());
        return t;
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
