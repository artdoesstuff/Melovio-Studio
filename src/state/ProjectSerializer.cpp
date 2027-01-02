#include "ProjectSerializer.hpp"

#include "SongEdit.hpp"

#include "../engine/AudioImporter.hpp"

#include <wauvio/fx.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <unordered_map>

namespace melovio::state {

namespace {

namespace format = melovio::format;
namespace doc_ns = melovio::project;

std::vector<std::int16_t> floatToPcm16(const std::vector<float>& src) {
    std::vector<std::int16_t> out(src.size());
    for (std::size_t i = 0u; i < src.size(); ++i) {
        const float v = std::isfinite(src[i]) ? src[i] : 0.0f;
        out[i] = static_cast<std::int16_t>(std::lrintf(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
    }
    return out;
}

std::vector<float> pcm16ToFloat(const std::vector<std::int16_t>& src) {
    std::vector<float> out(src.size());
    for (std::size_t i = 0u; i < src.size(); ++i) out[i] = static_cast<float>(src[i]) * (1.0f / 32767.0f);
    return out;
}

float finite(float v, float lo, float hi, float fallback) { return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback; }
double finite(double v, double lo, double hi, double fallback) { return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback; }

format::MvpClip clipToFile(const Clip& c) {
    format::MvpClip m;
    m.name = c.name;
    m.start_sec = c.start_sec;
    m.duration_sec = c.duration_sec;
    m.source_offset_sec = c.source_offset_sec;
    m.fade_in_sec = c.fade_in_sec;
    m.fade_out_sec = c.fade_out_sec;
    m.gain = c.gain;
    return m;
}

Clip clipFromFile(const format::MvpClip& m, std::uint64_t id) {
    Clip c;
    c.id = id;
    c.name = m.name;
    c.start_sec = finite(m.start_sec, 0.0, 1e6, 0.0);
    c.duration_sec = finite(m.duration_sec, 0.001, 1e6, 0.01);
    c.source_offset_sec = finite(m.source_offset_sec, 0.0, 1e6, 0.0);
    c.fade_in_sec = finite(m.fade_in_sec, 0.0, 1e6, 0.0);
    c.fade_out_sec = finite(m.fade_out_sec, 0.0, 1e6, 0.0);
    c.gain = finite(m.gain, 0.0f, 4.0f, 1.0f);
    return c;
}

/// `Extra::track` of what belongs to no track.
constexpr std::int32_t kWholeProject = -1;

/// True when a clip's audio is not (or no longer) what its file on disk holds.
bool needsEmbedding(const AudioAsset& a) {
    std::error_code ec;
    const bool on_disk = !a.source_path.empty() && std::filesystem::exists(a.source_path, ec);
    return !a.left.empty() && (!on_disk || a.modified_in_memory);
}

// ---- Older layouts -> today's ----------------------------------------------------------------------------------------

FxSlotState fxFromFile(const format::MvpFxSlot& m) {
    FxSlotState s;
    s.type = (m.type < static_cast<std::uint8_t>(FxType::Count)) ? static_cast<FxType>(m.type) : FxType::Utility;
    s.bypass = m.bypass;
    s.extra_path = m.extra_path;
    std::copy(m.params.begin(), m.params.end(), s.params.begin());
    if (s.type == FxType::EQ)   // these knobs are new
        for (std::size_t i = 6u; i < 9u; ++i) s.params[i] = fxInfo(FxType::EQ).params[i].def;
    return s;
}

MasterData masterFromFile(const format::MvpMasterSettings& m) {
    return {m.enabled, m.preset, m.target_lufs, m.ceiling_dbtp, m.glue, m.saturation, m.width, m.tilt_db, m.bass_mono};
}

/// The fields that every older vocal note and track have in common.
template <typename Note>
VocalNoteData noteFromFile(const Note& n) {
    VocalNoteData d;
    d.start_sec = n.start_sec;
    d.duration_sec = n.duration_sec;
    d.midi_note = n.midi_note;
    d.lyric = n.lyric;
    d.velocity = n.velocity;
    d.ornament = n.ornament;
    d.ornament_depth = n.ornament_depth;
    d.vibrato_depth = n.vibrato_depth;
    d.vibrato_rate = n.vibrato_rate;
    d.vibrato_delay = n.vibrato_delay;
    d.vibrato_fade = n.vibrato_fade;
    d.portamento = n.portamento;
    d.speech_mode = n.speech_mode;
    d.speech_kind = n.speech_kind;
    d.speech_accent = n.speech_accent;
    d.pitch_bend = n.pitch_bend;
    return d;
}

template <typename Vocal>
VocalTrackData vocalFromFile(const Vocal& v) {
    VocalTrackData d;
    d.vocal_generation = v.vocal_generation;
    d.voice_id = v.voice_id;
    d.external_voicebank_path = v.external_voicebank_path;
    d.persona_name = v.persona_name;
    d.persona_amount = v.persona_amount;
    d.natural_amount = v.natural_amount;
    d.auto_expression = v.auto_expression;
    d.humanize_on = v.humanize_on;
    d.vocal_fx_preset = v.vocal_fx_preset;
    d.mic_proximity = v.mic_proximity;
    d.mic_air = v.mic_air;
    d.mic_de_ess = v.mic_de_ess;
    d.mic_mouth_noise = v.mic_mouth_noise;
    d.ensemble_doubles = v.ensemble_doubles;
    d.ensemble_harmony_semitones = v.ensemble_harmony_semitones;
    d.ensemble_harmony_gain = v.ensemble_harmony_gain;
    d.phrase_pitch_curve = v.phrase_pitch_curve;
    std::copy(v.expr_lanes.begin(), v.expr_lanes.end(), d.expr_lanes.begin());
    d.notes.reserve(v.notes.size());
    for (const auto& n : v.notes) d.notes.push_back(noteFromFile(n));
    return d;
}

/// The fields that every older document has in common, tracks included; vocal and asset details differ and come after.
template <typename Doc>
doc_ns::Document documentFromFile(const Doc& in) {
    doc_ns::Document d;
    d.name = in.name;
    d.bpm = in.bpm;
    d.time_sig_num = in.time_sig_num;
    d.time_sig_den = in.time_sig_den;
    d.sample_rate = static_cast<std::uint32_t>(in.sample_rate);
    d.master_gain = in.master_gain;
    d.mastering = masterFromFile(in.master_settings);
    for (const auto& fx : in.master_fx_chain) d.master_fx_chain.push_back(fxFromFile(fx));
    for (const auto& t : in.tracks) {
        doc_ns::Track o;
        o.name = t.name;
        o.type = (t.type <= 2u) ? static_cast<TrackType>(t.type) : TrackType::Audio;
        o.color = t.color;
        o.gain = t.gain;
        o.pan = t.pan;
        o.mute = t.mute;
        o.solo = t.solo;
        o.record_arm = t.record_arm;
        o.send_reverb = t.send_reverb;
        o.send_delay = t.send_delay;
        o.clips = t.clips;
        for (const auto& fx : t.fx_chain) o.fx_chain.push_back(fxFromFile(fx));
        o.vocal = vocalFromFile(t.vocal);
        o.midi.instrument_name = t.midi.instrument_name;
        o.midi.sf2_path = t.midi.sf2_path;
        o.midi.sf2_bank = t.midi.sf2_bank;
        o.midi.sf2_program = t.midi.sf2_program;
        o.midi.source = t.midi.sf2_path.empty() ? MidiSource::Named : MidiSource::SoundFont;
        for (const auto& n : t.midi.notes) {
            MidiNoteData k;
            k.start_sec = n.start_sec;
            k.duration_sec = n.duration_sec;
            k.midi_note = n.midi_note;
            k.velocity = n.velocity;
            o.midi.notes.push_back(std::move(k));
        }
        d.tracks.push_back(std::move(o));
    }
    return d;
}

doc_ns::Document fromStudioV3(const doc_ns::studio_v3::Document& in) {
    doc_ns::Document d = documentFromFile(in);
    d.masl = {in.masl.script_path, in.masl.enabled, in.masl.time_offset_sec, in.masl.preview_width, in.masl.preview_height, {}, {}};
    for (const auto& a : in.embedded_assets) {
        doc_ns::Asset o;
        o.display_name = a.display_name;
        o.source_path = a.source_path;
        o.sample_rate = a.sample_rate;
        o.is_edited = a.is_edited;
        o.left = a.left_pcm16.empty() ? floatToPcm16(a.left) : a.left_pcm16;
        o.right = a.right_pcm16.empty() ? floatToPcm16(a.right) : a.right_pcm16;
        d.assets.push_back(std::move(o));
    }
    return d;
}

doc_ns::Document fromStudioV6(const doc_ns::studio_v6::Document& in) {
    doc_ns::Document d;
    d.schema_version = 7u;
    d.name = in.name;
    d.bpm = in.bpm;
    d.time_sig_num = in.time_sig_num;
    d.time_sig_den = in.time_sig_den;
    d.sample_rate = in.sample_rate;
    d.master_gain = in.master_gain;
    d.smart_duck = in.smart_duck;
    d.assets = in.assets;
    d.tracks = in.tracks;
    d.master_fx_chain = in.master_fx_chain;
    d.mastering = in.mastering;
    d.score_text = in.score_text;
    d.score_dir = in.score_dir;
    d.masl = {in.masl.script_path, in.masl.enabled, in.masl.time_offset_sec, in.masl.preview_width, in.masl.preview_height, {}, {}};
    return d;
}

doc_ns::Document fromStudioV7(const doc_ns::studio_v7::Document& in) {
    doc_ns::Document d;
    d.name = in.name;
    d.bpm = in.bpm;
    d.time_sig_num = in.time_sig_num;
    d.time_sig_den = in.time_sig_den;
    d.sample_rate = in.sample_rate;
    d.master_gain = in.master_gain;
    d.smart_duck = in.smart_duck;
    d.assets = in.assets;
    d.tracks = in.tracks;
    d.master_fx_chain = in.master_fx_chain;
    d.mastering = in.mastering;
    d.score_text = in.score_text;
    d.score_dir = in.score_dir;
    d.masl = in.masl;
    d.export_metadata = in.export_metadata;
    return d;
}

/// The settings that are kept by name. `set` also holds them against their limits.
template <typename Visit>
void eachRetuneSetting(RetuneData& r, Visit&& visit) {
    const auto flag = [&](const char* name, bool& v) { double x = v ? 1.0 : 0.0; visit(name, x); v = x != 0.0; };
    const auto share = [&](const char* name, float& v) { double x = v; visit(name, x); v = finite(static_cast<float>(x), 0.0f, 1.0f, 0.75f); };
    flag("retune.on", r.enabled);
    double style = r.style;
    visit("retune.style", style);
    r.style = std::clamp(static_cast<int>(finite(style, 0.0, 100.0, 0.0)), 0, static_cast<int>(kRetuneStyles.size()) - 1);
    share("retune.intensity", r.intensity);
    share("retune.realism", r.realism);
    flag("retune.fit_range", r.fit_range);
    flag("retune.lanes", r.lanes);
}

doc_ns::Document fromWauvio(const format::MvpDocument& in) {
    doc_ns::Document d = documentFromFile(in);
    for (const auto& a : in.embedded_assets) {
        doc_ns::Asset o;
        o.display_name = a.display_name;
        o.source_path = a.source_path;
        o.sample_rate = a.sample_rate;
        o.is_edited = true;   // keep the audio in the project: the path is one from Wauvio's side
        o.left = floatToPcm16(a.left);
        o.right = floatToPcm16(a.right);
        d.assets.push_back(std::move(o));
    }
    for (std::size_t i = 0u; i < in.tracks.size(); ++i) {
        const auto& v = in.tracks[i].vocal;
        auto& o = d.tracks[i].vocal;
        o.controls_custom = true;   // Wauvio always applies the values in the file
        o.controls = {v.elision, v.phrase_shaping, v.fast_clarity, v.fricative_polish, v.body_warmth, v.low_reg_identity,
                      v.transition_glue, v.glottal_realism, v.open_tract, v.source_realism, v.coart_bursts, v.head_bloom,
                      v.micro_prosody};
        o.phrasing_preset = v.phrasing_preset;
        o.phrasing_amount = v.phrasing_amount;
        for (std::size_t k = 0u; k < v.notes.size(); ++k) {
            o.notes[k].phrasing_preset = v.notes[k].phrasing_preset;
            o.notes[k].phrasing_amount = v.notes[k].phrasing_amount;
        }
    }
    return d;
}

cask::Result<doc_ns::Document> loadDocument(const std::string& path, bool& converted) {
    converted = false;
    auto now = cask::try_load<doc_ns::Document>(path);
    if (now.ok()) return now;
    converted = true;
    if (auto v7 = cask::try_load<doc_ns::studio_v7::Document>(path); v7.ok())
        return cask::Result<doc_ns::Document>::success(fromStudioV7(v7.value()));
    if (auto v6 = cask::try_load<doc_ns::studio_v6::Document>(path); v6.ok())
        return cask::Result<doc_ns::Document>::success(fromStudioV6(v6.value()));
    if (auto old = cask::try_load<doc_ns::studio_v3::Document>(path); old.ok())
        return cask::Result<doc_ns::Document>::success(fromStudioV3(old.value()));
    if (auto w = format::loadMvpDocument(path); w.ok())
        return cask::Result<doc_ns::Document>::success(fromWauvio(w.value()));
    return now;
}

} // namespace

doc_ns::Document projectToDocument(const Project& project) {
    doc_ns::Document d;
    d.name = project.name;
    d.bpm = project.bpm;
    d.time_sig_num = project.time_sig_num;
    d.time_sig_den = project.time_sig_den;
    d.sample_rate = project.sample_rate;
    d.master_gain = project.master_gain;
    d.smart_duck = project.smart_duck;
    d.master_fx_chain = project.master_fx_chain;
    d.mastering = project.mastering;
    d.score_text = project.score_text;
    d.score_dir = project.score_dir;
    d.masl = project.masl;
    d.export_metadata = project.export_metadata;

    const auto trackIndex = [&](std::uint64_t id) -> std::int32_t {
        for (std::size_t i = 0u; i < project.tracks.size(); ++i)
            if (id != 0u && project.tracks[i].id == id) return static_cast<std::int32_t>(i);
        return -1;
    };

    // Audio goes in once however many clips use it, and only when no file on disk has it, so projects stay small.
    std::unordered_map<std::uint64_t, std::int32_t> embedded;
    for (const auto& t : project.tracks) {
        doc_ns::Track o;
        o.name = t.name;
        o.type = t.type;
        o.color = t.color;
        o.gain = t.gain;
        o.pan = t.pan;
        o.mute = t.mute;
        o.solo = t.solo;
        o.record_arm = t.record_arm;
        o.in_front = t.in_front;
        o.send_reverb = t.send_reverb;
        o.send_delay = t.send_delay;
        o.fx_chain = t.fx_chain;
        o.vocoder_voice = trackIndex(t.vocoder.voice_track);
        o.vocoder = t.vocoder;
        o.sidechain_key = trackIndex(t.sidechain.key_track);
        o.sidechain = t.sidechain;
        o.vocal = t.vocal;
        o.midi = t.midi;
        for (const auto& c : t.clips) {
            auto mc = clipToFile(c);
            // Vocal and MIDI tracks only keep where their clips are: the audio is rendered again after loading.
            if (playsNotes(t)) mc.source_offset_sec = c.start_sec;
            const auto a = (t.type == TrackType::Audio) ? project.findAsset(c.asset_id) : nullptr;
            if (a) {
                mc.audio_path = a->source_path;
                if (needsEmbedding(*a)) {
                    const auto [it, fresh] = embedded.try_emplace(a->id, static_cast<std::int32_t>(d.assets.size()));
                    if (fresh) {
                        doc_ns::Asset e;
                        e.display_name = a->display_name;
                        e.source_path = a->source_path;
                        e.sample_rate = a->sample_rate;
                        e.is_edited = a->modified_in_memory;
                        e.provenance = a->provenance;
                        e.sub_flags = a->sub_flags;
                        e.watermarked = a->watermarked;
                        for (const auto& s : a->singers) e.singers.push_back({s.id, s.gen});
                        e.left = floatToPcm16(a->left);
                        if (a->right.size() == a->left.size() && a->right != a->left) e.right = floatToPcm16(a->right);
                        d.assets.push_back(std::move(e));
                    }
                    mc.embedded_asset_index = it->second;
                }
            }
            o.clips.push_back(std::move(mc));
        }
        if (RetuneData r = t.vocal.retune; r != RetuneData{})
            eachRetuneSetting(r, [&](const char* name, double& x) { d.extras.push_back({static_cast<std::int32_t>(d.tracks.size()), name, x, {}}); });
        d.tracks.push_back(std::move(o));
    }
    if (!project.masl.node_graph_path.empty()) d.extras.push_back({kWholeProject, "node_graph", 0.0, project.masl.node_graph_path});
    if (project.loop_end_sec > project.loop_start_sec) {
        d.extras.push_back({kWholeProject, "loop_start", project.loop_start_sec, {}});
        d.extras.push_back({kWholeProject, "loop_end", project.loop_end_sec, {}});
    }
    return d;
}

bool saveProjectMvp(const Project& project, const std::string& path, std::string* err) {
    const auto d = projectToDocument(project);
    // Audio hardly gets smaller with LZ77, and trying takes long and much memory.
    const auto r = cask::try_save(path, d, cask::SaveOptions{d.assets.empty(), false});
    if (!r.ok() && err) *err = r.error();
    return r.ok();
}

bool loadProjectMvp(Project& project, const std::string& path, std::uint32_t sample_rate, std::string* err, bool* converted) {
    bool other_format = false;
    auto r = loadDocument(path, other_format);
    if (converted) *converted = other_format;
    if (!r.ok()) {
        if (err) *err = r.error();
        return false;
    }
    doc_ns::Document d = r.value();

    Project loaded;
    loaded.name = d.name;
    loaded.bpm = finite(d.bpm, 20.0, 999.0, 120.0);
    loaded.time_sig_num = std::clamp(d.time_sig_num, 1, 32);
    loaded.time_sig_den = (d.time_sig_den == 2 || d.time_sig_den == 8 || d.time_sig_den == 16) ? d.time_sig_den : 4;
    loaded.sample_rate = (sample_rate > 0u) ? sample_rate : ((d.sample_rate > 0u) ? d.sample_rate : 48000u);
    loaded.master_gain = finite(d.master_gain, 0.0f, 2.0f, 0.85f);
    loaded.smart_duck = finite(d.smart_duck, 0.0f, 1.0f, 0.0f);
    loaded.mastering = d.mastering;
    loaded.score_text = d.score_text;
    loaded.score_dir = d.score_dir;
    loaded.masl = d.masl;
    loaded.export_metadata = d.export_metadata;
    if (!std::isfinite(loaded.masl.time_offset_sec)) loaded.masl.time_offset_sec = 0.0;
    if (loaded.masl.preview_width <= 0) loaded.masl.preview_width = 1280;
    if (loaded.masl.preview_height <= 0) loaded.masl.preview_height = 720;

    const auto takeFx = [&](std::vector<FxSlotState>&& chain) {
        for (auto& s : chain) {
            s.id = loaded.allocateId();
            if (static_cast<std::uint8_t>(s.type) >= static_cast<std::uint8_t>(FxType::Count)) s.type = FxType::Utility;
        }
        return std::move(chain);
    };
    loaded.master_fx_chain = takeFx(std::move(d.master_fx_chain));

    const int sr = static_cast<int>(loaded.sample_rate);
    std::vector<std::uint64_t> asset_ids(d.assets.size(), 0u);
    for (std::size_t i = 0u; i < d.assets.size(); ++i) {
        const auto& e = d.assets[i];
        if (e.left.empty()) continue;
        auto a = std::make_shared<AudioAsset>();
        a->display_name = e.display_name;
        a->source_path = e.source_path;
        a->modified_in_memory = e.is_edited;
        a->provenance = e.provenance;
        a->sub_flags = e.sub_flags;
        a->watermarked = e.watermarked;
        for (const auto& s : e.singers) a->singers.push_back(wauvio::make_singer_tag(s.id, s.gen));
        a->sample_rate = loaded.sample_rate;
        const int from = (e.sample_rate > 0u) ? static_cast<int>(e.sample_rate) : sr;
        const auto channel = [&](const std::vector<std::int16_t>& pcm) {
            auto x = pcm16ToFloat(pcm);
            return from == sr ? x : wauvio::fx::resample_linear(x, from, sr);
        };
        a->left = channel(e.left);
        a->right = (e.right.size() == e.left.size()) ? channel(e.right) : a->left;
        loaded.registerAsset(a);
        asset_ids[i] = a->id;
    }

    std::unordered_map<std::string, std::uint64_t> from_disk;   // clips of the same file share its audio
    for (auto& ft : d.tracks) {
        Track t;
        t.id = loaded.allocateId();
        t.name = ft.name;
        t.type = (static_cast<std::uint8_t>(ft.type) <= 2u) ? ft.type : TrackType::Audio;
        t.color = ft.color;
        t.gain = finite(ft.gain, 0.0f, 2.0f, 0.85f);
        t.pan = finite(ft.pan, -1.0f, 1.0f, 0.0f);
        t.mute = ft.mute;
        t.solo = ft.solo;
        t.record_arm = ft.record_arm;
        t.in_front = ft.in_front;
        t.send_reverb = finite(ft.send_reverb, 0.0f, 1.0f, 0.0f);
        t.send_delay = finite(ft.send_delay, 0.0f, 1.0f, 0.0f);
        t.fx_chain = takeFx(std::move(ft.fx_chain));
        t.vocoder = ft.vocoder;
        t.sidechain = ft.sidechain;

        for (const auto& mc : ft.clips) {
            Clip c = clipFromFile(mc, loaded.allocateId());
            if (t.type == TrackType::Audio) {
                const auto i = static_cast<std::size_t>(std::max(0, mc.embedded_asset_index));
                if (mc.embedded_asset_index >= 0 && i < asset_ids.size() && asset_ids[i] != 0u) {
                    c.asset_id = asset_ids[i];
                } else if (!mc.audio_path.empty()) {
                    if (const auto it = from_disk.find(mc.audio_path); it != from_disk.end()) {
                        c.asset_id = it->second;
                    } else if (auto imp = melovio::engine::importAudioFile(mc.audio_path, loaded.sample_rate); imp.ok()) {
                        loaded.registerAsset(imp.asset);
                        from_disk[mc.audio_path] = imp.asset->id;
                        c.asset_id = imp.asset->id;
                    }
                }
            }
            t.clips.push_back(std::move(c));
        }

        t.vocal = std::move(ft.vocal);
        t.vocal.vocal_generation = (t.vocal.vocal_generation >= 1 && t.vocal.vocal_generation <= 4) ? t.vocal.vocal_generation : 3;
        for (auto& n : t.vocal.notes) n.id = loaded.allocateId();
        t.midi = std::move(ft.midi);
        if (t.midi.instrument_name.empty()) t.midi.instrument_name = "AcousticGrandPiano";
        if (static_cast<std::uint8_t>(t.midi.source) > static_cast<std::uint8_t>(MidiSource::GeneralMidi)) t.midi.source = MidiSource::Named;
        for (auto& n : t.midi.notes) n.id = loaded.allocateId();

        // Tracks with notes are rendered in the background; the others have nothing to do.
        const auto markRender = [](auto& part, bool wanted) {
            part.content_version = wanted ? 2u : 1u;
            part.rendered_version = wanted ? 0u : 1u;
        };
        markRender(t.vocal, t.type == TrackType::VocalSynth && !t.vocal.notes.empty());
        markRender(t.midi, t.type == TrackType::Midi && !t.midi.notes.empty());
        loaded.tracks.push_back(std::move(t));
    }

    for (std::size_t i = 0u; i < loaded.tracks.size(); ++i)
        eachRetuneSetting(loaded.tracks[i].vocal.retune, [&](const char* name, double& x) {
            for (const auto& e : d.extras) if (e.track == static_cast<std::int32_t>(i) && e.name == name) x = e.number;
        });

    const auto trackId = [&](std::int32_t i) {
        return (i >= 0 && static_cast<std::size_t>(i) < loaded.tracks.size()) ? loaded.tracks[static_cast<std::size_t>(i)].id : 0u;
    };
    for (std::size_t i = 0u; i < loaded.tracks.size(); ++i) {
        loaded.tracks[i].vocoder.voice_track = trackId(d.tracks[i].vocoder_voice);
        loaded.tracks[i].sidechain.key_track = trackId(d.tracks[i].sidechain_key);
    }

    for (const auto& e : d.extras) {
        if (e.track != kWholeProject) continue;
        if (e.name == "node_graph") loaded.masl.node_graph_path = e.text;
        else if (e.name == "loop_start") loaded.loop_start_sec = finite(e.number, 0.0, 1e6, 0.0);
        else if (e.name == "loop_end") loaded.loop_end_sec = finite(e.number, 0.0, 1e6, 0.0);
    }
    for (auto& t : loaded.tracks) alignNotesWithClips(loaded, t);

    if (!loaded.tracks.empty()) loaded.selected_track_id = loaded.tracks.front().id;
    loaded.markEngineDirty();
    project = std::move(loaded);
    return true;
}

format::MvpDocument projectToWauvio(const Project& project, std::vector<std::string>* left_out) {
    const auto lost = [&](std::string what) { if (left_out) left_out->push_back(std::move(what)); };
    const auto fxToWauvio = [&](const std::vector<FxSlotState>& chain, const std::string& where) {
        std::vector<format::MvpFxSlot> out;
        for (const auto& s : chain) {
            switch (s.type) {   // what Wauvio's render_mvp() plays
                case FxType::Utility: case FxType::EQ: case FxType::Compressor: case FxType::Limiter: case FxType::Gate:
                case FxType::Saturator: case FxType::Bitcrusher: case FxType::StereoChorus: case FxType::StereoDelay:
                case FxType::StereoImager: case FxType::FdnReverb: break;
                default:
                    if (!s.bypass) lost(where + ": " + fxTypeName(s.type));
                    continue;
            }
            if (s.type == FxType::EQ && !s.bypass && s.params[8] < 19900.0f) lost(where + ": the low pass of the equaliser");
            format::MvpFxSlot m;
            m.type = static_cast<std::uint8_t>(s.type);
            m.bypass = s.bypass;
            std::copy_n(s.params.begin(), m.params.size(), m.params.begin());
            m.extra_path = s.extra_path;
            out.push_back(std::move(m));
        }
        return out;
    };

    format::MvpDocument d;
    d.name = project.name;
    d.bpm = project.bpm;
    d.time_sig_num = project.time_sig_num;
    d.time_sig_den = project.time_sig_den;
    d.sample_rate = project.sample_rate;
    d.master_gain = project.master_gain;
    d.master_fx_chain = fxToWauvio(project.master_fx_chain, "Master");
    const auto& m = project.mastering;
    d.master_settings = {m.enabled, m.preset, m.target_lufs, m.ceiling_dbtp, m.glue, m.saturation, m.width, m.tilt_db, m.bass_mono};
    if (project.smart_duck > 0.0f) lost("Smart ducking");

    std::unordered_map<std::uint64_t, std::int32_t> embedded;
    for (const auto& t : project.tracks) {
        const auto& v = t.vocal;
        const bool plays_itself =
            (t.type == TrackType::VocalSynth) ? v.vocal_generation == 3 :
            (t.type == TrackType::Midi) ? (t.midi.source == MidiSource::Named || t.midi.source == MidiSource::SoundFont) : false;

        format::MvpTrack o;
        o.name = t.name;
        o.type = plays_itself ? static_cast<std::uint8_t>(t.type) : 0u;
        o.color = t.color;
        o.gain = t.gain;
        o.pan = t.pan;
        o.mute = t.mute;
        o.solo = t.solo;
        o.record_arm = t.record_arm;
        o.send_reverb = t.send_reverb;
        o.send_delay = t.send_delay;
        if (t.send_reverb > 0.0f || t.send_delay > 0.0f) lost(t.name + ": sends");
        if (t.vocoder.enabled) lost(t.name + ": vocoder");
        if (t.sidechain.enabled) lost(t.name + ": sidechain");
        o.fx_chain = fxToWauvio(t.fx_chain, t.name);

        for (const auto& c : t.clips) {
            auto mc = clipToFile(c);
            if (playsNotes(t)) mc.source_offset_sec = c.start_sec;
            const auto a = plays_itself ? nullptr : project.findAsset(c.asset_id);
            if (a) {
                mc.audio_path = a->source_path;
                if (needsEmbedding(*a)) {
                    const auto [it, fresh] = embedded.try_emplace(a->id, static_cast<std::int32_t>(d.embedded_assets.size()));
                    if (fresh) d.embedded_assets.push_back({a->display_name, a->source_path, a->sample_rate, a->left, a->right});
                    mc.embedded_asset_index = it->second;
                }
            }
            o.clips.push_back(std::move(mc));
        }

        if (plays_itself && t.type == TrackType::VocalSynth) {
            auto& w = o.vocal;
            w.vocal_generation = 3;
            w.voice_id = v.voice_id;
            w.external_voicebank_path = v.external_voicebank_path;
            w.persona_name = v.persona_name;
            w.persona_amount = v.persona_amount;
            w.natural_amount = v.natural_amount;
            w.auto_expression = v.auto_expression;
            w.humanize_on = v.humanize_on;
            float* const controls[kVoiceControls] = {&w.elision, &w.phrase_shaping, &w.fast_clarity, &w.fricative_polish, &w.body_warmth,
                                                     &w.low_reg_identity, &w.transition_glue, &w.glottal_realism, &w.open_tract,
                                                     &w.source_realism, &w.coart_bursts, &w.head_bloom, &w.micro_prosody};
            if (v.controls_custom) for (std::size_t i = 0u; i < kVoiceControls; ++i) *controls[i] = v.controls[i];
            if (v.realism_on) lost(t.name + ": realism");
            if (v.retune.enabled) lost(t.name + ": Retune");
            if (v.noise_blend > 0.0f) lost(t.name + ": noise blend");
            if (!v.persona_b.empty()) lost(t.name + ": persona blend");
            if (!v.expr_lanes[13].empty() || !v.expr_lanes[14].empty()) lost(t.name + ": vibrato lanes");
            w.phrasing_preset = v.phrasing_preset;
            w.phrasing_amount = v.phrasing_amount;
            w.vocal_fx_preset = v.vocal_fx_preset;
            w.mic_proximity = v.mic_proximity;
            w.mic_air = v.mic_air;
            w.mic_de_ess = v.mic_de_ess;
            w.mic_mouth_noise = v.mic_mouth_noise;
            w.ensemble_doubles = v.ensemble_doubles;
            w.ensemble_harmony_semitones = v.ensemble_harmony_semitones;
            w.ensemble_harmony_gain = v.ensemble_harmony_gain;
            w.phrase_pitch_curve = v.phrase_pitch_curve;
            std::copy_n(v.expr_lanes.begin(), w.expr_lanes.size(), w.expr_lanes.begin());
            for (const auto& n : v.notes)
                w.notes.push_back({n.start_sec, n.duration_sec, n.midi_note, n.lyric, n.velocity, n.ornament, n.ornament_depth,
                                   n.vibrato_depth, n.vibrato_rate, n.vibrato_delay, n.vibrato_fade, n.portamento, n.speech_mode,
                                   n.speech_kind, n.speech_accent, n.pitch_bend, n.phrasing_preset, n.phrasing_amount});
        } else if (plays_itself) {
            o.midi.instrument_name = t.midi.instrument_name;
            if (t.midi.source == MidiSource::SoundFont) o.midi.sf2_path = t.midi.sf2_path;
            o.midi.sf2_bank = t.midi.sf2_bank;
            o.midi.sf2_program = t.midi.sf2_program;
            bool plain = true;
            for (const auto& n : t.midi.notes) {
                o.midi.notes.push_back({n.start_sec, n.duration_sec, n.midi_note, n.velocity});
                plain = plain && n.volume == 1.0f && n.expression == 1.0f && n.pan == 0.0f && n.articulation == 0 && n.glide_from < 0 &&
                        n.bend == 0.0f && n.bend_curve.empty() && n.level_curve.empty();
            }
            if (!plain) lost(t.name + ": the volume, bends, slides, pan and articulation of single notes");
        }
        d.tracks.push_back(std::move(o));
    }
    return d;
}

bool exportWauvioMvp(const Project& project, const std::string& path, std::vector<std::string>* left_out, std::string* err) {
    const auto d = projectToWauvio(project, left_out);
    const auto r = cask::try_save(path, d, cask::SaveOptions{d.embedded_assets.empty(), false});
    if (!r.ok() && err) *err = r.error();
    return r.ok();
}

} // namespace melovio::state
