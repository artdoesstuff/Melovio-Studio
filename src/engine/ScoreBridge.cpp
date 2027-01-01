#include "ScoreBridge.hpp"

#include "../state/ProjectCommands.hpp"
#include "../state/ProjectSerializer.hpp"
#include "../voice/VoicebankTools.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

namespace melovio::engine {

using namespace melovio::state;
namespace score = wauvio::score;

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool endsWith(const std::string& s, const std::string& end) {
    return s.size() >= end.size() && lower(s).compare(s.size() - end.size(), end.size(), end) == 0;
}
float num(double v) { return static_cast<float>(v); }

/// Keeps the ids and colours of the tracks and the notes of one import in order.
struct Builder {
    SongImport out;
    std::uint64_t next_id = 0u;

    Track& track(TrackType type, std::string name) {
        Track t;
        t.id = ++next_id;
        t.type = type;
        t.name = std::move(name);
        t.color = defaultColorForTrackType(type, out.tracks.size());
        t.gain = 1.0f;
        out.tracks.push_back(std::move(t));
        return out.tracks.back();
    }
    void clip(Track& t, const std::string& name, wauvio::StereoBuffer&& audio, int sr, double start, float gain = 1.0f) {
        auto a = std::make_shared<AudioAsset>();
        a->display_name = name;
        a->sample_rate = static_cast<std::uint32_t>(sr);
        a->assign(std::move(audio));
        a->modified_in_memory = true;
        Clip c;
        c.id = ++next_id;
        c.name = name;
        c.start_sec = start;
        c.duration_sec = std::max(0.01, a->durationSeconds());
        c.gain = gain;
        out.assets.push_back(std::move(a));
        c.asset_id = out.assets.size();
        t.clips.push_back(std::move(c));
    }
    void note(std::string text) {
        if (std::find(out.notes.begin(), out.notes.end(), text) == out.notes.end()) out.notes.push_back(std::move(text));
    }
    std::vector<FxSlotState> effects(const std::vector<score::FxSpec>& specs, const std::string& where) {
        std::vector<FxSlotState> chain;
        for (const auto& s : specs) {
            FxSlotState slot;
            if (fxFromScore(s, slot)) {
                slot.id = ++next_id;
                chain.push_back(std::move(slot));
            } else {
                note(where + ": unknown effect " + s.name);
            }
        }
        return chain;
    }
};

void head(const score::Score& sc, Builder& b) {
    b.out.title = sc.title;
    b.out.bpm = sc.tempo > 0.0 ? sc.tempo : 120.0;
    b.out.time_sig_num = sc.meter_num;
    b.out.time_sig_den = sc.meter_den;
    b.out.master_fx = b.effects(sc.master_fx, "Master");
    wauvio::fx::MasterPreset preset{};
    if (score::render_detail::parse_master_preset(sc.master_preset, preset)) {
        const auto m = wauvio::fx::MasterSettings::for_preset(preset);
        b.out.mastering = {true, static_cast<int>(preset), sc.has_master_lufs ? sc.master_lufs : m.target_lufs, m.ceiling_dbtp,
                           m.glue, m.saturation, m.width, m.tilt_db, m.bass_mono};
    }
    for (const auto& w : sc.warnings) b.note(w);
    if (!sc.tempo_events.empty()) b.note("The tempo changes inside the song. Every note plays at its right time, but the grid shows only the first tempo.");
    if (!sc.meter_events.empty()) b.note("The metre changes inside the song. The grid shows only the first one.");
}

const std::vector<score::AutoPoint>* gainLane(const score::TrackDef& tr, const score::AutomationLane*& lane) {
    for (const auto& l : tr.automation)
        if (l.target == "gain" || l.target == "vol" || l.target == "volume") { lane = &l; return &l.points; }
    return nullptr;
}

void midiTrack(const score::Score& sc, const score::TrackDef& tr, Track& t, Builder& b) {
    using score::render_detail::resolve_relative_path;
    auto& m = t.midi;
    m.instrument_name = tr.source.empty() ? "AcousticGrandPiano" : tr.source;
    if (!tr.sampler_path.empty()) {
        m.source = MidiSource::Sampler;
        m.sampler.path = resolve_relative_path(tr.sampler_path, sc.base_dir);
        m.sampler.root_note = tr.sampler_root_midi;
        m.sampler.slice_mode = tr.sampler_slice_mode == "equal" && tr.sampler_slices > 0 ? 1 : tr.sampler_slice_mode == "onsets" ? 2 : 0;
        m.sampler.slices = m.sampler.slice_mode == 1 ? tr.sampler_slices : 128;
        m.sampler.slice_base = tr.sampler_slice_base_midi;
        m.sampler.reverse = tr.sampler_reverse;
    } else if (!tr.sf2_path.empty()) {
        m.source = MidiSource::SoundFont;
        m.sf2_path = resolve_relative_path(tr.sf2_path, sc.base_dir);
        m.sf2_bank = tr.sf2_bank;
        m.sf2_program = tr.sf2_program;
    } else if (wauvio::music::winst::is_winst_path(tr.source)) {
        m.source = MidiSource::PresetFile;
        m.preset_path = resolve_relative_path(tr.source, sc.base_dir);
    }
    if (tr.kind == score::TrackKind::Instrument && !sc.genre.empty() && tr.genre_style) {
        m.genre = wauvio::music::genre::wgp::is_wgp_path(sc.genre) ? resolve_relative_path(sc.genre, sc.base_dir) : sc.genre;
        m.genre_strength = num(sc.genre_strength);
        m.genre_bass = lower(tr.name).find("bass") != std::string::npos;
    }

    const score::AutomationLane* gain = nullptr;
    gainLane(tr, gain);
    const auto played = sc.performance(tr);
    for (const auto& p : played) {
        const auto& ev = tr.events[p.event];
        const std::size_t n = p.midi_notes.size();
        const bool drums = tr.kind == score::TrackKind::Drums;
        const bool chord = n > 1u && !drums;
        // Wauvio plays the notes of a chord softer, so that the chord is about as loud as one note.
        const double share = chord ? 1.0 / std::max(1.0, static_cast<double>(n) * 0.6 + 0.4) : 1.0;
        for (std::size_t k = 0u; k < n; ++k) {
            const auto [on, off] = p.time_of(k);
            MidiNoteData d;
            d.id = ++b.next_id;
            d.start_sec = on;
            d.duration_sec = std::max(drums ? 0.35 : 0.02, off - on);
            d.midi_note = p.midi_notes[k];
            d.velocity = num(wauvio::music::dynamics_to_velocity(p.dynamics));
            if (chord) d.volume = num(share * p.level_of(k));
            else d.expression = num(p.level_of(k));
            if (const auto l = tr.drum_levels.find(d.midi_note); l != tr.drum_levels.end()) d.volume *= l->second;
            d.articulation = static_cast<int>(p.articulation);
            if (!chord) {
                d.pan = num(ev.pan);
                d.glide_from = ev.glide_from_midi;
            }
            if (gain) {
                const int steps = std::clamp(static_cast<int>(d.duration_sec / 0.05), 1, 64);
                for (int i = 0; i <= steps; ++i) {
                    const double at = d.duration_sec * i / steps;
                    d.level_curve.push_back({at, std::max(0.0, gain->evaluate(sc.seconds_to_beat(on + at)))});
                }
            }
            m.notes.push_back(std::move(d));
        }
    }
}

void vocalTrack(const score::Score& sc, const score::TrackDef& tr, Track& t, Builder& b) {
    using score::render_detail::resolve_relative_path;
    auto& v = t.vocal;
    v.vocal_generation = 3;
    v.voice_id = tr.source.empty() ? "yune" : tr.source;
    if (endsWith(tr.source, ".wvc") || endsWith(tr.source, ".mvc")) {
        v.voice_id = "yune";
        v.external_voicebank_path = resolve_relative_path(tr.source, sc.base_dir);
    }
    wauvio::vocal::v3::VoiceProfile profile;
    if (tr.vocal_natural >= 0.0f) v.natural_amount = tr.vocal_natural;
    else if (wauvio::vocal::v3::make_voice(resolve_relative_path(tr.source, sc.base_dir), profile))
        v.natural_amount = wauvio::vocal::v3::Singer(profile).style().natural;
    if (!tr.vocal_persona.empty()) v.persona_name = tr.vocal_persona;
    v.persona_amount = tr.vocal_persona_amount;
    v.auto_expression = tr.vocal_auto_expression;
    v.humanize_on = tr.vocal_humanize;
    v.phrasing_preset = tr.vocal_phrasing;
    v.phrasing_amount = tr.vocal_phrasing_amount;
    v.vocal_fx_preset = tr.vocal_chain.empty() ? "none" : tr.vocal_chain;
    v.ensemble_doubles = tr.vocal_doubles;
    for (std::size_t i = 0u; i < tr.vocal_harmonies.size(); ++i) {
        const auto& h = tr.vocal_harmonies[i];
        if (i == 0u && h.semitones != 0) {
            v.ensemble_harmony_semitones = h.semitones;
            v.ensemble_harmony_pan = h.pan;
            v.ensemble_harmony_gain = h.gain;
        } else {
            v.more_harmonies.push_back({h.semitones, h.pan, h.gain});
        }
    }
    for (const auto& [name, value] : tr.vocal_style) v.style.push_back({name, value});

    const auto times = sc.note_times(tr);
    for (std::size_t i = 0u; i < tr.events.size(); ++i) {
        const auto& ev = tr.events[i];
        if (ev.is_rest() || ev.duration_beats <= 0.0) continue;
        VocalNoteData n;
        n.id = ++b.next_id;
        n.start_sec = times[i].on;
        n.duration_sec = std::max(0.02, times[i].off - times[i].on);
        n.midi_note = ev.midi_notes[0];
        n.lyric = ev.lyric.empty() ? "あ" : ev.lyric;
        n.velocity = std::clamp(num(wauvio::music::dynamics_to_velocity(ev.dynamics) * ev.expression), 0.05f, 1.0f);
        n.ornament = ev.ornament;
        n.ornament_depth = ev.ornament_depth;
        n.vibrato_depth = ev.vibrato_depth;
        n.vibrato_rate = ev.vibrato_rate;
        n.vibrato_delay = ev.vibrato_delay;
        n.portamento = ev.portamento;
        n.articulation = static_cast<int>(ev.articulation);
        n.persona = ev.persona;
        n.persona_amount = ev.persona_amount;
        n.phrasing_preset = ev.phrasing;
        n.phrasing_amount = ev.phrasing_amount;
        for (const auto& [name, value] : ev.style_overrides) n.style.push_back({name, value});
        if (ev.glide_from_midi >= 0)
            n.pitch_bend = {{0.0, static_cast<double>(ev.glide_from_midi - ev.midi_notes[0])},
                            {std::min(ev.glide_time_sec, n.duration_sec * 0.5), 0.0}};
        v.notes.push_back(std::move(n));
    }
    for (const auto& s : tr.say_events) {
        VocalNoteData n;
        n.id = ++b.next_id;
        n.start_sec = sc.beat_to_seconds(s.start_beat);
        n.duration_sec = std::max(0.05, s.duration_sec);
        n.midi_note = s.midi_note;
        n.lyric = s.text;
        n.velocity = s.velocity;
        n.speech_mode = true;
        n.speech_kind = s.kind;
        n.speech_accent = s.accent;
        v.notes.push_back(std::move(n));
    }
    for (const auto& e : tr.special_events) {
        VocalNoteData n;
        n.id = ++b.next_id;
        n.start_sec = sc.beat_to_seconds(e.start_beat);
        n.duration_sec = std::max(0.05, e.duration_sec);
        n.midi_note = e.midi_note;
        n.lyric = "<" + e.kind + (e.variant.empty() ? "" : ":" + e.variant) + ",intensity=" + std::to_string(e.intensity) + ">";
        v.notes.push_back(std::move(n));
    }
    if (tr.vocal_seed != 0u) b.note(tr.name + ": the voice's seed has no equal on a track; use Take to hear another one.");
}

void automationNotes(const score::Score& sc, const score::TrackDef& tr, Builder& b) {
    (void)sc;
    for (const auto& l : tr.automation) {
        const bool volume = l.target == "gain" || l.target == "vol" || l.target == "volume";
        if (volume && tr.kind != score::TrackKind::Vocal) continue;
        b.note(tr.name + ": the automation of " + l.target + " is only heard when the score is added as audio.");
    }
}

} // namespace

bool fxFromScore(const score::FxSpec& s, FxSlotState& out) {
    static const std::map<std::string, FxType> kTypes = {
        {"reverb", FxType::FdnReverb}, {"rev", FxType::FdnReverb}, {"room", FxType::RoomReverb}, {"softlimit", FxType::SoftLimiter},
        {"delay", FxType::StereoDelay}, {"echo", FxType::StereoDelay}, {"syncdelay", FxType::TempoSyncDelay},
        {"tempo_delay", FxType::TempoSyncDelay}, {"duck", FxType::TempoDuck}, {"pump", FxType::TempoDuck},
        {"sidechain_duck", FxType::TempoDuck}, {"syncmod", FxType::TempoSyncMod}, {"autofilt", FxType::TempoSyncMod},
        {"syncgate", FxType::TempoSyncMod}, {"synctrem", FxType::TempoSyncMod}, {"syncpan", FxType::TempoSyncMod},
        {"chorus", FxType::StereoChorus}, {"eq", FxType::EQ}, {"comp", FxType::Compressor}, {"compressor", FxType::Compressor},
        {"limiter", FxType::Limiter}, {"lim", FxType::Limiter}, {"gate", FxType::Gate}, {"sat", FxType::Saturator},
        {"saturator", FxType::Saturator}, {"drive", FxType::Saturator}, {"crush", FxType::Bitcrusher},
        {"bitcrusher", FxType::Bitcrusher}, {"trem", FxType::Tremolo}, {"tremolo", FxType::Tremolo}, {"autopan", FxType::AutoPan},
        {"width", FxType::StereoImager}, {"imager", FxType::StereoImager}, {"utility", FxType::Utility}, {"gain", FxType::Utility},
        {"tape", FxType::Tape}, {"vinyl", FxType::Vinyl}, {"shimmer", FxType::ShimmerReverb}, {"deess", FxType::DeEsser},
        {"deesser", FxType::DeEsser}, {"transient", FxType::TransientShaper}};
    const auto it = kTypes.find(s.name);
    if (it == kTypes.end()) return false;

    // The knobs a score doesn't name must stand where Wauvio's effects have them, so they are set from a fresh effect.
    out = makeDefaultFxSlot(it->second, out.id);
    auto& p = out.params;
    const auto get = [&](const char* key, std::size_t pos, double def) { return num(s.get(key, pos, def)); };
    constexpr std::size_t kNamed = 99u;   // only by name
    switch (out.type) {
        case FxType::FdnReverb: {
            const wauvio::fx::FdnReverb d;
            p[0] = get("decay", 0, 1.8); p[1] = get("predelay", 4, 10.0); p[2] = get("size", 2, 1.0); p[3] = get("damp", 3, 6000.0);
            p[4] = num(d.lowcut_hz); p[5] = get("mix", 1, 0.25);
            break;
        }
        case FxType::RoomReverb: p[0] = get("size", 0, 0.5); p[1] = get("mix", 1, 0.2); p[2] = get("damp", 2, 0.5); break;
        case FxType::SoftLimiter: p[0] = get("ceiling", 0, 0.92); break;
        case FxType::StereoDelay: {
            const wauvio::fx::StereoDelay d;
            p[0] = get("ms", 0, s.get("time", 0, 250.0)); p[1] = get("fb", 1, s.get("feedback", 1, 0.35));
            p[2] = get("pingpong", 3, 1.0); p[3] = num(d.highcut_hz); p[4] = get("mix", 2, 0.25);
            break;
        }
        case FxType::TempoSyncDelay: {
            const wauvio::fx::TempoSyncDelay d;
            p[0] = get("bpm", kNamed, 0.0); p[1] = get("left", 0, s.get("div", 0, 0.75)); p[2] = get("right", 1, 0.5);
            p[3] = get("fb", 2, 0.38); p[4] = num(d.damping_hz); p[5] = get("pingpong", kNamed, 1.0); p[6] = get("mix", 3, 0.28);
            break;
        }
        case FxType::TempoDuck: {
            const wauvio::fx::SidechainDuck d;
            p[0] = get("bpm", kNamed, 0.0); p[1] = get("div", 1, 1.0); p[2] = num(d.phase_beats); p[3] = get("depth", 0, 14.0);
            p[4] = get("attack", kNamed, 4.0); p[5] = get("hold", kNamed, 15.0); p[6] = get("rel", 2, s.get("release", 2, 180.0));
            p[7] = num(d.curve); p[8] = get("mix", kNamed, 1.0);
            break;
        }
        case FxType::TempoSyncMod: {
            const wauvio::fx::TempoSyncMod d;
            using M = wauvio::fx::TempoSyncMod::Mode;
            M mode = M::Tremolo;
            const std::string word = lower(s.get_str("mode", "tremolo"));
            if (s.name == "autofilt") mode = M::AutoFilterLP;
            else if (s.name == "syncgate") mode = M::Gate;
            else if (s.name == "syncpan" || word == "autopan" || word == "pan") mode = M::AutoPan;
            else if (word == "lp" || word == "filter" || word == "autofilter") mode = M::AutoFilterLP;
            else if (word == "bp") mode = M::AutoFilterBP;
            else if (word == "gate") mode = M::Gate;
            p[0] = static_cast<float>(mode); p[1] = static_cast<float>(d.wave); p[2] = get("bpm", kNamed, 0.0);
            p[3] = get("div", 0, 0.5); p[4] = get("depth", 1, 0.7); p[5] = num(d.phase); p[6] = num(d.stereo_spread);
            p[7] = get("cutoff", kNamed, 500.0); p[8] = get("sweep", kNamed, 2600.0); p[9] = get("q", kNamed, 2.0);
            p[10] = num(d.gate_duty); p[11] = get("mix", 2, 1.0);
            break;
        }
        case FxType::StereoChorus: {
            const wauvio::fx::StereoChorus d;
            p[0] = get("rate", 0, 0.6); p[1] = get("depth", 1, 2.0); p[2] = num(d.delay_ms); p[3] = num(d.spread); p[4] = get("mix", 2, 0.35);
            break;
        }
        case FxType::EQ:
            p[0] = get("hp", kNamed, 0.0); p[1] = get("low", 0, 0.0); p[2] = get("mid_hz", kNamed, 1000.0); p[3] = get("mid", 1, 0.0);
            p[4] = get("q", kNamed, 1.0); p[5] = get("high", 2, 0.0); p[6] = get("low_hz", kNamed, 120.0);
            p[7] = get("high_hz", kNamed, 7500.0);
            p[8] = s.get("lp", kNamed, 0.0) > 100.0 ? get("lp", kNamed, 0.0) : 20000.0f;
            break;
        case FxType::Compressor:
            p[0] = get("th", 0, s.get("threshold", 0, -18.0)); p[1] = get("ratio", 1, 4.0); p[2] = get("attack", 2, 10.0);
            p[3] = get("release", 3, 120.0); p[4] = get("makeup", 4, 0.0); p[5] = get("mix", 5, 1.0);
            break;
        case FxType::Limiter: p[0] = get("ceiling", 0, -1.0); p[1] = get("gain", 1, 0.0); p[2] = get("release", 2, 80.0); break;
        case FxType::Gate: {
            const wauvio::fx::Gate d;
            p[0] = get("th", 0, -40.0); p[1] = get("range", 1, -60.0); p[2] = num(d.attack_ms); p[3] = num(d.release_ms);
            break;
        }
        case FxType::Saturator: {
            const wauvio::fx::Saturator d;
            p[0] = static_cast<float>(d.mode); p[1] = get("drive", 0, 6.0); p[2] = num(d.bias); p[3] = get("mix", 1, 0.6); p[4] = num(d.output_db);
            break;
        }
        case FxType::Bitcrusher: p[0] = get("bits", 0, 8.0); p[1] = get("down", 1, 2.0); p[2] = get("mix", 2, 1.0); break;
        case FxType::Tremolo: p[0] = get("rate", 0, 5.0); p[1] = get("depth", 1, 0.5); p[2] = num(wauvio::fx::Tremolo{}.stereo_phase_deg); break;
        case FxType::AutoPan: p[0] = get("rate", 0, 1.0); p[1] = get("depth", 1, 0.6); break;
        case FxType::StereoImager: p[0] = get("width", 0, 1.25); p[3] = get("mono_below", 1, 120.0); break;
        case FxType::Utility: p[0] = get("db", 0, s.get("gain", 0, 0.0)); p[1] = get("pan", 1, 0.0); break;
        case FxType::Tape: {
            const wauvio::fx::Tape d;
            p[0] = get("wow", 0, 7.0); p[1] = get("flutter", 1, 2.5); p[2] = get("drive", 2, 8.0); p[3] = num(d.bump_db);
            p[4] = get("tone", 3, 11000.0); p[5] = get("hiss", 4, -62.0); p[6] = get("dropouts", kNamed, 0.0); p[7] = get("mix", kNamed, 1.0);
            p[8] = num(d.output_db);
            break;
        }
        case FxType::Vinyl: {
            const wauvio::fx::Vinyl d;
            p[0] = get("crackle", 0, 0.4); p[1] = get("pops", 1, 0.3); p[2] = get("scratch", kNamed, 0.0); p[3] = get("noise", 4, -54.0);
            p[4] = num(d.rumble_db); p[5] = get("warp", 2, 4.0); p[6] = num(d.drive_db); p[7] = num(d.lowcut_hz);
            p[8] = get("tone", 3, 9000.0); p[9] = get("width", kNamed, 0.7); p[10] = 0.0f; p[11] = num(d.mix); p[12] = num(d.output_db);
            break;
        }
        case FxType::ShimmerReverb: {
            const wauvio::fx::ShimmerReverb d;
            p[0] = get("amount", 0, 0.5); p[1] = get("octaves", 3, 1.0); p[2] = get("decay", 2, 5.0); p[3] = num(d.size);
            p[4] = num(d.predelay_ms); p[5] = num(d.damping_hz); p[6] = get("tone", kNamed, 6500.0); p[7] = num(d.lowcut_hz);
            p[8] = num(d.width); p[9] = get("mix", 1, 0.35);
            break;
        }
        case FxType::DeEsser: p[0] = get("amount", 0, 8.0); p[1] = get("freq", 1, 5000.0); p[2] = get("th", 2, s.get("threshold", 2, -12.0)); break;
        case FxType::TransientShaper: p[0] = get("attack", 0, 6.0); p[1] = get("sustain", 1, 0.0); p[2] = get("speed", 2, 20.0); p[3] = get("mix", kNamed, 1.0); break;
        default: break;
    }
    return true;
}

SongImport scoreToTracks(const score::Score& sc, int sr) {
    melovio::format::ensureV3VoicebankDir();
    Builder b;
    head(sc, b);
    b.out.smart_duck = num(std::clamp(sc.smart_duck, 0.0, 1.0));

    std::map<std::string, std::uint64_t> ids;   // by name in lower case; later tracks win, as in Wauvio
    for (const auto& tr : sc.tracks) {
        const bool voice = tr.kind == score::TrackKind::Vocal;
        Track& t = b.track(voice ? TrackType::VocalSynth : TrackType::Midi, tr.name.empty() ? tr.source : tr.name);
        t.gain = tr.gain;
        t.pan = tr.pan;
        t.mute = tr.mute;
        t.solo = tr.solo;
        t.in_front = voice && sc.smart_duck > 0.0;
        t.fx_chain = b.effects(tr.fx, t.name);
        ids[lower(tr.name)] = t.id;
        if (voice) vocalTrack(sc, tr, t, b);
        else midiTrack(sc, tr, t, b);
        automationNotes(sc, tr, b);
    }
    for (std::size_t i = 0u; i < sc.tracks.size(); ++i) {
        const auto& tr = sc.tracks[i];
        if (tr.sidechain_source.empty()) continue;
        const auto key = ids.find(lower(tr.sidechain_source));
        auto& t = b.out.tracks[i];
        if (key == ids.end() || key->second == t.id) { b.note(t.name + ": there is no track called " + tr.sidechain_source + " to duck under."); continue; }
        const wauvio::fx::SidechainSettings d;
        t.sidechain = {true, key->second, num(tr.sidechain_threshold_db), num(tr.sidechain_ratio), num(tr.sidechain_attack_ms),
                       num(tr.sidechain_release_ms), num(d.knee_db), num(d.makeup_db)};
    }

    // Sounds: emojis keep a track of their own, as in Wauvio's stems.
    std::size_t sfx_at = 0u, emoji_at = 0u;
    for (const auto& ev : sc.sfx_events) {
        if (!sc.is_audible(ev)) continue;
        const bool emoji = wauvio::emoji::starts_with_emoji(ev.preset);
        auto audio = score::render_detail::render_sfx_event(ev, sc, sr);
        if (audio.empty()) continue;
        std::size_t& at = emoji ? emoji_at : sfx_at;
        if (at == 0u) { b.track(TrackType::Audio, emoji ? "Emoji" : "SFX"); at = b.out.tracks.size(); }
        b.clip(b.out.tracks[at - 1u], ev.name.empty() ? ev.preset : ev.name, std::move(audio), sr,
               ev.start_in_seconds ? ev.start_sec : sc.beat_to_seconds(ev.start_beat), ev.gain);
    }
    if (!sc.scene_events.empty()) {
        auto audio = score::render_detail::render_scenes(sc, sc.total_seconds() + 2.0, sr);
        if (!audio.empty()) b.clip(b.track(TrackType::Audio, "Scene"), "Scene", std::move(audio), sr, 0.0);
    }
    if (!sc.master_automation.empty()) b.note("The automation of the master is only heard when the score is listened to or exported by Wauvio.");
    return std::move(b.out);
}

SongImport scoreToStems(const score::Score& sc, int sr) {
    melovio::format::ensureV3VoicebankDir();
    Builder b;
    head(sc, b);
    score::ScoreRenderOptions opt;
    opt.sample_rate = sr;
    auto pack = score::render_stems(sc, opt);
    for (auto& s : pack.stems) {
        if (s.audio.empty()) continue;
        Track& t = b.track(TrackType::Audio, s.name);
        b.clip(t, s.name, std::move(s.audio), sr, 0.0);
    }
    if (!sc.master_automation.empty()) b.note("The automation of the master is not in the stems.");
    return std::move(b.out);
}

SongImport composedToTracks(const wauvio::compose::ComposedSong& song, int sr) {
    const auto page = wauvio::compose::to_wscore(song);
    auto out = scoreToTracks(score::parse(page.text), sr);
    out.notes.insert(out.notes.end(), page.left_out.begin(), page.left_out.end());
    return out;
}

namespace {

/// Everything a song brings, in one step.
class AddSongCommand final : public ICommand {
public:
    AddSongCommand(Project& p, std::vector<Track> tracks, bool replace, std::string title)
        : proj_(p), added_(std::move(tracks)), replace_(replace), title_(std::move(title)), before_(settings(p)), after_(before_) {}

    struct Settings {
        double bpm;
        std::int32_t num, den;
        std::vector<FxSlotState> master_fx;
        MasterData mastering;
        float smart_duck;
    };
    static Settings settings(const Project& p) { return {p.bpm, p.time_sig_num, p.time_sig_den, p.master_fx_chain, p.mastering, p.smart_duck}; }
    Settings& after() { return after_; }

    bool execute() override {
        if (replace_) removed_ = std::move(proj_.tracks), proj_.tracks.clear();
        proj_.clearClipSelection();
        proj_.tracks.insert(proj_.tracks.end(), added_.begin(), added_.end());
        if (!added_.empty()) proj_.selected_track_id = added_.front().id;
        apply(after_);
        return true;
    }
    void undo() override {
        proj_.clearClipSelection();
        if (replace_) {
            proj_.tracks = std::move(removed_);
        } else {
            std::erase_if(proj_.tracks, [&](const Track& t) {
                return std::any_of(added_.begin(), added_.end(), [&](const Track& a) { return a.id == t.id; });
            });
        }
        proj_.selected_track_id = proj_.tracks.empty() ? 0u : proj_.tracks.front().id;
        apply(before_);
    }
    std::string label() const override { return "Add " + (title_.empty() ? "song" : title_); }

private:
    void apply(const Settings& s) {
        proj_.bpm = s.bpm;
        proj_.time_sig_num = s.num;
        proj_.time_sig_den = s.den;
        proj_.master_fx_chain = s.master_fx;
        proj_.mastering = s.mastering;
        proj_.smart_duck = s.smart_duck;
        proj_.markDirty();
    }

    Project& proj_;
    std::vector<Track> added_, removed_;
    bool replace_;
    std::string title_;
    Settings before_, after_;
};

} // namespace

void addSong(Project& project, UndoStack& undo, SongImport song, bool replace) {
    std::vector<std::uint64_t> assets(song.assets.size() + 1u, 0u);
    for (std::size_t i = 0u; i < song.assets.size(); ++i) {
        project.registerAsset(song.assets[i]);
        assets[i + 1u] = song.assets[i]->id;
    }
    std::map<std::uint64_t, std::uint64_t> ids;
    const auto fresh = [&](std::uint64_t& id) {
        if (id == 0u) return;
        auto& now = ids[id];
        if (now == 0u) now = project.allocateId();
        id = now;
    };
    const auto freshChain = [&](std::vector<FxSlotState>& chain) { for (auto& s : chain) fresh(s.id); };
    for (auto& t : song.tracks) {
        fresh(t.id);
        fresh(t.sidechain.key_track);
        fresh(t.vocoder.voice_track);
        freshChain(t.fx_chain);
        for (auto& n : t.midi.notes) fresh(n.id);
        for (auto& n : t.vocal.notes) fresh(n.id);
        for (auto& c : t.clips) {
            fresh(c.id);
            c.asset_id = c.asset_id < assets.size() ? assets[c.asset_id] : 0u;
        }
    }
    freshChain(song.master_fx);

    const bool empty = replace || std::all_of(project.tracks.begin(), project.tracks.end(), [](const Track& t) {
        return t.clips.empty() && t.midi.notes.empty() && t.vocal.notes.empty();
    });
    auto cmd = std::make_unique<AddSongCommand>(project, std::move(song.tracks), empty, song.title);
    auto& s = cmd->after();
    if (empty) {
        s.bpm = song.bpm;
        s.num = song.time_sig_num;
        s.den = song.time_sig_den;
        s.master_fx = std::move(song.master_fx);
        s.mastering = song.mastering;
        s.smart_duck = song.smart_duck;
    } else if (song.smart_duck > 0.0f && s.smart_duck <= 0.0f) {
        s.smart_duck = song.smart_duck;
    }
    undo.pushAndExecute(std::move(cmd));
}

std::string projectToScore(const Project& project, std::vector<std::string>* left_out) {
    auto sc = score::from_mvp(projectToWauvio(project, left_out));
    if (left_out)
        for (const auto& t : project.tracks)
            if (t.type == TrackType::Audio && !t.clips.empty()) left_out->push_back(t.name + ": recordings and other audio");
    return score::to_wscore_text(sc);
}

void notesFromSinger(const wauvio::vocal::v3::Singer& singer, const std::vector<std::string>& lyrics, double offset, VocalTrackData& out) {
    static constexpr const char* kKept[] = {"vibrato_depth", "scoop", "exit_fall", "overshoot", "undershoot", "pitch_loud", "drift",
                                            "porta_interval", "pitch_response"};
    std::size_t i = 0u;
    for (const auto& sn : singer.notes()) {
        VocalNoteData n;
        n.start_sec = sn.start + offset;
        n.duration_sec = sn.dur;
        n.midi_note = sn.midi;
        n.velocity = sn.vel;
        n.portamento = sn.style.portamento;
        n.pitch_bend = sn.bend;
        if (i < lyrics.size()) {
            n.lyric = lyrics[i];
        } else {
            n.lyric.clear();
            for (const auto& m : sn.morae) n.lyric += m.text;
            if (n.lyric.empty()) n.lyric = "-";
        }
        for (const char* name : kKept) n.style.push_back({name, sn.style.*wauvio::vocal::v3::style_field(name)});
        for (const auto& lane : sn.lanes) {
            if (lane.ch != wauvio::vocal::v3::Ch::Volume) continue;
            auto& volume = out.expr_lanes[0];
            while (!volume.empty() && !lane.curve.empty() && volume.back().first >= n.start_sec + lane.curve.front().first) volume.pop_back();
            // Every second point is plenty, and the lane rests at 0 between the notes.
            for (std::size_t k = 0u; k < lane.curve.size(); k += 2u) volume.push_back({n.start_sec + lane.curve[k].first, lane.curve[k].second});
            volume.push_back({n.start_sec + n.duration_sec, lane.curve.empty() ? 0.0 : lane.curve.back().second});
        }
        out.notes.push_back(std::move(n));
        ++i;
    }
}

namespace {

/// Verses are separated by an empty line.
std::vector<std::string> versesOf(const std::string& lyrics) {
    std::vector<std::string> verses(1);
    std::string line;
    for (const char c : lyrics + "\n") {
        if (c != '\n') { line += c; continue; }
        if (line.find_first_not_of(" \t\r") == std::string::npos) { if (!verses.back().empty()) verses.emplace_back(); }
        else verses.back() += line + "\n";
        line.clear();
    }
    if (verses.size() > 1u && verses.back().empty()) verses.pop_back();
    return verses;
}

/// An empty track for the voice of a hum.
Track humTrack(const HumSongOptions& o, wauvio::vocal::v3::VoiceProfile& profile) {
    melovio::format::ensureV3VoicebankDir();
    std::string err;
    if (!wauvio::vocal::v3::make_voice(o.voice, profile, &err)) throw wauvio::compose::ComposeError("voice '" + o.voice + "': " + err);
    Track t;
    t.type = TrackType::VocalSynth;
    t.name = profile.display;
    t.gain = 1.0f;
    t.vocal.voice_id = o.voice;
    if (endsWith(o.voice, ".wvc") || endsWith(o.voice, ".mvc")) {
        t.vocal.voice_id = "yune";
        t.vocal.external_voicebank_path = o.voice;
    }
    t.vocal.vocal_fx_preset = "pop";
    return t;
}

/// Ids that no track of a composed song has; addSong() replaces them.
void numberNotes(Track& t) {
    t.id = 999999u;
    for (std::size_t i = 0u; i < t.vocal.notes.size(); ++i) t.vocal.notes[i].id = 1000000u + i;
}

} // namespace

Track voiceFromHum(const wauvio::analyze::HumTake& hum, const HumSongOptions& o, std::vector<std::string>* warnings) {
    wauvio::vocal::v3::VoiceProfile profile;
    Track t = humTrack(o, profile);
    wauvio::vocal::v3::Singer singer(profile);
    t.vocal.natural_amount = singer.style().natural;
    const auto fit = wauvio::vocal::v3::sing_hum(singer, hum, o.lyrics, o.hum);
    notesFromSinger(singer, fit.lyrics, 0.0, t.vocal);
    numberNotes(t);
    if (warnings) *warnings = fit.warnings;
    return t;
}

HumSong songFromHum(const wauvio::analyze::HumTake& hum, const HumSongOptions& o) {
    using namespace wauvio::compose;
    HumSong out;
    out.tune = read_tune(hum, o.tune);
    ComposeConfig cfg = o.config;
    cfg.progression = {};
    Composer composer(cfg);
    composer.tune(out.tune).lead_plays_tune(!o.sing);
    if (!o.chords.empty()) composer.chords(o.chords);
    out.song = composer.compose();
    out.chords = chords_to_text(out.song.config.progression, out.song.config.key, out.song.config.meter);
    if (!o.sing) return out;

    const auto verses = versesOf(o.lyrics);
    wauvio::vocal::v3::VoiceProfile profile;
    Track t = humTrack(o, profile);
    std::size_t round = 0u;
    const double once = beats_to_seconds(out.tune.total_beats(), out.tune.bpm);
    for (const auto& s : out.song.sections) {
        if (!s.spec.enable_melody || !s.spec.use_tune) continue;
        const double lead_in = std::min(s.start_sec, beats_to_seconds(4.0, out.tune.bpm));
        for (double at = 0.0; at < s.duration_sec - 1e-6; at += once, ++round) {
            wauvio::vocal::v3::Singer singer(profile);
            t.vocal.natural_amount = singer.style().natural;
            const auto take = on_beat(hum, out.tune, lead_in);
            const auto fit = wauvio::vocal::v3::sing_hum(singer, take, verses[std::min(round, verses.size() - 1u)], o.hum);
            notesFromSinger(singer, fit.lyrics, s.start_sec + at - lead_in, t.vocal);
            if (round < verses.size())
                for (const auto& w : fit.warnings)
                    if (std::find(out.warnings.begin(), out.warnings.end(), w) == out.warnings.end()) out.warnings.push_back(w);
        }
    }
    numberNotes(t);
    out.voice.push_back(std::move(t));
    return out;
}

} // namespace melovio::engine
