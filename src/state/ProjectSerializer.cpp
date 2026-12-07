#include "ProjectSerializer.hpp"

#include "../engine/AudioImporter.hpp"

#include <wauvio/fx.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <unordered_map>

namespace melovio::state {

namespace {
melovio::format::MvpFxSlot toMvpFx(const FxSlotState& s) {
    melovio::format::MvpFxSlot m;
    m.type = static_cast<std::uint8_t>(s.type);
    m.bypass = s.bypass;
    m.params = s.params;
    m.extra_path = s.extra_path;
    return m;
}

FxSlotState fromMvpFx(const melovio::format::MvpFxSlot& m, std::uint64_t id) {
    FxSlotState s;
    s.id = id;
    s.type = (m.type < static_cast<std::uint8_t>(FxType::Count))
        ? static_cast<FxType>(m.type)
        : FxType::Utility;
    s.bypass = m.bypass;
    s.params = m.params;
    s.extra_path = m.extra_path;
    return s;
}

std::vector<std::int16_t> floatToPcm16(const std::vector<float>& src) {
    std::vector<std::int16_t> out(src.size());
    for (std::size_t i = 0u; i < src.size(); ++i) {
        const float v = std::isfinite(src[i]) ? src[i] : 0.0f;
        const float clamped = std::clamp(v, -1.0f, 1.0f);
        out[i] = static_cast<std::int16_t>(std::lrintf(clamped * 32767.0f));
    }
    return out;
}

std::vector<float> pcm16ToFloat(const std::vector<std::int16_t>& src) {
    std::vector<float> out(src.size());
    constexpr float kScale = 1.0f / 32767.0f;
    for (std::size_t i = 0u; i < src.size(); ++i) {
        out[i] = static_cast<float>(src[i]) * kScale;
    }
    return out;
}
} // namespace

melovio::format::MvpDocument projectToMvp(const Project& project) {
    melovio::format::MvpDocument doc;
    doc.schema_version = 3u;
    doc.name = project.name;
    doc.bpm = project.bpm;
    doc.time_sig_num = project.time_sig_num;
    doc.time_sig_den = project.time_sig_den;
    doc.sample_rate = project.sample_rate;
    doc.master_gain = project.master_gain;

    // Persist linked MASL animation script metadata (never embedding animation frames)
    doc.masl.script_path = project.masl.script_path;
    doc.masl.enabled = project.masl.enabled;
    doc.masl.time_offset_sec = project.masl.time_offset_sec;
    doc.masl.preview_width = project.masl.preview_width;
    doc.masl.preview_height = project.masl.preview_height;

    for (const auto& fx : project.master_fx_chain) {
        doc.master_fx_chain.push_back(toMvpFx(fx));
    }

    // Deduplicate embedded audio assets; ONLY embed generated (no source_path) or destructively edited audio!
    // Unmodified file-backed audio clips store only their path reference to prevent 100+ MB .mvp bloat.
    std::unordered_map<std::uint64_t, std::int32_t> asset_to_embedded_idx;

    for (const auto& t : project.tracks) {
        melovio::format::MvpTrack mt;
        mt.name = t.name;
        mt.type = static_cast<std::uint8_t>(t.type);
        mt.color = t.color;
        mt.gain = t.gain;
        mt.pan = t.pan;
        mt.mute = t.mute;
        mt.solo = t.solo;
        mt.record_arm = t.record_arm;
        mt.send_reverb = t.send_reverb;
        mt.send_delay = t.send_delay;

        for (const auto& fx : t.fx_chain) mt.fx_chain.push_back(toMvpFx(fx));

        if (t.type == TrackType::Audio) {
            for (const auto& c : t.clips) {
                melovio::format::MvpClip mc;
                mc.name = c.name;
                if (auto a = project.findAsset(c.asset_id)) {
                    mc.audio_path = a->source_path;
                    std::error_code ec;
                    const bool has_disk_file = !a->source_path.empty() && std::filesystem::exists(a->source_path, ec);
                    const bool needs_embed = (!a->left.empty()) && (!has_disk_file || a->modified_in_memory);
                    if (needs_embed) {
                        auto it = asset_to_embedded_idx.find(a->id);
                        if (it != asset_to_embedded_idx.end()) {
                            mc.embedded_asset_index = it->second;
                        } else {
                            const auto idx = static_cast<std::int32_t>(doc.embedded_assets.size());
                            melovio::format::MvpEmbeddedAsset ea;
                            ea.display_name = a->display_name;
                            ea.source_path = a->source_path;
                            ea.sample_rate = a->sample_rate;
                            ea.is_edited = a->modified_in_memory;
                            ea.left_pcm16 = floatToPcm16(a->left);
                            if (a->right.size() == a->left.size() && a->right != a->left) {
                                ea.right_pcm16 = floatToPcm16(a->right);
                            }
                            doc.embedded_assets.push_back(std::move(ea));
                            asset_to_embedded_idx[a->id] = idx;
                            mc.embedded_asset_index = idx;
                        }
                    }
                }
                mc.start_sec = c.start_sec;
                mc.duration_sec = c.duration_sec;
                mc.source_offset_sec = c.source_offset_sec;
                mc.fade_in_sec = c.fade_in_sec;
                mc.fade_out_sec = c.fade_out_sec;
                mc.gain = c.gain;
                mt.clips.push_back(std::move(mc));
            }
        } else {
            // Persist clip placement metadata (start_sec, fades, gain) for VocalSynth & MIDI tracks
            // without embedding synthesized PCM (re-synthesized on load, preserving timeline position).
            for (const auto& c : t.clips) {
                melovio::format::MvpClip mc;
                mc.name = c.name;
                mc.embedded_asset_index = -1;
                mc.start_sec = c.start_sec;
                mc.duration_sec = c.duration_sec;
                mc.source_offset_sec = c.source_offset_sec;
                mc.fade_in_sec = c.fade_in_sec;
                mc.fade_out_sec = c.fade_out_sec;
                mc.gain = c.gain;
                mt.clips.push_back(std::move(mc));
            }
        }

        // Vocal data (all generations V1/V2/V3 + notes + curves + expression lanes)
        mt.vocal.vocal_generation = t.vocal.vocal_generation;
        mt.vocal.voice_id = t.vocal.voice_id;
        mt.vocal.external_voicebank_path = t.vocal.external_voicebank_path;
        mt.vocal.persona_name = t.vocal.persona_name;
        mt.vocal.persona_amount = t.vocal.persona_amount;
        mt.vocal.natural_amount = t.vocal.natural_amount;
        mt.vocal.auto_expression = t.vocal.auto_expression;
        mt.vocal.humanize_on = t.vocal.humanize_on;
        mt.vocal.vocal_fx_preset = t.vocal.vocal_fx_preset;
        mt.vocal.mic_proximity = t.vocal.mic_proximity;
        mt.vocal.mic_air = t.vocal.mic_air;
        mt.vocal.mic_de_ess = t.vocal.mic_de_ess;
        mt.vocal.mic_mouth_noise = t.vocal.mic_mouth_noise;
        mt.vocal.ensemble_doubles = t.vocal.ensemble_doubles;
        mt.vocal.ensemble_harmony_semitones = t.vocal.ensemble_harmony_semitones;
        mt.vocal.ensemble_harmony_gain = t.vocal.ensemble_harmony_gain;
        mt.vocal.phrase_pitch_curve = t.vocal.phrase_pitch_curve;
        mt.vocal.expr_lanes = t.vocal.expr_lanes;
        mt.vocal.notes.reserve(t.vocal.notes.size());
        for (const auto& n : t.vocal.notes) {
            melovio::format::MvpVocalNote mn;
            mn.start_sec = n.start_sec;
            mn.duration_sec = n.duration_sec;
            mn.midi_note = n.midi_note;
            mn.lyric = n.lyric;
            mn.velocity = n.velocity;
            mn.ornament = n.ornament;
            mn.ornament_depth = n.ornament_depth;
            mn.vibrato_depth = n.vibrato_depth;
            mn.vibrato_rate = n.vibrato_rate;
            mn.vibrato_delay = n.vibrato_delay;
            mn.vibrato_fade = n.vibrato_fade;
            mn.portamento = n.portamento;
            mn.speech_mode = n.speech_mode;
            mn.speech_kind = n.speech_kind;
            mn.speech_accent = n.speech_accent;
            mn.pitch_bend = n.pitch_bend;
            mt.vocal.notes.push_back(std::move(mn));
        }

        // MIDI track data
        mt.midi.instrument_name = t.midi.instrument_name;
        mt.midi.sf2_path = t.midi.sf2_path;
        mt.midi.sf2_bank = t.midi.sf2_bank;
        mt.midi.sf2_program = t.midi.sf2_program;
        mt.midi.notes.reserve(t.midi.notes.size());
        for (const auto& n : t.midi.notes) {
            melovio::format::MvpMidiNote mn;
            mn.start_sec = n.start_sec;
            mn.duration_sec = n.duration_sec;
            mn.midi_note = n.midi_note;
            mn.velocity = n.velocity;
            mt.midi.notes.push_back(mn);
        }

        doc.tracks.push_back(std::move(mt));
    }

    return doc;
}

bool saveProjectMvp(const Project& project, const std::string& path, std::string* err) {
    const auto doc = projectToMvp(project);
    auto r = melovio::format::saveMvpDocument(path, doc);
    if (!r.ok()) {
        if (err) *err = r.error();
        return false;
    }
    return true;
}

bool loadProjectMvp(Project& project, const std::string& path, std::uint32_t sample_rate, std::string* err) {
    auto r = melovio::format::loadMvpDocument(path);
    if (!r.ok()) {
        if (err) *err = r.error();
        return false;
    }
    const auto& doc = r.value();

    Project loaded;
    loaded.name = doc.name;
    loaded.bpm = std::isfinite(doc.bpm) ? std::clamp(doc.bpm, 20.0, 999.0) : 120.0;
    loaded.time_sig_num = std::clamp(doc.time_sig_num, 1, 32);
    loaded.time_sig_den = (doc.time_sig_den == 2 || doc.time_sig_den == 4 ||
                           doc.time_sig_den == 8 || doc.time_sig_den == 16)
        ? doc.time_sig_den : 4;
    loaded.sample_rate = (sample_rate > 0u) ? sample_rate : ((doc.sample_rate > 0u) ? doc.sample_rate : 48000u);
    loaded.master_gain = std::isfinite(doc.master_gain) ? std::clamp(doc.master_gain, 0.0f, 2.0f) : 0.85f;

    loaded.masl.script_path = doc.masl.script_path;
    loaded.masl.enabled = doc.masl.enabled;
    loaded.masl.time_offset_sec = std::isfinite(doc.masl.time_offset_sec) ? doc.masl.time_offset_sec : 0.0;
    loaded.masl.preview_width = (doc.masl.preview_width > 0) ? doc.masl.preview_width : 1280;
    loaded.masl.preview_height = (doc.masl.preview_height > 0) ? doc.masl.preview_height : 720;

    for (const auto& fx : doc.master_fx_chain) {
        loaded.master_fx_chain.push_back(fromMvpFx(fx, loaded.allocateId()));
    }

    // Restore embedded audio assets (supports both compact PCM16 and legacy float PCM)
    std::vector<std::uint64_t> restored_asset_ids(doc.embedded_assets.size(), 0u);
    for (std::size_t i = 0u; i < doc.embedded_assets.size(); ++i) {
        const auto& ea = doc.embedded_assets[i];
        std::vector<float> src_l;
        std::vector<float> src_r;
        bool is_mono = false;
        if (!ea.left_pcm16.empty()) {
            src_l = pcm16ToFloat(ea.left_pcm16);
            if (!ea.right_pcm16.empty() && ea.right_pcm16.size() == ea.left_pcm16.size()) {
                src_r = pcm16ToFloat(ea.right_pcm16);
            } else {
                is_mono = true;
                src_r = src_l;
            }
        } else if (!ea.left.empty()) {
            src_l = ea.left;
            if (ea.right.size() == ea.left.size()) {
                src_r = ea.right;
            } else {
                is_mono = true;
                src_r = ea.left;
            }
        } else {
            continue;
        }

        auto asset = std::make_shared<AudioAsset>();
        asset->display_name = ea.display_name;
        asset->source_path = ea.source_path;
        asset->modified_in_memory = ea.is_edited;
        const std::uint32_t src_sr = (ea.sample_rate > 0u) ? ea.sample_rate : loaded.sample_rate;
        asset->sample_rate = loaded.sample_rate;
        if (src_sr == loaded.sample_rate) {
            asset->left = std::move(src_l);
            asset->right = std::move(src_r);
        } else {
            asset->left = wauvio::fx::resample_linear(src_l, static_cast<int>(src_sr), static_cast<int>(loaded.sample_rate));
            asset->right = (is_mono || src_r == src_l)
                ? asset->left
                : wauvio::fx::resample_linear(src_r, static_cast<int>(src_sr), static_cast<int>(loaded.sample_rate));
        }
        loaded.registerAsset(asset);
        restored_asset_ids[i] = asset->id;
    }

    // Cache decoded disk files by path so repeated clips never decode/resample the same audio file twice
    std::unordered_map<std::string, std::uint64_t> disk_path_to_asset_id;

    for (const auto& mt : doc.tracks) {
        Track t;
        t.id = loaded.allocateId();
        t.name = mt.name;
        t.type = (mt.type <= 2u) ? static_cast<TrackType>(mt.type) : TrackType::Audio;
        t.color = mt.color;
        t.gain = std::isfinite(mt.gain) ? std::clamp(mt.gain, 0.0f, 2.0f) : 0.85f;
        t.pan = std::isfinite(mt.pan) ? std::clamp(mt.pan, -1.0f, 1.0f) : 0.0f;
        t.mute = mt.mute;
        t.solo = mt.solo;
        t.record_arm = mt.record_arm;
        t.send_reverb = std::isfinite(mt.send_reverb) ? std::clamp(mt.send_reverb, 0.0f, 1.0f) : 0.0f;
        t.send_delay = std::isfinite(mt.send_delay) ? std::clamp(mt.send_delay, 0.0f, 1.0f) : 0.0f;

        for (const auto& fx : mt.fx_chain) {
            t.fx_chain.push_back(fromMvpFx(fx, loaded.allocateId()));
        }

        if (t.type == TrackType::Audio) {
            for (const auto& mc : mt.clips) {
                Clip c;
                c.id = loaded.allocateId();
                c.name = mc.name;
                c.start_sec = mc.start_sec;
                c.duration_sec = mc.duration_sec;
                c.source_offset_sec = mc.source_offset_sec;
                c.fade_in_sec = mc.fade_in_sec;
                c.fade_out_sec = mc.fade_out_sec;
                c.gain = mc.gain;

                if (mc.embedded_asset_index >= 0 &&
                    static_cast<std::size_t>(mc.embedded_asset_index) < restored_asset_ids.size() &&
                    restored_asset_ids[static_cast<std::size_t>(mc.embedded_asset_index)] != 0u) {
                    c.asset_id = restored_asset_ids[static_cast<std::size_t>(mc.embedded_asset_index)];
                } else if (!mc.audio_path.empty()) {
                    auto it = disk_path_to_asset_id.find(mc.audio_path);
                    if (it != disk_path_to_asset_id.end()) {
                        c.asset_id = it->second;
                    } else {
                        auto imp = melovio::engine::importAudioFile(mc.audio_path, loaded.sample_rate);
                        if (imp.ok()) {
                            loaded.registerAsset(imp.asset);
                            disk_path_to_asset_id[mc.audio_path] = imp.asset->id;
                            c.asset_id = imp.asset->id;
                        }
                    }
                }
                t.clips.push_back(std::move(c));
            }
        } else {
            // Restore saved clip placement metadata for VocalSynth & MIDI tracks;
            // asset_id remains 0 until background synthesis attaches the rendered buffer in-place.
            for (const auto& mc : mt.clips) {
                Clip c;
                c.id = loaded.allocateId();
                c.name = mc.name;
                c.asset_id = 0u;
                c.start_sec = std::max(0.0, mc.start_sec);
                c.duration_sec = std::max(0.01, mc.duration_sec);
                c.source_offset_sec = std::max(0.0, mc.source_offset_sec);
                c.fade_in_sec = std::max(0.0, mc.fade_in_sec);
                c.fade_out_sec = std::max(0.0, mc.fade_out_sec);
                c.gain = std::isfinite(mc.gain) ? std::clamp(mc.gain, 0.0f, 4.0f) : 1.0f;
                t.clips.push_back(std::move(c));
            }
        }

        // Restore Vocal track state
        t.vocal.vocal_generation = (mt.vocal.vocal_generation >= 1 && mt.vocal.vocal_generation <= 3)
            ? mt.vocal.vocal_generation : 3;
        t.vocal.voice_id = mt.vocal.voice_id;
        t.vocal.external_voicebank_path = mt.vocal.external_voicebank_path;
        t.vocal.persona_name = mt.vocal.persona_name;
        t.vocal.persona_amount = mt.vocal.persona_amount;
        t.vocal.natural_amount = mt.vocal.natural_amount;
        t.vocal.auto_expression = mt.vocal.auto_expression;
        t.vocal.humanize_on = mt.vocal.humanize_on;
        t.vocal.vocal_fx_preset = mt.vocal.vocal_fx_preset;
        t.vocal.mic_proximity = mt.vocal.mic_proximity;
        t.vocal.mic_air = mt.vocal.mic_air;
        t.vocal.mic_de_ess = mt.vocal.mic_de_ess;
        t.vocal.mic_mouth_noise = mt.vocal.mic_mouth_noise;
        t.vocal.ensemble_doubles = mt.vocal.ensemble_doubles;
        t.vocal.ensemble_harmony_semitones = mt.vocal.ensemble_harmony_semitones;
        t.vocal.ensemble_harmony_gain = mt.vocal.ensemble_harmony_gain;
        t.vocal.phrase_pitch_curve = mt.vocal.phrase_pitch_curve;
        t.vocal.expr_lanes = mt.vocal.expr_lanes;
        t.vocal.notes.reserve(mt.vocal.notes.size());
        for (const auto& mn : mt.vocal.notes) {
            VocalNoteData n;
            n.id = loaded.allocateId();
            n.start_sec = mn.start_sec;
            n.duration_sec = mn.duration_sec;
            n.midi_note = mn.midi_note;
            n.lyric = mn.lyric;
            n.velocity = mn.velocity;
            n.ornament = mn.ornament;
            n.ornament_depth = mn.ornament_depth;
            n.vibrato_depth = mn.vibrato_depth;
            n.vibrato_rate = mn.vibrato_rate;
            n.vibrato_delay = mn.vibrato_delay;
            n.vibrato_fade = mn.vibrato_fade;
            n.portamento = mn.portamento;
            n.speech_mode = mn.speech_mode;
            n.speech_kind = mn.speech_kind;
            n.speech_accent = mn.speech_accent;
            n.pitch_bend = mn.pitch_bend;
            t.vocal.notes.push_back(std::move(n));
        }
        // Only trigger background synthesis on load for tracks that actually have notes
        if (t.type == TrackType::VocalSynth && !t.vocal.notes.empty()) {
            t.vocal.content_version = 2u;
            t.vocal.rendered_version = 0u;
        } else {
            t.vocal.content_version = 1u;
            t.vocal.rendered_version = 1u;
        }

        // Restore MIDI track state
        t.midi.instrument_name = mt.midi.instrument_name.empty() ? "AcousticGrandPiano" : mt.midi.instrument_name;
        t.midi.sf2_path = mt.midi.sf2_path;
        t.midi.sf2_bank = mt.midi.sf2_bank;
        t.midi.sf2_program = mt.midi.sf2_program;
        t.midi.notes.reserve(mt.midi.notes.size());
        for (const auto& mn : mt.midi.notes) {
            MidiNoteData n;
            n.id = loaded.allocateId();
            n.start_sec = mn.start_sec;
            n.duration_sec = mn.duration_sec;
            n.midi_note = mn.midi_note;
            n.velocity = mn.velocity;
            t.midi.notes.push_back(n);
        }
        if (t.type == TrackType::Midi && !t.midi.notes.empty()) {
            t.midi.content_version = 2u;
            t.midi.rendered_version = 0u;
        } else {
            t.midi.content_version = 1u;
            t.midi.rendered_version = 1u;
        }

        loaded.tracks.push_back(std::move(t));
    }

    if (!loaded.tracks.empty()) loaded.selected_track_id = loaded.tracks.front().id;
    loaded.markEngineDirty();
    project = std::move(loaded);
    return true;
}

} // namespace melovio::state
