// Scores, the composer and hummed tunes as tracks: they must sound like Wauvio's own rendering of the same song.
#include "check.hpp"
#include "engine/InstrumentFactory.hpp"
#include "engine/MidiRenderWorker.hpp"
#include "engine/OfflineExporter.hpp"
#include "engine/ScoreBridge.hpp"
#include "engine/VocalRenderWorker.hpp"
#include "dsp/RtFxChain.hpp"
#include "state/ProjectCommands.hpp"
#include "voice/VoicebankTools.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <future>
#include <map>

using namespace melovio::state;
using namespace melovio::engine;
namespace score = wauvio::score;

static constexpr int kSr = 44100;

static double level(const std::vector<float>& l, const std::vector<float>& r) {
    double s = 0.0;
    for (const float x : l) s += static_cast<double>(x) * x;
    for (const float x : r) s += static_cast<double>(x) * x;
    return 10.0 * std::log10(s + 1e-12);
}

static int effectsSoundLikeWauvios() {
    const char* specs[] = {"reverb", "room", "softlimit", "delay", "syncdelay", "duck", "syncmod", "autofilt", "syncgate", "syncpan",
        "chorus", "eq(low=4,mid=-6,high=3,hp=80,lp=9000,mid_hz=700,q=2)", "comp", "gate", "crush", "trem", "autopan", "width", "gain(db=-6)",
        "shimmer", "deess", "transient", "reverb(decay=3,mix=0.5,damp=3000)", "delay(ms=111,fb=0.6,mix=0.4,pingpong=0)"};
    for (const char* text : specs) {
        const auto sc = score::parse("tempo 100\ntrack a : AcousticGrandPiano fx=" + std::string(text) + " {\nC4/4\n}\n");
        FxSlotState slot;
        CHECK(sc.tracks[0].fx.size() == 1u && fxFromScore(sc.tracks[0].fx[0], slot));
        std::vector<float> l(kSr), r(kSr);
        std::uint32_t x = 1u;
        for (std::size_t i = 0u; i < l.size(); ++i) {
            x = x * 1664525u + 1013904223u;
            const double env = std::exp(-static_cast<double>(i % 11025u) / 2000.0);
            l[i] = static_cast<float>(0.5 * env * std::sin(0.03 * static_cast<double>(i)) + env * 0.1 * static_cast<std::int32_t>(x) / 2147483648.0);
            r[i] = 0.7f * l[i];
        }
        wauvio::StereoBuffer theirs(l.size());
        theirs.L = l;
        theirs.R = r;
        wauvio::fx::Chain chain;
        score::render_detail::append_fx_specs(chain, sc.tracks[0].fx, 100.0);
        chain.process(theirs, kSr);
        auto mine = melovio::dsp::buildPreparedFxChain({slot}, kSr, 100.0);
        mine.syncTo(0.0);
        for (std::size_t i = 0u; i < l.size(); i += 512u) mine.processInPlace(l.data() + i, r.data() + i, std::min<std::size_t>(512u, l.size() - i));
        double diff = 0.0, ref = 1e-9;
        for (std::size_t i = 0u; i < l.size(); ++i) { diff += (l[i] - theirs.L[i]) * (l[i] - theirs.L[i]); ref += theirs.L[i] * theirs.L[i]; }
        const double db = 10.0 * std::log10(diff / ref + 1e-15);
        if (db > -60.0) std::printf("    %s differs by %.1f dB\n", text, db);
        CHECK(db < -60.0);
    }
    return 0;
}

/// Renders the tracks of a score and compares their loudness with Wauvio's own rendering of each track.
static int oneScore(const std::string& file) {
    const auto sc = score::load(std::string(MELOVIO_WAUVIO_DIR) + "/wauvio/score/examples/" + file);
    const auto song = scoreToTracks(sc, kSr);
    CHECK(song.bpm == sc.tempo && song.tracks.size() >= sc.tracks.size());
    for (std::size_t i = 0u; i < sc.tracks.size(); ++i) {
        auto def = sc.tracks[i];
        def.pan = 0.0f;
        wauvio::StereoBuffer ref;
        std::shared_ptr<AudioAsset> mine;
        if (def.kind == score::TrackKind::Vocal) {
            ref = score::render_detail::render_vocal_track(def, sc, kSr);
            const auto r = VocalRenderWorker::renderTrackSync(1u, song.tracks[i].vocal, sc.tempo, kSr);
            CHECK(r.error.empty());
            mine = r.asset;
        } else {
            ref = def.kind == score::TrackKind::Drums ? score::render_detail::render_drums_track(def, sc, kSr)
                                                      : score::render_detail::render_instrument_track(def, sc, kSr);
            const auto r = MidiRenderWorker::renderTrackSync(1u, song.tracks[i].midi, kSr);
            CHECK(r.error.empty() && r.warning.empty());
            mine = r.asset;
        }
        const double a = level(ref.L, ref.R), b = level(mine->left, mine->right);
        std::printf("    %s / %s: Wauvio %.1f dB, Studio %.1f dB\n", file.c_str(), def.name.c_str(), a, b);
        CHECK(std::fabs(a - b) < 0.5);
    }
    return 0;
}

static int tracksSoundLikeTheScore() {
    std::vector<std::future<int>> jobs;
    for (const char* file : {"demo.wscore", "strum_demo.wscore", "vocal_demo.wscore", "expressive_demo.wscore"})
        jobs.push_back(std::async(std::launch::async, oneScore, std::string(file)));
    int failed = 0;
    for (auto& j : jobs) failed += j.get();
    return failed;
}

static int addsAndTakesAwaySongs() {
    Project p;
    UndoStack undo;
    undo.pushAndExecute(std::make_unique<AddTrackCommand>(p, TrackType::Audio, "Audio 1"));
    const auto text = "title \"T\"\ntempo 90\nmeter 3/4\nsmart_duck on\nmaster club\n"
                      "track bass : ElectricBass sidechain=kit {\nC2/4\n}\ndrums kit : Kit808 {\nkick x...\n}\nvocal v : yune {\nC4:ら/4\n}\n"
                      "sfx boom : \"cinematic_impact\" at=0 dur=1\n";
    addSong(p, undo, scoreToTracks(score::parse(text), kSr), false);
    CHECK(p.tracks.size() == 4u && p.bpm == 90.0 && p.time_sig_num == 3 && p.mastering.enabled && p.smart_duck > 0.0f);   // replaced an empty project
    CHECK(p.tracks[0].sidechain.enabled && p.tracks[0].sidechain.key_track == p.tracks[1].id);
    CHECK(p.tracks[2].in_front && p.tracks[3].clips.size() == 1u && p.findAsset(p.tracks[3].clips[0].asset_id));
    std::map<std::uint64_t, int> seen;
    for (const auto& t : p.tracks) { ++seen[t.id]; for (const auto& n : t.midi.notes) ++seen[n.id]; for (const auto& c : t.clips) ++seen[c.id]; }
    for (const auto& [id, n] : seen) CHECK(id != 0u && n == 1);
    addSong(p, undo, scoreToTracks(score::parse("tempo 140\ntrack a : Celesta {\nC4/4\n}\n"), kSr), false);
    CHECK(p.tracks.size() == 5u && p.bpm == 90.0);   // joins, so the tempo stays
    undo.undo();
    undo.undo();
    CHECK(p.tracks.size() == 1u && p.tracks[0].name == "Audio 1" && p.bpm == 120.0 && !p.mastering.enabled);
    undo.redo();
    CHECK(p.tracks.size() == 4u && p.bpm == 90.0);

    const auto page = projectToScore(p);
    const auto back = score::parse(page);
    CHECK(back.tracks.size() == 3u && back.tempo == 90.0);
    return 0;
}

static int composerBecomesTracks() {
    wauvio::compose::ComposeConfig cfg;
    cfg.quick_bars = 4;
    cfg.genre = "lofi hip hop";
    const auto song = wauvio::compose::Composer(cfg).compose();
    const auto in = composedToTracks(song, kSr);
    CHECK(in.tracks.size() >= 3u);
    std::size_t notes = 0u;
    for (const auto& t : in.tracks) notes += t.midi.notes.size();
    CHECK(notes > 20u && in.bpm == song.config.bpm);
    for (const auto& n : in.notes) std::printf("    %s\n", n.c_str());
    // The first melodic part keeps the sound of the genre.
    CHECK(std::any_of(in.tracks.begin(), in.tracks.end(), [](const Track& t) { return !t.midi.genre.empty(); }));
    return 0;
}

static int humBecomesASong() {
    // "Hums" four bars with a soft voice-like tone, at 100 bpm, 30 cents flat.
    static constexpr int kTune[] = {60, 62, 64, 67, 64, 62, 60, 60};
    std::vector<float> hum(kSr / 2, 0.0f);
    double phase = 0.0;
    for (const int m : kTune) {
        const auto n = static_cast<std::size_t>(1.2 * kSr);
        for (std::size_t i = 0u; i < n; ++i) {
            const double t = static_cast<double>(i) / kSr, env = std::min({1.0, t / 0.04, (1.2 - t) / 0.08});
            phase += 2.0 * wauvio::PI * 440.0 * std::pow(2.0, (m - 0.3 - 69) / 12.0) / kSr;
            hum.push_back(static_cast<float>(0.25 * env * (std::sin(phase) + 0.4 * std::sin(2 * phase) + 0.2 * std::sin(3 * phase))));
        }
    }
    const auto take = wauvio::analyze::transcribe_hum(hum.data(), hum.size(), kSr);
    CHECK(take.notes.size() == 8u);
    HumSongOptions o;
    o.sing = true;
    o.lyrics = "さくらさくらはる";
    const auto s = songFromHum(take, o);
    CHECK(!s.tune.empty() && !s.chords.empty() && s.voice.size() == 1u);
    const auto& v = s.voice[0].vocal;
    CHECK(v.notes.size() >= 8u && v.notes[0].lyric == "さ" && !v.notes[0].pitch_bend.empty() && !v.expr_lanes[0].empty());
    CHECK(std::is_sorted(v.expr_lanes[0].begin(), v.expr_lanes[0].end(), [](const auto& a, const auto& b) { return a.first < b.first; }));
    auto first = v;
    first.notes.resize(8u);
    const auto r = VocalRenderWorker::renderTrackSync(1u, first, s.tune.bpm, kSr);
    CHECK(r.error.empty() && level(r.asset->left, r.asset->right) > 0.0);
    return 0;
}

/// Every name that Studio shows or writes into a score is the instrument it says.
static int everyInstrumentIsFoundByItsNames() {
    const auto& reg = wauvio::instruments::ensure_builtin_instruments_registered();
    std::set<std::string> ids;
    std::size_t variants = 0u;
    for (const auto& e : melovio::engine::instrumentCatalog()) {
        CHECK(ids.insert(e.name).second);
        if (wauvio::instruments::create_kit_by_name(e.name)) continue;
        const auto* a = reg.find_instrument(e.name);
        const auto* b = reg.find_instrument(e.title);
        CHECK(a && a == b);
        if (a->base_type != "Winst") continue;
        ++variants;
        CHECK(e.tags[0] && a->display_name == e.title);
        const auto inst = wauvio::instruments::create_by_name(e.title);
        CHECK(inst && inst->name == e.title);
    }
    CHECK(variants == 500u);

    // One of them plays in a project and leaves it as its nearest General MIDI sound.
    melovio::state::MidiTrackData midi;
    midi.instrument_name = "Romantic Solo Violin";
    midi.notes = {{}};
    midi.notes[0].midi_note = 69;
    midi.notes[0].duration_sec = 0.5;
    const auto r = melovio::engine::MidiRenderWorker::renderTrackSync(0u, midi, 48000u);
    CHECK(r.asset && r.warning.empty());
    float peak = 0.0f;
    for (const float x : r.asset->left) peak = std::max(peak, std::fabs(x));
    CHECK(peak > 0.01f);
    CHECK(melovio::engine::midiProgramOf(midi) == 40);
    midi.instrument_name = "Old Music Box";
    CHECK(melovio::engine::midiProgramOf(midi) == 10);
    return 0;
}

static int everySoundSourcePlays() {
    MidiTrackData m;
    const auto note = [](double start, int pitch) {
        MidiNoteData n;
        n.start_sec = start;
        n.midi_note = pitch;
        return n;
    };
    m.notes = {note(0.0, 60), note(0.5, 64)};
    const auto loud = [&] {
        const auto r = MidiRenderWorker::renderTrackSync(1u, m, kSr);
        if (!r.error.empty() || !r.warning.empty()) std::fprintf(stderr, "%s%s\n", r.error.c_str(), r.warning.c_str());
        return r.error.empty() && r.warning.empty() && r.asset && level(r.asset->left, r.asset->right) > 0.0;
    };
    m.source = MidiSource::GeneralMidi;
    m.gm_program = 73;
    CHECK(loud());
    m.percussion = true;
    CHECK(loud());
    m.percussion = false;

    m.source = MidiSource::PresetFile;
    m.preset_path = std::string(MELOVIO_WAUVIO_DIR) + "/wauvio/ext/presets/examples/midnight_synth.winst";
    CHECK(loud());

    // A recording: one second of a 440 Hz tone, played a fifth higher, sounds at 659 Hz.
    const auto wav = (std::filesystem::temp_directory_path() / "melovio_sampler_test.wav").string();
    wauvio::StereoBuffer tone(static_cast<std::size_t>(kSr));
    for (std::size_t i = 0u; i < tone.size(); ++i) tone.L[i] = tone.R[i] = 0.4f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 440.0 * static_cast<double>(i) / kSr));
    wauvio::RenderOptions ro;
    ro.sample_rate = kSr;
    ro.normalize = false;
    wauvio::render(tone, wav, ro);
    m.source = MidiSource::Sampler;
    m.sampler.path = wav;
    m.sampler.root_note = 69;
    m.notes = {note(0.0, 76)};
    CHECK(loud());
    const auto r = MidiRenderWorker::renderTrackSync(1u, m, kSr);
    int crossings = 0;
    for (std::size_t i = 4410u; i < 17640u; ++i) crossings += r.asset->left[i - 1u] < 0.0f && r.asset->left[i] >= 0.0f;
    CHECK(std::abs(crossings / 0.3 - 659.3) < 10.0);

    m.sampler.path = "/nowhere.wav";
    const auto missing = MidiRenderWorker::renderTrackSync(1u, m, kSr);
    CHECK(!missing.error.empty() || !missing.warning.empty());
    std::filesystem::remove(wav);
    return 0;
}

static int masteredExportsAreLoudAndMarked() {
    const auto sc = score::parse("tempo 120\nmaster loud\ntrack a : AcousticGrandPiano {\n[(C4 E4 G4)/4 (F4 A4 C5)/4]*8\n}\n");
    Project p;
    UndoStack undo;
    p.sample_rate = kSr;
    addSong(p, undo, scoreToTracks(sc, kSr), true);
    CHECK(p.mastering.enabled);
    for (auto& t : p.tracks) {
        auto r = MidiRenderWorker::renderTrackSync(t.id, t.midi, kSr);
        CHECK(r.asset);
        p.registerAsset(r.asset);
        Clip c;
        c.id = p.allocateId();
        c.asset_id = r.asset->id;
        c.duration_sec = r.asset->durationSeconds();
        t.clips = {c};
    }
    wauvio::global_config().watermark_enabled = true;
    ExportOptions o;
    o.sample_rate = kSr;
    o.apply_mastering = p.mastering.enabled;
    o.master_settings = masterSettings(p.mastering);
    o.output_path = (std::filesystem::temp_directory_path() / "melovio_master_test.wav").string();
    std::string err;
    CHECK(OfflineExporter::exportSync(p, o, nullptr, &err));
    wauvio::global_config().watermark_enabled = false;
    const auto mix = OfflineExporter::mixDown(p, o);
    CHECK(std::abs(wauvio::fx::measure_loudness(mix, kSr).integrated_lufs - p.mastering.target_lufs) < 1.0);
    wauvio::watermark::VerifyConfig cfg;
    cfg.always_run_dsp = true;   // in the sound, not only in the file's header
    const auto v = wauvio::watermark::verify_wav_file(o.output_path, cfg);
    CHECK(v.detected && v.dsp_detected && (v.sub_flags & wauvio::SUB_MIDI));
    std::filesystem::remove(o.output_path);
    return 0;
}

int main() {
    wauvio::global_config().watermark_enabled = false;
    melovio::format::ensureV3VoicebankDir();
    const bool voices = melovio::format::availableV3VoiceIds().size() > 1u;
    if (!voices) std::printf("--  Yune's voices are missing (cmake -P cmake/fetch_voices.cmake), so the tests that need them are left out\n");
    RUN(effectsSoundLikeWauvios);
    if (voices) RUN(tracksSoundLikeTheScore);
    RUN(addsAndTakesAwaySongs);
    RUN(composerBecomesTracks);
    if (voices) RUN(humBecomesASong);
    RUN(everyInstrumentIsFoundByItsNames);
    RUN(everySoundSourcePlays);
    RUN(masteredExportsAreLoudAndMarked);
    return 0;
}
