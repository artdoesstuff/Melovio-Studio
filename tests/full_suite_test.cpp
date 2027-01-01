#include "engine/AudioImporter.hpp"
#include "dsp/LiveAnalyzers.hpp"
#include "dsp/PeakCacheWorker.hpp"
#include "dsp/RtFxChain.hpp"
#include "dsp/SampleUtils.hpp"
#include "dsp/StftWorker.hpp"
#include "engine/EngineBridge.hpp"
#include "engine/LyricTokenizer.hpp"
#include "engine/MidiFileIO.hpp"
#include "engine/MidiRenderWorker.hpp"
#include "engine/OfflineExporter.hpp"
#include "engine/VocalRenderWorker.hpp"
#include "state/ProjectCommands.hpp"
#include "state/ProjectSerializer.hpp"
#include "state/ProjectState.hpp"
#include "state/UndoStack.hpp"

#include "voice/VoicebankTools.hpp"

#include <wauvio/melovio.hpp>
#include <wauvio/midi.hpp>
#include <wauvio/sfx.hpp>

#define MELOVIO_CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #expr); \
    return 1; } } while (0)
#include <cmath>
#include <limits>
#include <cstdio>
#include <filesystem>
#include <vector>

int main() {
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "melovio_full_test";
    fs::create_directories(tmp_dir);

    // ---- PHASE 3: .mvc Derived Voicebank + Yune V1 / V2 / V3 Synthesis ----
    const fs::path mvc_path = tmp_dir / "yune_bright.mvc";
    const fs::path wvc_path = tmp_dir / "yune_bright.wvc";
    {
        auto mvc = melovio::format::makeMvcFromBase("yune");
        mvc.id = "yune_bright";
        mvc.display_name = "Yune Bright";
        mvc.model.formant_scale = 1.05f;
        mvc.style_overrides["brightness"] = 0.88f;
        MELOVIO_CHECK(melovio::format::saveMvc(mvc_path, mvc).ok());
        MELOVIO_CHECK(melovio::format::exportMvcToWvc(wvc_path, mvc));

        auto loaded = melovio::format::loadMvc(mvc_path);
        MELOVIO_CHECK(loaded.ok());
        MELOVIO_CHECK(loaded.value().display_name == "Yune Bright");
        MELOVIO_CHECK(std::fabs(loaded.value().model.formant_scale - 1.05f) < 1e-5f);

        // Render preview with .mvc
        auto prev = melovio::engine::VocalRenderWorker::renderPreviewSync(loaded.value(), "さ く ら", 120.0, 44100u);
        MELOVIO_CHECK(prev.error.empty());
        MELOVIO_CHECK(prev.asset && prev.asset->numFrames() > 10000u);

        // Verify Yune V1, V2, and V3 track synthesis
        for (int gen = 1; gen <= 3; ++gen) {
            melovio::state::VocalTrackData vt;
            vt.vocal_generation = gen;
            vt.voice_id = (gen == 2) ? "reiha" : "yune";
            melovio::state::VocalNoteData vn;
            vn.id = 1u;
            vn.start_sec = 0.0;
            vn.duration_sec = 0.45;
            vn.midi_note = 69;
            vn.lyric = "あ";
            vt.notes.push_back(vn);
            auto gr = melovio::engine::VocalRenderWorker::renderTrackSync(static_cast<std::uint64_t>(gen), vt, 120.0, 44100u);
            MELOVIO_CHECK(gr.error.empty());
            MELOVIO_CHECK(gr.asset && gr.asset->numFrames() > 4000u);
        }
    }

    // ---- MIDI File Export & Re-Import Round-Trip (.mid) ----
    {
        const fs::path mid_path = tmp_dir / "roundtrip.mid";
        melovio::state::Project p_out;
        p_out.bpm = 128.0;
        melovio::state::Track mt;
        mt.id = p_out.allocateId();
        mt.name = "Lead Piano";
        mt.type = melovio::state::TrackType::Midi;
        mt.midi.instrument_name = "AcousticGrandPiano";
        for (int i = 0; i < 4; ++i) {
            melovio::state::MidiNoteData n;
            n.id = p_out.allocateId();
            n.start_sec = i * 0.5;
            n.duration_sec = 0.4;
            n.midi_note = 60 + i * 2;
            n.velocity = 0.8f;
            mt.midi.notes.push_back(n);
        }
        p_out.tracks.push_back(mt);

        std::string merr;
        MELOVIO_CHECK(melovio::engine::exportProjectToMidiFile(p_out, mid_path.string(), &merr));
        MELOVIO_CHECK(fs::exists(mid_path) && fs::file_size(mid_path) > 32u);

        melovio::state::Project p_in;
        melovio::state::UndoStack undo;
        MELOVIO_CHECK(melovio::engine::importMidiFileToProject(mid_path.string(), p_in, undo, &merr));
        MELOVIO_CHECK(!p_in.tracks.empty());
        std::size_t total_notes = 0u;
        for (const auto& t : p_in.tracks) {
            if (t.type == melovio::state::TrackType::Midi) total_notes += t.midi.notes.size();
        }
        MELOVIO_CHECK(total_notes == 4u);

        // Import MIDI directly into a VocalSynth track
        melovio::state::Track vt_mid;
        vt_mid.id = p_in.allocateId();
        vt_mid.type = melovio::state::TrackType::VocalSynth;
        p_in.tracks.push_back(vt_mid);
        MELOVIO_CHECK(melovio::engine::importMidiFileToVocalTrack(mid_path.string(), p_in, vt_mid.id, undo, &merr));
        MELOVIO_CHECK(p_in.findTrack(vt_mid.id)->vocal.notes.size() == 4u);

        // Verify UTF-8 kana lyric round-trip via SMF 0xFF 0x05 Lyric meta events
        {
            const fs::path vocal_mid = tmp_dir / "vocal_lyrics.mid";
            melovio::state::Project pv;
            pv.bpm = 120.0;
            melovio::state::Track vt_exp;
            vt_exp.id = pv.allocateId();
            vt_exp.name = "Yune Vocal";
            vt_exp.type = melovio::state::TrackType::VocalSynth;
            const char* kKana[3] = {"さ", "く", "ら"};
            for (int k = 0; k < 3; ++k) {
                melovio::state::VocalNoteData vn;
                vn.id = pv.allocateId();
                vn.start_sec = k * 0.5;
                vn.duration_sec = 0.45;
                vn.midi_note = 69 + k;
                vn.lyric = kKana[k];
                vt_exp.vocal.notes.push_back(vn);
            }
            pv.tracks.push_back(vt_exp);
            MELOVIO_CHECK(melovio::engine::exportProjectToMidiFile(pv, vocal_mid.string(), &merr));

            melovio::state::Project pv_in;
            melovio::state::Track vt_dst;
            vt_dst.id = pv_in.allocateId();
            vt_dst.type = melovio::state::TrackType::VocalSynth;
            pv_in.tracks.push_back(vt_dst);
            MELOVIO_CHECK(melovio::engine::importMidiFileToVocalTrack(vocal_mid.string(), pv_in, vt_dst.id, undo, &merr));
            const auto& rnotes = pv_in.findTrack(vt_dst.id)->vocal.notes;
            MELOVIO_CHECK(rnotes.size() == 3u);
            MELOVIO_CHECK(rnotes[0].lyric == "さ" && rnotes[1].lyric == "く" && rnotes[2].lyric == "ら");
        }

        // Verify Shift-JIS kana lyric decoding from raw SMF (VOCALOID/UTAU style)
        {
            using namespace wauvio::midi::track::writer_detail;
            const fs::path sjis_mid = tmp_dir / "vocal_sjis.mid";
            MidiTrackBuilder tb;
            tb.add_tempo(0u, 500000u);
            // Shift-JIS "さ" = 0x82 0xB3, "く" = 0x82 0xAD, "ら" = 0x82 0xE7
            tb.add(0u, {0xFFu, 0x05u, 0x02u, 0x82u, 0xB3u});
            tb.add_note_on(0u, 0, 69, 96); tb.add_note_off(240u, 0, 69);
            tb.add(480u, {0xFFu, 0x05u, 0x02u, 0x82u, 0xADu});
            tb.add_note_on(480u, 0, 71, 96); tb.add_note_off(720u, 0, 71);
            tb.add(960u, {0xFFu, 0x05u, 0x02u, 0x82u, 0xE7u});
            tb.add_note_on(960u, 0, 72, 96); tb.add_note_off(1200u, 0, 72);
            write_file(sjis_mid.string(), 0u, 1u, 480u, {tb.serialize()});

            melovio::state::Project ps_in;
            melovio::state::Track vt_s;
            vt_s.id = ps_in.allocateId();
            vt_s.type = melovio::state::TrackType::VocalSynth;
            ps_in.tracks.push_back(vt_s);
            MELOVIO_CHECK(melovio::engine::importMidiFileToVocalTrack(sjis_mid.string(), ps_in, vt_s.id, undo, &merr));
            const auto& snotes = ps_in.findTrack(vt_s.id)->vocal.notes;
            MELOVIO_CHECK(snotes.size() == 3u);
            MELOVIO_CHECK(snotes[0].lyric == "さ" && snotes[1].lyric == "く" && snotes[2].lyric == "ら");
        }

        // Verify LyricTokenizer (Kana/Mora combining + Romaji + <tag> + Words)
        auto tk_kana = melovio::engine::tokenizeLyrics("しゃくらー <laugh>", melovio::engine::LyricSplitMode::KanaMora);
        MELOVIO_CHECK(tk_kana.size() == 4u && tk_kana[0] == "しゃ" && tk_kana[1] == "く" && tk_kana[2] == "らー" && tk_kana[3] == "<laugh>");
        auto tk_rom = melovio::engine::tokenizeLyrics("sakura", melovio::engine::LyricSplitMode::KanaMora);
        MELOVIO_CHECK(tk_rom.size() == 3u && tk_rom[0] == "sa" && tk_rom[1] == "ku" && tk_rom[2] == "ra");
        auto tk_w = melovio::engine::tokenizeLyrics("hello world\ntest", melovio::engine::LyricSplitMode::Words);
        MELOVIO_CHECK(tk_w.size() == 3u && tk_w[0] == "hello" && tk_w[2] == "test");
    }

    // ---- PHASE 4: STFT Spectrogram, SampleUtils & LiveAnalyzers (BS.1770 LUFS) ----
    {
        melovio::state::AudioAsset asset;
        asset.id = 42u;
        asset.sample_rate = 48000u;
        asset.left.resize(48000u);
        asset.right.resize(48000u);
        for (std::size_t i = 0u; i < asset.left.size(); ++i) {
            const float s = 0.4f * wauvio::osc::wave::sine(wauvio::TWO_PI * 1000.0 * static_cast<double>(i) / 48000.0);
            asset.left[i] = s;
            asset.right[i] = s;
        }

        melovio::dsp::SpectrogramSettings ss;
        ss.fft_size = 1024;
        ss.max_width = 128;
        ss.height = 64;
        auto img = melovio::dsp::StftWorker::computeSync(asset, ss);
        MELOVIO_CHECK(img && img->width == 128 && img->height == 64 && img->rgba.size() == 128u * 64u * 4u);

        melovio::dsp::LiveAnalyzers la;
        la.prepare(48000u);
        std::vector<float> interleaved(48000u * 2u);
        for (std::size_t i = 0u; i < 48000u; ++i) {
            interleaved[i * 2u] = asset.left[i];
            interleaved[i * 2u + 1u] = asset.right[i];
        }
        la.pushInterleaved(interleaved.data(), 48000u);
        MELOVIO_CHECK(la.momentaryLufs() > -30.0 && la.momentaryLufs() < 0.0);
        MELOVIO_CHECK(la.phaseCorrelation() > 0.95f);

        melovio::dsp::sampleNormalize(asset, 0u, asset.numFrames(), 0.9f);
        melovio::dsp::sampleReverse(asset, 0u, asset.numFrames());
        melovio::dsp::sampleInvertPhase(asset, 0u, asset.numFrames());
        melovio::dsp::sampleRemoveDcOffset(asset, 0u, asset.numFrames());
    }

    // ---- PHASE 5: All RT-Safe FX + Preview Playback + SFX Preset ----
    {
        std::vector<melovio::state::FxSlotState> slots;
        for (int i = 0; i < static_cast<int>(melovio::state::FxType::Count); ++i) {
            slots.push_back(melovio::state::makeDefaultFxSlot(static_cast<melovio::state::FxType>(i), static_cast<std::uint64_t>(i + 1)));
        }
        auto chain = melovio::dsp::buildPreparedFxChain(slots, 48000);
        MELOVIO_CHECK(chain.effects.size() == static_cast<std::size_t>(melovio::state::FxType::Count));
        std::vector<float> L(256u, 0.1f), R(256u, 0.1f);
        chain.processInPlace(L.data(), R.data(), L.size());

        const auto& all_sfx = wauvio::sfx::all_presets();
        MELOVIO_CHECK(!all_sfx.empty());
        auto sfx_fx = wauvio::sfx::make(all_sfx.front());
        wauvio::sfx::RenderSettings rs;
        rs.sample_rate = 44100;
        auto rendered_sfx = sfx_fx.render(rs);
        MELOVIO_CHECK(!rendered_sfx.left.empty());
    }

    // ---- PHASE 6: .mvp Project Save/Load (Cask) + Offline WAV Bounce ----
    const fs::path mvp_path = tmp_dir / "session.mvp";
    const fs::path bounce_wav = tmp_dir / "mixdown.wav";
    {
        melovio::state::Project proj;
        proj.name = "Melovio Full Test";
        proj.bpm = 132.0;
        proj.sample_rate = 44100u;

        melovio::state::Track vt;
        vt.id = proj.allocateId();
        vt.name = "Yune Lead";
        vt.type = melovio::state::TrackType::VocalSynth;
        vt.vocal.voice_id = "yune";
        vt.vocal.external_voicebank_path = mvc_path.string();
        melovio::state::VocalNoteData n1;
        n1.id = proj.allocateId();
        n1.start_sec = 0.0;
        n1.duration_sec = 0.45;
        n1.midi_note = 69;
        n1.lyric = "さ";
        vt.vocal.notes.push_back(n1);
        vt.fx_chain.push_back(melovio::state::makeDefaultFxSlot(melovio::state::FxType::EQ, proj.allocateId()));
        proj.tracks.push_back(vt);

        std::string err;
        MELOVIO_CHECK(melovio::state::saveProjectMvp(proj, mvp_path.string(), &err));

        melovio::state::Project reloaded;
        MELOVIO_CHECK(melovio::state::loadProjectMvp(reloaded, mvp_path.string(), 44100u, &err));
        MELOVIO_CHECK(reloaded.name == "Melovio Full Test");
        MELOVIO_CHECK(reloaded.tracks.size() == 1u);
        MELOVIO_CHECK(reloaded.tracks[0].vocal.notes.size() == 1u);
        MELOVIO_CHECK(reloaded.tracks[0].vocal.notes[0].lyric == "さ");

        // Exhaustive .mvp persistence check: Audio (embedded SFX + duplicated clip) + MIDI (instrument + notes) + Vocal V2 + Master FX
        {
            const fs::path full_mvp = tmp_dir / "exhaustive.mvp";
            melovio::state::Project p_all;
            p_all.name = "Complete Persistence Check";
            p_all.bpm = 138.5;
            p_all.time_sig_num = 3;
            p_all.time_sig_den = 4;
            p_all.sample_rate = 44100u;
            p_all.master_gain = 0.72f;
            p_all.master_fx_chain.push_back(melovio::state::makeDefaultFxSlot(melovio::state::FxType::Limiter, p_all.allocateId()));

            // Track 0: Audio with in-memory SFX asset (no source_path on disk!) shared by 2 clips
            auto sfx_asset = std::make_shared<melovio::state::AudioAsset>();
            sfx_asset->display_name = "SFX: Laser";
            sfx_asset->sample_rate = 44100u;
            sfx_asset->left.assign(2205u, 0.35f);
            sfx_asset->right.assign(2205u, -0.25f);
            p_all.registerAsset(sfx_asset);

            melovio::state::Track at;
            at.id = p_all.allocateId();
            at.name = "SFX Bus";
            at.type = melovio::state::TrackType::Audio;
            at.gain = 0.65f;
            at.pan = -0.3f;
            at.send_reverb = 0.4f;
            melovio::state::Clip ac1;
            ac1.id = p_all.allocateId();
            ac1.name = "Laser 1";
            ac1.asset_id = sfx_asset->id;
            ac1.start_sec = 1.25;
            ac1.duration_sec = 0.05;
            ac1.fade_in_sec = 0.01;
            ac1.gain = 0.9f;
            melovio::state::Clip ac2 = ac1;
            ac2.id = p_all.allocateId();
            ac2.name = "Laser 2";
            ac2.start_sec = 2.5;
            at.clips.push_back(ac1);
            at.clips.push_back(ac2);
            p_all.tracks.push_back(at);

            // Track 1: MIDI track with custom instrument, SF2 fields, 3 notes, and non-zero timeline clip position
            melovio::state::Track mt;
            mt.id = p_all.allocateId();
            mt.name = "Strings Lead";
            mt.type = melovio::state::TrackType::Midi;
            mt.midi.instrument_name = "ViolinSection";
            mt.midi.sf2_bank = 2;
            mt.midi.sf2_program = 48;
            for (int k = 0; k < 3; ++k) {
                melovio::state::MidiNoteData mn;
                mn.id = p_all.allocateId();
                mn.start_sec = k * 0.5;
                mn.duration_sec = 0.45;
                mn.midi_note = 64 + k * 3;
                mn.velocity = 0.75f;
                mt.midi.notes.push_back(mn);
            }
            melovio::state::Clip mclip;
            mclip.id = p_all.allocateId();
            mclip.name = "ViolinSection (MIDI)";
            mclip.start_sec = 12.5;
            mclip.duration_sec = 2.0;
            mclip.fade_in_sec = 0.05;
            mclip.gain = 0.85f;
            mt.clips.push_back(mclip);
            p_all.tracks.push_back(mt);

            // Track 2: VocalSynth V2 track
            melovio::state::Track vt2;
            vt2.id = p_all.allocateId();
            vt2.name = "Reiha V2";
            vt2.type = melovio::state::TrackType::VocalSynth;
            vt2.vocal.vocal_generation = 2;
            vt2.vocal.voice_id = "reiha";
            melovio::state::VocalNoteData vn2;
            vn2.id = p_all.allocateId();
            vn2.start_sec = 0.25;
            vn2.duration_sec = 0.5;
            vn2.midi_note = 71;
            vn2.lyric = "ら";
            vt2.vocal.notes.push_back(vn2);
            melovio::state::Clip vclip;
            vclip.id = p_all.allocateId();
            vclip.name = "Reiha (V2)";
            vclip.start_sec = 8.25;
            vclip.duration_sec = 1.5;
            vclip.gain = 0.92f;
            vt2.clips.push_back(vclip);
            p_all.tracks.push_back(vt2);

            const auto mvp_doc = melovio::state::projectToDocument(p_all);
            MELOVIO_CHECK(mvp_doc.assets.size() == 1u); // Deduplicated across ac1 & ac2!
            MELOVIO_CHECK(melovio::state::saveProjectMvp(p_all, full_mvp.string(), &err));

            melovio::state::Project p_rel;
            MELOVIO_CHECK(melovio::state::loadProjectMvp(p_rel, full_mvp.string(), 44100u, &err));
            MELOVIO_CHECK(p_rel.name == "Complete Persistence Check");
            MELOVIO_CHECK(std::fabs(p_rel.bpm - 138.5) < 1e-6);
            MELOVIO_CHECK(p_rel.time_sig_num == 3 && p_rel.time_sig_den == 4);
            MELOVIO_CHECK(p_rel.master_fx_chain.size() == 1u);
            MELOVIO_CHECK(p_rel.tracks.size() == 3u);

            // Verify Audio track & embedded PCM samples survived intact
            const auto& r_at = p_rel.tracks[0];
            MELOVIO_CHECK(r_at.type == melovio::state::TrackType::Audio);
            MELOVIO_CHECK(r_at.clips.size() == 2u);
            MELOVIO_CHECK(r_at.clips[0].asset_id != 0u && r_at.clips[0].asset_id == r_at.clips[1].asset_id);
            auto r_asset = p_rel.findAsset(r_at.clips[0].asset_id);
            MELOVIO_CHECK(r_asset && r_asset->numFrames() == 2205u);
            // Compact 16-bit PCM quantization tolerance (~3e-5)
            MELOVIO_CHECK(std::fabs(r_asset->left[100] - 0.35f) < 1e-4f);
            MELOVIO_CHECK(std::fabs(r_asset->right[100] + 0.25f) < 1e-4f);

            // Verify MIDI track, instrument binding, notes & auto-resynthesis dirty state
            const auto& r_mt = p_rel.tracks[1];
            MELOVIO_CHECK(r_mt.type == melovio::state::TrackType::Midi);
            MELOVIO_CHECK(r_mt.midi.instrument_name == "ViolinSection");
            MELOVIO_CHECK(r_mt.midi.sf2_bank == 2 && r_mt.midi.sf2_program == 48);
            MELOVIO_CHECK(r_mt.midi.notes.size() == 3u);
            MELOVIO_CHECK(r_mt.midi.notes[2].midi_note == 70);
            MELOVIO_CHECK(r_mt.clips.size() == 1u && std::fabs(r_mt.clips[0].start_sec - 12.5) < 1e-6);
            MELOVIO_CHECK(std::fabs(r_mt.clips[0].fade_in_sec - 0.05) < 1e-6);
            MELOVIO_CHECK(r_mt.midi.content_version != r_mt.midi.rendered_version);
            auto mrend = melovio::engine::MidiRenderWorker::renderTrackSync(r_mt.id, r_mt.midi, 44100u);
            MELOVIO_CHECK(mrend.asset && mrend.asset->numFrames() > 10000u);

            // Verify Vocal V2 generation & notes survived intact
            const auto& r_vt = p_rel.tracks[2];
            MELOVIO_CHECK(r_vt.type == melovio::state::TrackType::VocalSynth);
            MELOVIO_CHECK(r_vt.vocal.vocal_generation == 2);
            MELOVIO_CHECK(r_vt.vocal.voice_id == "reiha");
            MELOVIO_CHECK(r_vt.vocal.notes.size() == 1u && r_vt.vocal.notes[0].lyric == "ら");
            MELOVIO_CHECK(r_vt.clips.size() == 1u && std::fabs(r_vt.clips[0].start_sec - 8.25) < 1e-6);
            MELOVIO_CHECK(std::fabs(r_vt.clips[0].gain - 0.92f) < 1e-5f);
            MELOVIO_CHECK(r_vt.vocal.content_version != r_vt.vocal.rendered_version);
        }

        auto vres = melovio::engine::VocalRenderWorker::renderTrackSync(
            reloaded.tracks[0].id, reloaded.tracks[0].vocal, reloaded.bpm, 44100u);
        MELOVIO_CHECK(vres.asset && vres.asset->numFrames() > 1000u);
        reloaded.registerAsset(vres.asset);
        melovio::state::Clip c;
        c.id = reloaded.allocateId();
        c.name = "Vocal";
        c.asset_id = vres.asset->id;
        c.duration_sec = vres.asset->durationSeconds();
        reloaded.tracks[0].clips.push_back(c);

        melovio::engine::ExportOptions eopts;
        eopts.output_path = bounce_wav.string();
        eopts.bit_depth = 24;
        eopts.sample_rate = 44100u;
        MELOVIO_CHECK(melovio::engine::OfflineExporter::exportSync(reloaded, eopts, nullptr, &err));
        MELOVIO_CHECK(fs::exists(bounce_wav) && fs::file_size(bounce_wav) > 1000u);
    }

    // ---- PHASE 7: Standalone Wauvio-CPP Upstream Interop ----
    {
        wauvio::vocal::v3::VoiceProfile prof;
        std::string err;
        MELOVIO_CHECK(wauvio::vocal::v3::load_voicebank(mvc_path.string(), prof, &err));
        MELOVIO_CHECK(prof.display == "Yune Bright");

        melovio::state::Project ours;
        MELOVIO_CHECK(melovio::state::loadProjectMvp(ours, mvp_path.string(), 44100u, &err));
        const fs::path for_wauvio = tmp_dir / "for_wauvio.mvp";
        MELOVIO_CHECK(melovio::state::exportWauvioMvp(ours, for_wauvio.string(), nullptr, &err));
        auto rendered_from_mvp = wauvio::melovio::render_mvp_file(for_wauvio.string(), 44100);
        MELOVIO_CHECK(rendered_from_mvp.L.size() > 5000u);

        const fs::path wauvio_exp_mvp = tmp_dir / "from_wauvio.mvp";
        wauvio::vocal::v3::Singer singer(prof);
        singer.note_sec(69, 0.4, "あ");
        singer.note_sec(71, 0.4, "い");
        wauvio::melovio::export_mvp_from_singer(singer, wauvio_exp_mvp.string(), "From Wauvio", 125.0);
        auto doc2 = wauvio::melovio::load_mvp(wauvio_exp_mvp.string());
        MELOVIO_CHECK(doc2.name == "From Wauvio");
        MELOVIO_CHECK(doc2.tracks.size() == 1u && doc2.tracks[0].vocal.notes.size() == 2u);
    }

    // ---- PHASE 8 (v11 Audit & Edge Cases): Bloat-Free .mvp v3, MASL Link, Undo Monotonicity, RT Edge Cases ----
    {
        // 8a. Disk-backed audio stays tiny in .mvp (path-only, zero PCM bloat) + MASL link round-trip
        const fs::path big_wav = tmp_dir / "disk_backed_5s.wav";
        {
            wauvio::StereoBuffer sb(48000u * 5u, 0.0f);
            for (std::size_t i = 0u; i < sb.L.size(); ++i) {
                sb.L[i] = 0.25f * std::sin(2.0 * 3.14159265 * 440.0 * static_cast<double>(i) / 48000.0);
                sb.R[i] = -sb.L[i];
            }
            wauvio::RenderOptions ro;
            ro.sample_rate = 48000;
            ro.bit_depth = 16;
            ro.normalize = false;
            wauvio::render(sb, big_wav.string(), ro);
        }
        auto imp = melovio::engine::importAudioFile(big_wav.string(), 48000u);
        MELOVIO_CHECK(imp.ok() && imp.asset && imp.asset->numFrames() == 48000u * 5u);

        melovio::state::Project lean_proj;
        lean_proj.name = "Lean Project + MASL";
        lean_proj.bpm = 178.0;
        lean_proj.sample_rate = 48000u;
        lean_proj.masl.script_path = "/tmp/example_mv.masl";
        lean_proj.masl.enabled = true;
        lean_proj.masl.time_offset_sec = -0.25;
        lean_proj.masl.preview_width = 1920;
        lean_proj.masl.preview_height = 1080;
        lean_proj.registerAsset(imp.asset);

        melovio::state::Track at;
        at.id = lean_proj.allocateId();
        at.name = "Disk Audio";
        at.type = melovio::state::TrackType::Audio;
        for (int k = 0; k < 3; ++k) {
            melovio::state::Clip c;
            c.id = lean_proj.allocateId();
            c.name = "Clip " + std::to_string(k);
            c.asset_id = imp.asset->id;
            c.start_sec = k * 5.0;
            c.duration_sec = 5.0;
            at.clips.push_back(c);
        }
        lean_proj.tracks.push_back(at);

        const fs::path lean_mvp = tmp_dir / "lean_v3.mvp";
        const auto lean_doc = melovio::state::projectToDocument(lean_proj);
        MELOVIO_CHECK(lean_doc.assets.empty());
        std::string err;
        MELOVIO_CHECK(melovio::state::saveProjectMvp(lean_proj, lean_mvp.string(), &err));
        const auto mvp_bytes = fs::file_size(lean_mvp);
        MELOVIO_CHECK(mvp_bytes < 8192u);

        melovio::state::Project lean_rel;
        MELOVIO_CHECK(melovio::state::loadProjectMvp(lean_rel, lean_mvp.string(), 48000u, &err));
        MELOVIO_CHECK(lean_rel.revision() == 1u);
        MELOVIO_CHECK(lean_rel.assets.size() == 1u);
        MELOVIO_CHECK(lean_rel.tracks[0].clips[0].asset_id == lean_rel.tracks[0].clips[2].asset_id);
        MELOVIO_CHECK(lean_rel.masl.script_path == "/tmp/example_mv.masl");
        MELOVIO_CHECK(std::fabs(lean_rel.masl.time_offset_sec + 0.25) < 1e-6);
        MELOVIO_CHECK(lean_rel.masl.preview_width == 1920 && lean_rel.masl.preview_height == 1080);

        // 8b. Monotonic content_version across Undo/Redo + DeleteTrack clears selected_clip_id + no-op skipped
        melovio::state::UndoStack us;
        melovio::state::Project up;
        auto add_v = std::make_unique<melovio::state::AddTrackCommand>(up, melovio::state::TrackType::VocalSynth, "V");
        const auto vid = add_v->createdTrackId();
        MELOVIO_CHECK(us.pushAndExecute(std::move(add_v)));
        auto* vt = up.findTrack(vid);
        MELOVIO_CHECK(vt != nullptr);
        const auto v0 = vt->vocal.content_version;
        auto before = vt->vocal;
        auto after = vt->vocal;
        after.voice_id = "reiha";
        MELOVIO_CHECK(us.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(up, vid, before, after)));
        const auto v1 = vt->vocal.content_version;
        MELOVIO_CHECK(v1 > v0);
        MELOVIO_CHECK(us.undo());
        const auto v2 = vt->vocal.content_version;
        MELOVIO_CHECK(v2 > v1);
        MELOVIO_CHECK(us.redo());
        MELOVIO_CHECK(vt->vocal.content_version > v2);
        MELOVIO_CHECK(!us.pushAndExecute(std::make_unique<melovio::state::DeleteTrackCommand>(up, 999999u)));
        melovio::state::Clip dc;
        dc.id = up.allocateId();
        dc.name = "ToClear";
        vt->clips.push_back(dc);
        up.selectSingleClip(dc.id);
        MELOVIO_CHECK(up.selected_clip_id == dc.id);
        MELOVIO_CHECK(us.pushAndExecute(std::make_unique<melovio::state::DeleteTrackCommand>(up, vid)));
        MELOVIO_CHECK(up.selected_clip_id == 0u);

        // 8c. RtFxChain NaN/Inf param sanitization + ConvolutionReverb 512-frame warmup
        melovio::state::FxSlotState nan_slot = melovio::state::makeDefaultFxSlot(melovio::state::FxType::Limiter, 1u);
        nan_slot.params[0] = std::numeric_limits<float>::quiet_NaN();
        nan_slot.params[1] = std::numeric_limits<float>::infinity();
        auto nan_fx = melovio::dsp::buildPreparedFx(nan_slot, 48000);
        MELOVIO_CHECK(nan_fx != nullptr);
        std::vector<float> nl(64u, 0.2f), nr(64u, 0.2f);
        nl[10] = std::numeric_limits<float>::quiet_NaN();
        nan_fx->process(nl.data(), nr.data(), nl.size());
        for (float v : nl) MELOVIO_CHECK(std::isfinite(v));

        // 8d. EngineBridge >4096 block chunking + mid-block sample-accurate loop wrap + NaN LiveAnalyzers
        melovio::engine::EngineBridge eb;
        eb.prepare(48000u);
        eb.setLoopRange(0u, 1000u);
        eb.setLoopEnabled(true);
        eb.play();
        std::vector<float> big_out(8192u * 2u, 0.0f);
        eb.renderBlock(big_out.data(), 8192u);
        MELOVIO_CHECK(eb.telemetry().playhead_samples.load() == (8192u % 1000u));

        melovio::dsp::LiveAnalyzers la_nan;
        la_nan.prepare(48000u);
        std::vector<float> bad_tap(2000u, 0.1f);
        bad_tap[4] = std::numeric_limits<float>::quiet_NaN();
        bad_tap[5] = std::numeric_limits<float>::infinity();
        la_nan.pushInterleaved(bad_tap.data(), 1000u);
        MELOVIO_CHECK(std::isfinite(la_nan.momentaryLufs()));
        MELOVIO_CHECK(std::isfinite(la_nan.phaseCorrelation()));
    }

    // ---- PHASE 9: Yune V4 (.wvb) Synthesis, Clean .mvc Creation & Direct .wvc -> .mvc Conversion ----
    {
        // 9a. Clean scratch-built .mvc has zero style overrides and resolves/synthesizes cleanly
        melovio::format::MvcVoice clean = melovio::format::makeCleanMvc();
        MELOVIO_CHECK(clean.base_voice_id.empty());
        MELOVIO_CHECK(clean.embedded_base_wvc.empty());
        MELOVIO_CHECK(clean.style_overrides.empty());
        MELOVIO_CHECK(clean.custom_personas.empty());
        const fs::path clean_mvc_path = tmp_dir / "clean_scratch.mvc";
        MELOVIO_CHECK(melovio::format::saveMvc(clean_mvc_path, clean).ok());
        auto clean_reloaded = melovio::format::loadMvc(clean_mvc_path);
        MELOVIO_CHECK(clean_reloaded.ok());
        MELOVIO_CHECK(clean_reloaded.value().base_voice_id.empty());
        MELOVIO_CHECK(clean_reloaded.value().style_overrides.empty());
        auto clean_prev = melovio::engine::VocalRenderWorker::renderPreviewSync(
            clean_reloaded.value(), "あ い う", 120.0, 44100u);
        MELOVIO_CHECK(clean_prev.error.empty());
        MELOVIO_CHECK(clean_prev.asset && clean_prev.asset->numFrames() > 1000u);

        // 9b. Direct .wvc -> .mvc conversion round-trip
        const fs::path conv_mvc_path = tmp_dir / "converted_from_wvc.mvc";
        std::string conv_err;
        MELOVIO_CHECK(melovio::format::convertWvcFileToMvcFile(wvc_path.string(), conv_mvc_path.string(), &conv_err));
        auto conv_loaded = melovio::format::loadMvc(conv_mvc_path);
        MELOVIO_CHECK(conv_loaded.ok());
        MELOVIO_CHECK(conv_loaded.value().display_name == "Yune Bright");
        MELOVIO_CHECK(!conv_loaded.value().embedded_base_wvc.empty());
        MELOVIO_CHECK(conv_loaded.value().base_voice_id.empty());

        // 9c. Yune V4 (.wvb) synthesis (uses MELOVIO_TEST_WVB_PATH if provided, otherwise tests V4 fallback)
        melovio::state::Project p_v4;
        p_v4.name = "Yune V4 Test";
        p_v4.bpm = 128.0;
        p_v4.sample_rate = 44100u;
        melovio::state::Track tv4;
        tv4.id = p_v4.allocateId();
        tv4.name = "Yune V4 Lead";
        tv4.type = melovio::state::TrackType::VocalSynth;
        tv4.vocal.vocal_generation = 4;
        tv4.vocal.voice_id = "yune";
        if (const char* env_wvb = std::getenv("MELOVIO_TEST_WVB_PATH"); env_wvb && env_wvb[0] != '\0') {
            tv4.vocal.external_voicebank_path = env_wvb;
        }
        const char* v4_lyr[3] = {"さ", "く", "ら"};
        const int v4_midi[3] = {64, 67, 69};
        for (int k = 0; k < 3; ++k) {
            melovio::state::VocalNoteData vn;
            vn.id = p_v4.allocateId();
            vn.start_sec = k * 0.45;
            vn.duration_sec = 0.40;
            vn.midi_note = v4_midi[k];
            vn.lyric = v4_lyr[k];
            tv4.vocal.notes.push_back(vn);
        }
        p_v4.tracks.push_back(tv4);

        auto v4_res = melovio::engine::VocalRenderWorker::renderTrackSync(
            tv4.id, tv4.vocal, p_v4.bpm, p_v4.sample_rate);
        MELOVIO_CHECK(v4_res.error.empty());
        MELOVIO_CHECK(v4_res.asset && v4_res.asset->numFrames() > 10000u);
        if (!tv4.vocal.external_voicebank_path.empty()) {
            MELOVIO_CHECK(v4_res.asset->display_name.find("(V4)") != std::string::npos);
        }

        // 9d. .mvp v3 save/load round-trip preserves vocal_generation == 4
        const fs::path v4_mvp = tmp_dir / "v4_project.mvp";
        std::string v4_err;
        MELOVIO_CHECK(melovio::state::saveProjectMvp(p_v4, v4_mvp.string(), &v4_err));
        melovio::state::Project p_v4_rel;
        MELOVIO_CHECK(melovio::state::loadProjectMvp(p_v4_rel, v4_mvp.string(), 44100u, &v4_err));
        MELOVIO_CHECK(p_v4_rel.tracks.size() == 1u);
        MELOVIO_CHECK(p_v4_rel.tracks[0].vocal.vocal_generation == 4);
        MELOVIO_CHECK(p_v4_rel.tracks[0].vocal.voice_id == "yune");
        MELOVIO_CHECK(p_v4_rel.tracks[0].vocal.external_voicebank_path == tv4.vocal.external_voicebank_path);
    }

    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    std::printf("ALL V17 FULL SUITE (INCLUDING YUNE V4, CLEAN .MVC & .WVC->.MVC) PASSED!\n");
    return 0;
}
