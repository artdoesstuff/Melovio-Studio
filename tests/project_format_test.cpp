// Saving and opening projects: every setting, projects of Studio 1.0, and Wauvio's own .mvp files.
#include "check.hpp"
#include "state/ProjectFormat.hpp"
#include "state/ProjectSerializer.hpp"

#include <wauvio/melovio.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace melovio::state;

static const fs::path kDir = fs::temp_directory_path() / "melovio_project_format_test";
static bool near(double a, double b, double eps = 1e-5) { return std::fabs(a - b) < eps; }

static int opensStudio1Projects() {
    static const unsigned char kFile[] = {
#include "data/studio_v3_project.inc"
    };
    const auto path = (kDir / "old.mvp").string();
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(kFile), sizeof(kFile));

    Project p;
    std::string err;
    CHECK(loadProjectMvp(p, path, 48000u, &err));
    CHECK(p.name == "Old Studio Song" && near(p.bpm, 97.5) && p.time_sig_num == 3 && near(p.master_gain, 0.7));
    CHECK(p.tracks.size() == 3u);

    const auto& audio = p.tracks[0];
    CHECK(audio.clips.size() == 1u && near(audio.clips[0].start_sec, 1.5));
    const auto clap = p.findAsset(audio.clips[0].asset_id);
    CHECK(clap && clap->display_name == "clap" && clap->numFrames() > 0u && clap->modified_in_memory);
    CHECK(audio.fx_chain.size() == 1u && audio.fx_chain[0].type == FxType::Pump);
    CHECK(near(audio.fx_chain[0].params[0], 120.0) && near(audio.fx_chain[0].params[1], 0.6));

    const auto& lead = p.tracks[1].vocal;
    CHECK(lead.voice_id == "akari" && lead.persona_name == "Soft" && lead.notes.size() == 1u);
    CHECK(lead.notes[0].lyric == "ら" && lead.notes[0].midi_note == 67 && lead.notes[0].ornament == "fall");
    CHECK(!lead.notes[0].pitch_bend.empty() && !lead.expr_lanes[12].empty() && lead.expr_lanes[13].empty());
    CHECK(!lead.controls_custom && !lead.realism_on);   // sings with the voice's own settings, as before

    const auto& font = p.tracks[2].midi;
    CHECK(font.source == MidiSource::SoundFont && font.sf2_path == "/x/font.sf2" && font.sf2_program == 48);
    CHECK(near(font.notes.at(0).velocity, 0.33) && near(font.notes[0].volume, 1.0) && font.notes[0].glide_from == -1);
    CHECK(p.masl.script_path == "mv.masl" && p.masl.preview_width == 1920 && p.mastering.preset == 2);
    return 0;
}

static int opensStudio13Projects() {
    static const unsigned char kFile[] = {
#include "data/studio_v7_project.inc"
    };
    const auto path = (kDir / "old13.mvp").string();
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(kFile), sizeof(kFile));
    Project p;
    std::string err;
    CHECK(loadProjectMvp(p, path, 48000u, &err));
    CHECK(p.name == "Studio 1.3.1 Song" && near(p.bpm, 131.5) && p.time_sig_num == 5 && near(p.master_gain, 0.8) && p.score_text == "title \"x\"\n");
    CHECK(p.masl.script_path == "clip.masl" && p.masl.open_scripts.size() == 2u && p.export_metadata.artist == "Somebody" && p.tracks.size() == 2u);
    const auto& v = p.tracks[0].vocal;
    CHECK(v.voice_id == "mio" && near(v.natural_amount, 0.4) && v.take == 3 && v.notes.size() == 1u && v.notes[0].lyric == "ら" && near(v.notes[0].duration_sec, 0.75));
    CHECK(v.retune == RetuneData{});        // sings as it did
    CHECK(p.tracks[1].midi.genre == "city pop" && p.tracks[1].midi.notes.size() == 1u && near(p.tracks[1].send_reverb, 0.25));
    return 0;
}

static int keepsRetune() {
    Project p;
    for (int i = 0; i < 3; ++i) p.tracks.push_back(p.makeTrack(TrackType::VocalSynth, "V" + std::to_string(i)));
    p.tracks[1].vocal.retune = {true, 4, 0.9f, 0.2f, true, false};
    p.tracks[2].vocal.retune.style = 8;
    const auto path = (kDir / "retune.mvp").string();
    std::string err;
    CHECK(saveProjectMvp(p, path, &err));
    Project q;
    CHECK(loadProjectMvp(q, path, 48000u, &err) && q.tracks.size() == 3u);
    for (std::size_t i = 0u; i < 3u; ++i) CHECK(q.tracks[i].vocal.retune == p.tracks[i].vocal.retune);
    return 0;
}

static int keepsEverySetting() {
    Project p;
    p.name = "Everything";
    p.bpm = 143.25;
    p.smart_duck = 0.6f;
    p.score_text = "title: x\n";
    p.score_dir = "/songs";
    p.mastering = {true, 3, -9.0, -0.5, 0.4, 0.3, 1.2, 0.5, false};
    p.masl.script_path = "entry.masl";
    p.masl.open_scripts = {"entry.masl", "shared/palette.masl"};
    p.export_metadata = {"My Song", "Art", "Composer", "Album", "Album Artist", "Pop", "2027", "1/4", "(c) 2027", "Note"};

    Track a = p.makeTrack(TrackType::VocalSynth, "Voice");
    a.in_front = true;
    auto& v = a.vocal;
    v.controls_custom = true;
    for (std::size_t i = 0u; i < v.controls.size(); ++i) v.controls[i] = 0.01f * static_cast<float>(i);
    v.noise_blend = 0.5f;
    v.realism_on = true;
    for (std::size_t i = 0u; i < v.realism.size(); ++i) v.realism[i] = 0.05f * static_cast<float>(i);
    v.phrasing_preset = "ballad";
    v.phrasing_amount = 0.7f;
    v.take = 4;
    v.persona_b = "Power";
    v.persona_blend = 0.3f;
    v.expr_lanes[14] = {{0.0, 5.0}, {1.0, 6.5}};
    VocalNoteData vn;
    vn.id = p.allocateId();
    vn.phrasing_preset = "shakuri";
    vn.phrasing_amount = 0.4f;
    vn.articulation = 2;
    vn.persona = "Whisper";
    vn.persona_amount = 0.8f;
    vn.style = {{"breath", 0.4f}};
    v.notes.push_back(vn);
    v.ensemble_harmony_pan = -0.2f;
    v.more_harmonies = {{-5, 0.5f, 0.3f}};
    v.style = {{"vibrato_depth", 0.3f}};

    Track b = p.makeTrack(TrackType::Midi, "Sampler");
    b.midi.source = MidiSource::Sampler;
    b.midi.preset_path = "x.winst";
    b.midi.sampler = {"hit.wav", 62, 2, 12, 40, false, true, true, 0.1f, 0.9f, 0.02f, 3.0f, -7.0f, 0.01f, 0.2f, 0.5f, 0.3f, 4000.0f, 1.2f};
    b.midi.gm_program = 33;
    b.midi.percussion = true;
    b.midi.gm_levels = true;
    b.midi.genre = "lofi hip hop";
    b.midi.genre_strength = 0.4f;
    b.midi.genre_bass = true;
    MidiNoteData mn{p.allocateId(), 1.0, 0.5, 64, 0.7f, 0.6f, 0.5f, -0.25f, 7, 60, 0.5f, {{0.0, 0.0}, {0.2, 2.0}}, {{0.0, 1.0}, {0.4, 0.2}}};
    b.midi.notes.push_back(mn);
    b.vocoder = {true, a.id, 32, 120.0f, 9000.0f, 30.0f, 0.5f, 0.6f, 2.0f, 0.8f};
    b.sidechain = {true, a.id, -22.0f, 4.0f, 3.0f, 120.0f, 2.0f, 1.0f};
    for (int t = 0; t < static_cast<int>(FxType::Count); ++t) {
        auto slot = makeDefaultFxSlot(static_cast<FxType>(t), p.allocateId());
        for (std::size_t i = 0u; i < slot.params.size(); ++i) slot.params[i] = static_cast<float>(t) + 0.125f * static_cast<float>(i);
        slot.extra_path = "ir.wav";
        b.fx_chain.push_back(slot);
    }
    p.tracks = {a, b};

    const auto path = (kDir / "all.mvp").string();
    std::string err;
    CHECK(saveProjectMvp(p, path, &err));
    Project q;
    CHECK(loadProjectMvp(q, path, 48000u, &err));

    // Saving what was loaded must give the same file: whatever the format holds came back.
    const auto again = (kDir / "again.mvp").string();
    CHECK(saveProjectMvp(q, again, &err));
    const auto bytes = [](const std::string& f) {
        std::ifstream in(f, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    CHECK(!bytes(path).empty() && bytes(path) == bytes(again));

    // And the values that were set are in it.
    CHECK(near(q.smart_duck, 0.6) && q.score_text == p.score_text && q.score_dir == "/songs" && q.mastering.preset == 3 && !q.mastering.bass_mono);
    CHECK(q.export_metadata == p.export_metadata && q.masl.script_path == "entry.masl" && q.masl.open_scripts == p.masl.open_scripts);
    const auto& w = q.tracks[0].vocal;
    CHECK(q.tracks[0].in_front && w.controls == v.controls && w.realism == v.realism && w.realism_on && w.controls_custom);
    CHECK(w.phrasing_preset == "ballad" && w.take == 4 && w.persona_b == "Power" && w.expr_lanes[14] == v.expr_lanes[14]);
    CHECK(w.notes[0].phrasing_preset == "shakuri" && near(w.noise_blend, 0.5));
    CHECK(w.notes[0].articulation == 2 && w.notes[0].persona == "Whisper" && w.notes[0].style == vn.style && w.style == v.style);
    CHECK(w.more_harmonies.size() == 1u && w.more_harmonies[0].semitones == -5 && near(w.ensemble_harmony_pan, -0.2));
    const auto& m = q.tracks[1];
    CHECK(m.midi.genre == "lofi hip hop" && near(m.midi.genre_strength, 0.4) && m.midi.genre_bass);
    CHECK(m.midi.source == MidiSource::Sampler && m.midi.sampler.slices == 12 && !m.midi.sampler.pitch_lock && near(m.midi.sampler.resonance, 1.2));
    CHECK(m.midi.notes[0].bend_curve == mn.bend_curve && m.midi.notes[0].level_curve == mn.level_curve && m.midi.notes[0].glide_from == 60);
    CHECK(m.vocoder.voice_track == q.tracks[0].id && m.sidechain.key_track == q.tracks[0].id && m.vocoder.bands == 32);
    CHECK(m.fx_chain.size() == static_cast<std::size_t>(FxType::Count) && near(m.fx_chain.back().params[15], p.tracks[1].fx_chain.back().params[15]));
    return 0;
}

static int keepsWhereAudioComesFrom() {
    Project p;
    auto a = std::make_shared<AudioAsset>();
    a->display_name = "take";
    a->left.assign(4800u, 0.25f);
    a->right.assign(4800u, -0.5f);
    a->provenance = wauvio::PROVENANCE_COMPOSE;
    a->sub_flags = wauvio::SUB_VOCAL;
    a->singers = {wauvio::make_singer_tag("yune", wauvio::VOCAL_GEN_V3)};
    p.registerAsset(a);
    Track t = p.makeTrack(TrackType::Audio, "A");
    t.clips.push_back({p.allocateId(), "c", a->id, 0.0, 0.1});
    p.tracks.push_back(t);

    std::string err;
    const auto path = (kDir / "origin.mvp").string();
    CHECK(saveProjectMvp(p, path, &err));
    Project q;
    CHECK(loadProjectMvp(q, path, 24000u, &err));   // another rate than the audio's
    const auto b = q.findAsset(q.tracks[0].clips[0].asset_id);
    CHECK(b && b->sample_rate == 24000u && b->numFrames() == 2400u && near(b->left[100], 0.25, 1e-4) && near(b->right[100], -0.5, 1e-4));
    CHECK(b->provenance == wauvio::PROVENANCE_COMPOSE && b->sub_flags == wauvio::SUB_VOCAL);
    CHECK(b->singers.size() == 1u && b->singers[0].id == "yune" && b->singers[0].gen == wauvio::VOCAL_GEN_V3 && b->singers[0].official);
    return 0;
}

static int exchangesWithWauvio() {
    Project p;
    p.name = "To Wauvio";
    p.bpm = 101.0;
    Track v = p.makeTrack(TrackType::VocalSynth, "Voice");
    v.vocal.controls_custom = true;
    v.vocal.controls[4] = 0.9f;   // body_warmth
    v.vocal.phrasing_preset = "jpop";
    VocalNoteData n;
    n.lyric = "か";
    n.phrasing_preset = "fall_off";
    v.vocal.notes.push_back(n);
    v.vocal.realism_on = true;
    p.tracks.push_back(v);
    Track s = p.makeTrack(TrackType::Midi, "Sampler");
    s.midi.source = MidiSource::Sampler;
    auto audio = std::make_shared<AudioAsset>();
    audio->left.assign(4800u, 0.2f);
    audio->right = audio->left;
    p.registerAsset(audio);
    s.clips.push_back({p.allocateId(), "hit", audio->id, 0.5, 0.1});
    s.fx_chain.push_back(makeDefaultFxSlot(FxType::Tape, 1u));
    p.tracks.push_back(s);

    std::string err;
    std::vector<std::string> left_out;
    const auto path = (kDir / "wauvio.mvp").string();
    CHECK(exportWauvioMvp(p, path, &left_out, &err));
    CHECK(left_out.size() == 2u);   // realism, and the Tape effect

    const auto doc = wauvio::melovio::load_mvp(path);
    CHECK(doc.name == "To Wauvio" && doc.tracks.size() == 2u && doc.tracks[1].type == 0u && doc.embedded_assets.size() == 1u);
    CHECK(near(doc.tracks[0].vocal.body_warmth, 0.9) && doc.tracks[0].vocal.phrasing_preset == "jpop");
    CHECK(wauvio::melovio::render_mvp(doc, 24000).size() > 10000u);

    Project q;
    CHECK(loadProjectMvp(q, path, 48000u, &err));
    CHECK(q.name == "To Wauvio" && near(q.bpm, 101.0) && q.tracks.size() == 2u);
    CHECK(q.tracks[0].vocal.controls_custom && near(q.tracks[0].vocal.controls[4], 0.9));
    CHECK(q.tracks[0].vocal.notes[0].phrasing_preset == "fall_off");
    const auto a = q.findAsset(q.tracks[1].clips.at(0).asset_id);
    CHECK(a && a->numFrames() == 4800u && near(a->left[10], 0.2, 1e-4));
    return 0;
}

static int refusesOtherFiles() {
    const auto path = (kDir / "junk.mvp").string();
    std::ofstream(path, std::ios::binary) << "this is not a project";
    Project p;
    p.name = "Untouched";
    std::string err;
    CHECK(!loadProjectMvp(p, path, 48000u, &err) && !err.empty() && p.name == "Untouched");
    return 0;
}

static int opensStudio12V6Projects() {
    melovio::project::studio_v6::Document v6;
    v6.name = "Studio 1.2 Song";
    v6.bpm = 132.0;
    v6.score_text = "tempo 132\n";
    v6.masl = {"legacy.masl", true, 0.5, 1920, 1080};
    const auto path = (kDir / "v6.mvp").string();
    CHECK(cask::try_save(path, v6).ok());

    Project p;
    std::string err;
    bool converted = false;
    CHECK(loadProjectMvp(p, path, 48000u, &err, &converted));
    CHECK(converted);
    CHECK(p.name == "Studio 1.2 Song" && near(p.bpm, 132.0));
    CHECK(p.score_text == "tempo 132\n");
    CHECK(p.masl.script_path == "legacy.masl" && near(p.masl.time_offset_sec, 0.5) && p.masl.preview_width == 1920);
    CHECK(p.masl.open_scripts.empty() && p.export_metadata.empty());
    return 0;
}

int main() {
    fs::create_directories(kDir);
    RUN(opensStudio1Projects);
    RUN(opensStudio13Projects);
    RUN(keepsRetune);
    RUN(opensStudio12V6Projects);
    RUN(keepsEverySetting);
    RUN(keepsWhereAudioComesFrom);
    RUN(exchangesWithWauvio);
    RUN(refusesOtherFiles);
    std::error_code ec;
    fs::remove_all(kDir, ec);
    return 0;
}
