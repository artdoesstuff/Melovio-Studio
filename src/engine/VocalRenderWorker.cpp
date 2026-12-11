#include "VocalRenderWorker.hpp"

#include <melovio/format/mvc_resolver.hpp>
#include <wauvio/vocal/v1.hpp>
#include <wauvio/vocal/v2.hpp>
#include <wauvio/vocal/v3_fx.hpp>
#include <wauvio/vocal/v4.hpp>

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace melovio::engine {

namespace {
constexpr const char* kExprChannelNames[13] = {
    "volume", "brightness", "breath", "tension", "formant_shift", "mouth_open",
    "growl", "tremor", "fry", "air", "register", "reg_auto", "natural"
};

void ensureV2VoicebankDir() {
    namespace fs = std::filesystem;
    if (!wauvio::vocal::v2::voicebank_dir_override().empty()) return;
    const fs::path candidates[] = {
        fs::path("wauvio") / "vocal" / "yune-v2" / "voicebanks",
        fs::path("third_party") / "wauvio" / "wauvio" / "vocal" / "yune-v2" / "voicebanks",
        fs::path("voicebanks") / "yune-v2",
        fs::path("..") / "third_party" / "wauvio" / "wauvio" / "vocal" / "yune-v2" / "voicebanks"
    };
    for (const auto& d : candidates) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) continue;
        for (const auto& entry : fs::directory_iterator(d, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".wvc") {
                wauvio::vocal::v2::set_voicebank_dir(d.string());
                return;
            }
        }
    }
}

wauvio::vocal::v2::VoiceProfile findV2Profile(const std::string& id) {
    ensureV2VoicebankDir();
    if (!id.empty() && id != "neutral") {
        wauvio::vocal::v2::VoiceProfile prof;
        if (wauvio::vocal::v2::make_voice(id, prof)) return prof;
    }
    wauvio::vocal::v2::VoiceProfile yune;
    if (id != "neutral" && wauvio::vocal::v2::make_voice("yune", yune)) return yune;
    return wauvio::vocal::v2::default_profile();
}

struct CachedWvbEntry {
    std::uintmax_t file_size = 0u;
    std::filesystem::file_time_type mtime{};
    std::shared_ptr<const wauvio::vocal::v4::WvbBank> bank;
};

/// Thread-safe cache of loaded Yune V4 WVB2 spectral voicebanks keyed by path + size + mtime.
/// Prevents re-reading 25-37 MB .wvb files from disk on every piano-roll edit.
std::shared_ptr<const wauvio::vocal::v4::WvbBank> loadCachedWvbBank(const std::string& path,
                                                                    std::string* err) {
    namespace fs = std::filesystem;
    static std::mutex cache_mtx;
    static std::unordered_map<std::string, CachedWvbEntry> cache;

    std::error_code ec;
    const auto sz = fs::file_size(path, ec);
    if (ec) {
        if (err) *err = "Cannot stat .wvb file: " + path;
        return nullptr;
    }
    const auto mt = fs::last_write_time(path, ec);
    if (ec) {
        if (err) *err = "Cannot read mtime of .wvb file: " + path;
        return nullptr;
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx);
        auto it = cache.find(path);
        if (it != cache.end() && it->second.file_size == sz && it->second.mtime == mt && it->second.bank) {
            return it->second.bank;
        }
    }

    auto bank = std::make_shared<wauvio::vocal::v4::WvbBank>();
    if (!bank->open(path, err)) return nullptr;
    if (!bank->has_profile()) {
        if (err) *err = path + ": WVB2 bank has no embedded PROF section";
        return nullptr;
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx);
        // Keep cache bounded to 8 banks (~280 MB max)
        if (cache.size() >= 8u && cache.find(path) == cache.end()) {
            cache.erase(cache.begin());
        }
        cache[path] = CachedWvbEntry{sz, mt, bank};
    }
    return bank;
}

wauvio::StereoBuffer applyPostStageV3(wauvio::Buffer&& mono,
                                      const melovio::state::VocalTrackData& vocal,
                                      int sr,
                                      double bpm) {
    using namespace wauvio::vocal::v3;
    MicModel mic;
    mic.proximity = vocal.mic_proximity;
    mic.air = vocal.mic_air;
    mic.de_ess = vocal.mic_de_ess;
    mic.mouth_noise = vocal.mic_mouth_noise;
    const bool use_mic = (mic.proximity > 0.f || mic.air > 0.f ||
                          mic.de_ess > 0.f || mic.mouth_noise > 0.f);
    if (vocal.vocal_fx_preset != "none" && !vocal.vocal_fx_preset.empty()) {
        return process_vocal(std::move(mono), vocal.vocal_fx_preset,
                             use_mic ? &mic : nullptr, sr, bpm);
    }
    if (use_mic) apply_mic(mono, sr, mic);
    return wauvio::pan_mono(mono, 0.0f, sr);
}
} // namespace

VocalRenderWorker::VocalRenderWorker()
    : worker_(&VocalRenderWorker::workerLoop, this) {}

VocalRenderWorker::~VocalRenderWorker() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void VocalRenderWorker::requestTrackRender(std::uint64_t track_id,
                                           const melovio::state::VocalTrackData& vocal,
                                           double bpm,
                                           std::uint32_t sample_rate) {
    Job j;
    j.is_preview = false;
    j.track_id = track_id;
    j.version = vocal.content_version;
    j.bpm = bpm;
    j.sample_rate = sample_rate;
    j.vocal = vocal;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        latest_requested_version_[track_id] = vocal.content_version;
        track_busy_[track_id] = true;
        bool replaced = false;
        for (auto& existing : queue_) {
            if (!existing.is_preview && existing.track_id == track_id) {
                existing = std::move(j);
                replaced = true;
                break;
            }
        }
        if (!replaced) queue_.push_back(std::move(j));
    }
    cv_.notify_one();
}

void VocalRenderWorker::requestVoicePreview(const melovio::format::MvcVoice& mvc,
                                            const std::string& lyric_phrase,
                                            double bpm,
                                            std::uint32_t sample_rate) {
    Job j;
    j.is_preview = true;
    j.bpm = bpm;
    j.sample_rate = sample_rate;
    j.mvc = mvc;
    j.preview_lyric = lyric_phrase;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        preview_busy_.store(true, std::memory_order_relaxed);
        bool replaced = false;
        for (auto& existing : queue_) {
            if (existing.is_preview) {
                existing = std::move(j);
                replaced = true;
                break;
            }
        }
        if (!replaced) queue_.push_back(std::move(j));
    }
    cv_.notify_one();
}

bool VocalRenderWorker::isTrackRendering(std::uint64_t track_id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = track_busy_.find(track_id);
    return (it != track_busy_.end()) && it->second;
}

std::vector<VocalRenderResult> VocalRenderWorker::pollCompleted() {
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<VocalRenderResult> out;
    out.swap(completed_);
    return out;
}

VocalRenderResult VocalRenderWorker::renderTrackSync(std::uint64_t track_id,
                                                     const melovio::state::VocalTrackData& vocal,
                                                     double bpm,
                                                     std::uint32_t sample_rate) {
    VocalRenderResult res;
    res.track_id = track_id;
    res.content_version = vocal.content_version;
    res.is_preview = false;

    const int sr = (sample_rate > 0u) ? static_cast<int>(sample_rate) : 48000;
    auto notes = vocal.notes;
    std::stable_sort(notes.begin(), notes.end(),
                     [](const auto& a, const auto& b) { return a.start_sec < b.start_sec; });

    try {
        wauvio::StereoBuffer stereo;
        std::string display_label = "Yune";

        if (notes.empty()) {
            stereo.resize(1u, 0.0f);
        } else if (vocal.vocal_generation == 1) {
            using namespace wauvio::vocal::v1;
            Singer singer;
            singer.set_tempo(bpm > 0.0 ? bpm : 120.0);
            for (const auto& n : notes) {
                if (n.duration_sec <= 0.005) continue;
                auto ref = singer.note_at(n.start_sec, n.midi_note, n.duration_sec,
                                          n.lyric.empty() ? "あ" : n.lyric, n.velocity);
                ref.portamento(n.portamento);
                if (n.vibrato_depth >= 0.0f) {
                    ref.vibrato(n.vibrato_depth, n.vibrato_rate, n.vibrato_delay, n.vibrato_fade);
                }
                if (!n.pitch_bend.empty()) ref.bend(n.pitch_bend);
            }
            if (!vocal.phrase_pitch_curve.empty()) singer.phrase_pitch_curve(vocal.phrase_pitch_curve);
            wauvio::Buffer mono = singer.render(sr);
            stereo = wauvio::pan_mono(mono, 0.0f, sr);
            display_label = "Yune V1 (Classic)";
        } else if (vocal.vocal_generation == 2) {
            using namespace wauvio::vocal::v2;
            VoiceProfile prof = findV2Profile(vocal.voice_id);
            if (!vocal.external_voicebank_path.empty()) {
                std::string err;
                VoiceProfile ext;
                if (load_profile(vocal.external_voicebank_path, ext, &err)) prof = std::move(ext);
                else res.diagnostics.push_back("V2 bank fallback: " + err);
            }
            display_label = prof.display + " (V2)";
            Singer singer(prof);
            singer.set_tempo(bpm > 0.0 ? bpm : 120.0);
            singer.natural(vocal.natural_amount);
            singer.auto_expression(vocal.auto_expression);
            if (vocal.humanize_on) singer.humanize();
            if (!vocal.persona_name.empty() && vocal.persona_name != "Normal") {
                singer.persona(vocal.persona_name, vocal.persona_amount);
            }
            for (const auto& n : notes) {
                if (n.duration_sec <= 0.005) continue;
                if (n.speech_mode) {
                    if (n.start_sec > singer.cursor()) singer.rest_sec(n.start_sec - singer.cursor());
                    singer.say(n.lyric, n.duration_sec,
                               n.speech_kind.empty() ? "statement" : n.speech_kind,
                               n.midi_note, n.velocity);
                } else {
                    auto ref = singer.note_at(n.start_sec, n.midi_note, n.duration_sec,
                                              n.lyric.empty() ? "あ" : n.lyric, n.velocity);
                    ref.portamento(n.portamento);
                    if (n.vibrato_depth >= 0.0f) {
                        ref.vibrato(n.vibrato_depth, n.vibrato_rate, n.vibrato_delay, n.vibrato_fade);
                    }
                    Curve bend = n.pitch_bend;
                    if (!n.ornament.empty()) {
                        Curve orn = make_ornament(n.ornament, n.duration_sec, n.ornament_depth);
                        bend = bend.empty() ? std::move(orn) : curve_add(bend, orn);
                    }
                    if (!bend.empty()) ref.bend(bend);
                }
            }
            if (!vocal.phrase_pitch_curve.empty()) singer.phrase_pitch_curve(vocal.phrase_pitch_curve);
            for (std::size_t ch = 0u; ch < melovio::state::VocalTrackData::kNumExprChannels; ++ch) {
                if (!vocal.expr_lanes[ch].empty()) singer.lane(kExprChannelNames[ch], vocal.expr_lanes[ch]);
            }
            res.diagnostics = singer.diagnostics();
            wauvio::Buffer mono = singer.render(sr);
            MicModel mic;
            mic.proximity = vocal.mic_proximity; mic.air = vocal.mic_air;
            mic.de_ess = vocal.mic_de_ess; mic.mouth_noise = vocal.mic_mouth_noise;
            if (mic.proximity > 0.f || mic.air > 0.f || mic.de_ess > 0.f || mic.mouth_noise > 0.f) {
                apply_mic(mono, sr, mic);
            }
            stereo = wauvio::pan_mono(mono, 0.0f, sr);
            if (vocal.vocal_fx_preset != "none" && !vocal.vocal_fx_preset.empty()) {
                stereo = wauvio::vocal::v3::process_vocal(std::move(stereo), vocal.vocal_fx_preset, sr, bpm);
            }
        } else if (vocal.vocal_generation == 4) {
            using namespace wauvio::vocal::v4;
            Voice v4_voice;
            const std::string resolved_wvb =
                melovio::format::resolveV4VoicebankPath(vocal.voice_id, vocal.external_voicebank_path);
            if (!resolved_wvb.empty()) {
                std::string err;
                auto bank = loadCachedWvbBank(resolved_wvb, &err);
                if (bank) {
                    v4_voice.profile = bank->profile();
                    v4_voice.bank = std::move(bank);
                } else {
                    res.diagnostics.push_back("V4 .wvb load failed (" + err + "); using V3 fallback.");
                    v4_voice.profile = melovio::format::findBuiltinVoiceProfile(vocal.voice_id);
                }
            } else if (!vocal.external_voicebank_path.empty()) {
                std::string err;
                if (!melovio::format::loadAnyVoicebank(vocal.external_voicebank_path, v4_voice.profile, &err)) {
                    res.diagnostics.push_back("Voicebank fallback (" + err + ")");
                    v4_voice.profile = melovio::format::findBuiltinVoiceProfile(vocal.voice_id);
                } else {
                    res.diagnostics.push_back("Non-.wvb bank selected under V4; rendering via V3 profile.");
                }
            } else {
                v4_voice.profile = melovio::format::findBuiltinVoiceProfile(vocal.voice_id);
                res.diagnostics.push_back(
                    "Yune V4 bank '" + vocal.voice_id + ".wvb' not found in voicebanks/ "
                    "(rendering with V3 fallback; place .wvb in voicebanks/ or Load .wvb).");
            }

            display_label = v4_voice.profile.display + (v4_voice.bank ? " (V4)" : " (V4->V3)");

            Singer singer(v4_voice);
            singer.set_tempo(bpm > 0.0 ? bpm : 120.0);
            singer.natural(vocal.natural_amount);
            singer.auto_expression(vocal.auto_expression);
            if (vocal.humanize_on) singer.humanize();
            if (!vocal.persona_name.empty() && vocal.persona_name != "Normal") {
                singer.persona(vocal.persona_name, vocal.persona_amount);
            }

            for (const auto& n : notes) {
                if (n.duration_sec <= 0.005) continue;
                if (n.speech_mode) {
                    if (n.start_sec > singer.cursor()) singer.rest_sec(n.start_sec - singer.cursor());
                    singer.say(n.lyric, n.duration_sec,
                               n.speech_kind.empty() ? "statement" : n.speech_kind,
                               n.midi_note, n.velocity, n.speech_accent);
                } else {
                    NoteRef ref = singer.note_at(n.start_sec, n.midi_note, n.duration_sec,
                                                 n.lyric.empty() ? "あ" : n.lyric, n.velocity);
                    ref.portamento(n.portamento);
                    if (n.vibrato_depth >= 0.0f) {
                        ref.vibrato(n.vibrato_depth, n.vibrato_rate, n.vibrato_delay, n.vibrato_fade);
                    }
                    wauvio::vocal::v3::Curve bend = n.pitch_bend;
                    if (!n.ornament.empty()) {
                        wauvio::vocal::v3::Curve orn =
                            wauvio::vocal::v3::make_ornament(n.ornament, n.duration_sec, n.ornament_depth);
                        bend = bend.empty() ? std::move(orn) : wauvio::vocal::v3::curve_add(bend, orn);
                    }
                    if (!bend.empty()) ref.bend(bend);
                }
            }

            if (!vocal.phrase_pitch_curve.empty()) singer.phrase_pitch_curve(vocal.phrase_pitch_curve);
            for (std::size_t ch = 0u; ch < melovio::state::VocalTrackData::kNumExprChannels; ++ch) {
                if (!vocal.expr_lanes[ch].empty()) singer.lane(kExprChannelNames[ch], vocal.expr_lanes[ch]);
            }

            auto diag = singer.diagnostics();
            res.diagnostics.insert(res.diagnostics.end(), diag.begin(), diag.end());

            if (vocal.ensemble_doubles > 0 || vocal.ensemble_harmony_semitones != 0) {
                wauvio::Buffer lead_mono = singer.render(sr);
                stereo = wauvio::pan_mono(lead_mono, 0.0f, sr);

                auto mixStereoLayer = [&](const wauvio::Buffer& layer, float pan, float gain) {
                    auto panned = wauvio::pan_mono(layer, pan, sr);
                    const std::size_t nsz = std::max(stereo.L.size(), panned.L.size());
                    if (stereo.L.size() < nsz) {
                        stereo.L.resize(nsz, 0.0f);
                        stereo.R.resize(nsz, 0.0f);
                    }
                    for (std::size_t i = 0u; i < panned.L.size(); ++i) {
                        stereo.L[i] += panned.L[i] * gain;
                        stereo.R[i] += panned.R[i] * gain;
                    }
                };

                if (vocal.ensemble_doubles > 0) {
                    const float pan_step = (vocal.ensemble_doubles == 1) ? 0.45f : 0.65f;
                    for (int d = 0; d < vocal.ensemble_doubles; ++d) {
                        Singer dbl = singer;
                        dbl.humanize(0.015, 0.06, 0.03, 0.0, static_cast<uint32_t>(d + 2));
                        const float pan = (d % 2 == 0) ? -pan_step : pan_step;
                        mixStereoLayer(dbl.render(sr), pan, 0.42f);
                    }
                }
                if (vocal.ensemble_harmony_semitones != 0) {
                    Singer harm = singer.transposed(vocal.ensemble_harmony_semitones);
                    harm.seed(0xC0FFEEu);
                    mixStereoLayer(harm.render(sr), 0.35f, vocal.ensemble_harmony_gain);
                }

                if (vocal.vocal_fx_preset != "none" && !vocal.vocal_fx_preset.empty()) {
                    stereo = wauvio::vocal::v3::process_vocal(std::move(stereo), vocal.vocal_fx_preset, sr, bpm);
                }
            } else {
                wauvio::Buffer mono = singer.render(sr);
                stereo = applyPostStageV3(std::move(mono), vocal, sr, bpm);
            }
        } else {
            using namespace wauvio::vocal::v3;
            VoiceProfile prof = melovio::format::findBuiltinVoiceProfile(vocal.voice_id);
            if (!vocal.external_voicebank_path.empty()) {
                std::string err;
                VoiceProfile ext_prof;
                if (melovio::format::loadAnyVoicebank(vocal.external_voicebank_path, ext_prof, &err)) {
                    prof = std::move(ext_prof);
                } else {
                    res.diagnostics.push_back("Voicebank fallback (" + err + ")");
                }
            }
            display_label = prof.display + " (V3)";

            Singer singer(prof);
            singer.set_tempo(bpm > 0.0 ? bpm : 120.0);
            singer.natural(vocal.natural_amount);
            singer.auto_expression(vocal.auto_expression);
            if (vocal.humanize_on) singer.humanize();
            if (!vocal.persona_name.empty() && vocal.persona_name != "Normal") {
                singer.persona(vocal.persona_name, vocal.persona_amount);
            }

            for (const auto& n : notes) {
                if (n.duration_sec <= 0.005) continue;
                if (n.speech_mode) {
                    if (n.start_sec > singer.cursor()) singer.rest_sec(n.start_sec - singer.cursor());
                    singer.say(n.lyric, n.duration_sec,
                               n.speech_kind.empty() ? "statement" : n.speech_kind,
                               n.midi_note, n.velocity, n.speech_accent);
                } else {
                    NoteRef ref = singer.note_at(n.start_sec, n.midi_note, n.duration_sec,
                                                 n.lyric.empty() ? "あ" : n.lyric, n.velocity);
                    ref.portamento(n.portamento);
                    if (n.vibrato_depth >= 0.0f) {
                        ref.vibrato(n.vibrato_depth, n.vibrato_rate, n.vibrato_delay, n.vibrato_fade);
                    }
                    Curve bend = n.pitch_bend;
                    if (!n.ornament.empty()) {
                        Curve orn = make_ornament(n.ornament, n.duration_sec, n.ornament_depth);
                        bend = bend.empty() ? std::move(orn) : curve_add(bend, orn);
                    }
                    if (!bend.empty()) ref.bend(bend);
                }
            }

            if (!vocal.phrase_pitch_curve.empty()) singer.phrase_pitch_curve(vocal.phrase_pitch_curve);
            for (std::size_t ch = 0u; ch < melovio::state::VocalTrackData::kNumExprChannels; ++ch) {
                if (!vocal.expr_lanes[ch].empty()) singer.lane(kExprChannelNames[ch], vocal.expr_lanes[ch]);
            }

            auto diag = singer.diagnostics();
            res.diagnostics.insert(res.diagnostics.end(), diag.begin(), diag.end());

            if (vocal.ensemble_doubles > 0 || vocal.ensemble_harmony_semitones != 0) {
                Ensemble ens;
                ens.add(singer, "lead", 0.0f, 1.0f);
                if (vocal.ensemble_doubles > 0) ens.add_double(singer, vocal.ensemble_doubles);
                if (vocal.ensemble_harmony_semitones != 0) {
                    ens.add_harmony(singer, vocal.ensemble_harmony_semitones, "harmony",
                                    0.35f, vocal.ensemble_harmony_gain);
                }
                stereo = ens.render_stereo(sr);
                if (vocal.vocal_fx_preset != "none" && !vocal.vocal_fx_preset.empty()) {
                    stereo = process_vocal(std::move(stereo), vocal.vocal_fx_preset, sr, bpm);
                }
            } else {
                wauvio::Buffer mono = singer.render(sr);
                stereo = applyPostStageV3(std::move(mono), vocal, sr, bpm);
            }
        }

        auto asset = std::make_shared<melovio::state::AudioAsset>();
        asset->display_name = display_label;
        asset->sample_rate = static_cast<std::uint32_t>(sr);
        asset->left = std::move(stereo.L);
        asset->right = std::move(stereo.R);
        res.asset = std::move(asset);
    } catch (const std::exception& e) {
        res.error = e.what();
    } catch (...) {
        res.error = "Unknown vocal synthesis error";
    }

    return res;
}

VocalRenderResult VocalRenderWorker::renderPreviewSync(const melovio::format::MvcVoice& mvc,
                                                       const std::string& lyric_phrase,
                                                       double bpm,
                                                       std::uint32_t sample_rate) {
    using namespace wauvio::vocal::v3;
    VocalRenderResult res;
    res.is_preview = true;

    const int sr = (sample_rate > 0u) ? static_cast<int>(sample_rate) : 48000;
    try {
        VoiceProfile prof = melovio::format::resolveMvcToProfile(mvc);
        Singer singer(prof);
        singer.set_tempo(bpm > 0.0 ? bpm : 120.0);

        std::istringstream iss(lyric_phrase.empty() ? "さ く ら さ く ら" : lyric_phrase);
        std::vector<std::string> tokens;
        std::string tok;
        while (iss >> tok) tokens.push_back(tok);
        if (tokens.empty()) tokens = {"あ", "い", "う", "え", "お"};

        static constexpr int kMelody[] = {64, 67, 69, 71, 72, 71, 69, 67};
        const double beat = 60.0 / (bpm > 0.0 ? bpm : 120.0);
        for (std::size_t i = 0u; i < tokens.size(); ++i) {
            const int midi = kMelody[i % (sizeof(kMelody) / sizeof(kMelody[0]))];
            singer.note_sec(midi, beat * 0.75, tokens[i], 0.8f);
        }

        wauvio::Buffer mono = singer.render(sr);
        MicModel mic;
        mic.proximity = mvc.post.mic_proximity; mic.air = mvc.post.mic_air;
        mic.de_ess = mvc.post.mic_de_ess; mic.mouth_noise = mvc.post.mic_mouth_noise;
        const bool use_mic = (mic.proximity > 0.f || mic.air > 0.f ||
                              mic.de_ess > 0.f || mic.mouth_noise > 0.f);

        wauvio::StereoBuffer stereo;
        if (!mvc.post.vocal_fx_preset.empty() && mvc.post.vocal_fx_preset != "none") {
            stereo = process_vocal(std::move(mono), mvc.post.vocal_fx_preset,
                                   use_mic ? &mic : nullptr, sr, bpm);
        } else {
            if (use_mic) apply_mic(mono, sr, mic);
            stereo = wauvio::pan_mono(mono, 0.0f, sr);
        }

        auto asset = std::make_shared<melovio::state::AudioAsset>();
        asset->display_name = mvc.display_name + " (Preview)";
        asset->sample_rate = static_cast<std::uint32_t>(sr);
        asset->left = std::move(stereo.L);
        asset->right = std::move(stereo.R);
        res.asset = std::move(asset);
        res.diagnostics = singer.diagnostics();
    } catch (const std::exception& e) {
        res.error = e.what();
    } catch (...) {
        res.error = "Unknown vocal preview error";
    }
    return res;
}

void VocalRenderWorker::workerLoop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            job = std::move(queue_.front());
            queue_.pop_front();

            if (!job.is_preview) {
                auto it = latest_requested_version_.find(job.track_id);
                if (it != latest_requested_version_.end() && job.version < it->second) continue;
            }
        }

        VocalRenderResult res;
        try {
            res = job.is_preview
                ? renderPreviewSync(job.mvc, job.preview_lyric, job.bpm, job.sample_rate)
                : renderTrackSync(job.track_id, job.vocal, job.bpm, job.sample_rate);
        } catch (const std::exception& e) {
            res.is_preview = job.is_preview;
            res.track_id = job.track_id;
            res.content_version = job.version;
            res.error = e.what();
        } catch (...) {
            res.is_preview = job.is_preview;
            res.track_id = job.track_id;
            res.content_version = job.version;
            res.error = "Unhandled vocal worker exception";
        }

        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (job.is_preview) {
                bool more_previews = false;
                for (const auto& q : queue_) {
                    if (q.is_preview) { more_previews = true; break; }
                }
                if (!more_previews) preview_busy_.store(false, std::memory_order_relaxed);
                completed_.push_back(std::move(res));
            } else {
                auto it = latest_requested_version_.find(job.track_id);
                const bool is_stale = (it != latest_requested_version_.end() && job.version < it->second);
                if (!is_stale) {
                    track_busy_[job.track_id] = false;
                    completed_.push_back(std::move(res));
                }
            }
        }
    }
}

} // namespace melovio::engine
