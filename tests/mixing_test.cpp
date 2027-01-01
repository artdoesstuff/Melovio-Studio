// The mix: effects, vocoder, sidechain and smart ducking, and that an export sounds like playback.
#include "check.hpp"
#include "engine/EngineBridge.hpp"
#include "engine/MidiRenderWorker.hpp"
#include "engine/MixGraph.hpp"
#include "engine/OfflineExporter.hpp"

#include <wauvio/fx.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <new>

namespace fs = std::filesystem;
using namespace melovio::state;
using namespace melovio::engine;

// Counts heap allocations made while `g_watch` is on, to prove that the audio thread makes none.
static std::atomic<bool> g_watch{false};
static std::atomic<int> g_allocs{0};
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void* operator new(std::size_t n) {
    if (g_watch) ++g_allocs;
    if (void* p = std::malloc(n ? n : 1u)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static constexpr int kSr = 48000;
static const fs::path kDir = fs::temp_directory_path() / "melovio_mixing_test";

static double rms(const std::vector<float>& x, double from, double to) {
    double s = 0.0;
    const auto a = static_cast<std::size_t>(from * kSr), b = std::min(x.size(), static_cast<std::size_t>(to * kSr));
    for (std::size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(std::max<std::size_t>(1u, b - a)));
}

/// A track with one clip of `make(seconds)`.
template <typename F>
static std::uint64_t addTone(Project& p, const std::string& name, double seconds, F&& make) {
    auto a = std::make_shared<AudioAsset>();
    a->sample_rate = kSr;
    for (std::size_t i = 0u; i < static_cast<std::size_t>(seconds * kSr); ++i) a->left.push_back(make(static_cast<double>(i) / kSr));
    a->right = a->left;
    p.registerAsset(a);
    Track t = p.makeTrack(TrackType::Audio, name);
    t.gain = 1.0f;
    t.clips.push_back({p.allocateId(), name, a->id, 0.0, seconds});
    p.tracks.push_back(t);
    return t.id;
}
static float sine(double hz, double t, double amp = 0.3) { return static_cast<float>(amp * std::sin(2.0 * wauvio::PI * hz * t)); }

static std::vector<float> mixOf(const Project& p, double seconds, std::size_t block = 1024u, std::uint64_t from = 0u) {
    AssetRateCache rates;
    const auto dips = computeDuckDips(p, kSr, rates);
    MixGraph g(p, kSr, rates);
    g.setDips(dips.get());
    g.syncTo(from);
    std::vector<float> l(static_cast<std::size_t>(seconds * kSr)), r(l.size());
    for (std::size_t i = 0u; i < l.size(); i += block) g.render(from + i, l.data() + i, r.data() + i, std::min(block, l.size() - i));
    return l;
}

static int effectsNeverAllocateOrBreak() {
    for (int t = 0; t < static_cast<int>(FxType::Count); ++t) {
        const auto type = static_cast<FxType>(t);
        const auto& info = fxInfo(type);
        for (int extreme = 0; extreme < 4; ++extreme) {   // defaults, lowest, highest, damaged
            auto slot = makeDefaultFxSlot(type, 1u);
            for (std::size_t i = 0u; i < info.params.size(); ++i) {
                if (extreme == 1) slot.params[i] = info.params[i].min;
                if (extreme == 2) slot.params[i] = info.params[i].max;
                if (extreme == 3) slot.params[i] = std::nanf("");
            }
            auto chain = melovio::dsp::buildPreparedFxChain({slot}, kSr, 120.0);
            CHECK(chain.effects.size() == 1u);
            std::vector<float> l(kSr / 2), r(l.size());
            for (std::size_t i = 0u; i < l.size(); ++i) l[i] = r[i] = sine(220.0, static_cast<double>(i) / kSr);
            g_allocs = 0;
            g_watch = true;
            chain.syncTo(12.3);
            for (std::size_t i = 0u; i < l.size(); i += 480u) chain.processInPlace(l.data() + i, r.data() + i, std::min<std::size_t>(480u, l.size() - i));
            g_watch = false;
            if (g_allocs != 0) std::fprintf(stderr, "%s allocated %d times\n", info.name, g_allocs.load());
            CHECK(g_allocs == 0);
            const bool fine = std::all_of(l.begin(), l.end(), [](float x) { return std::isfinite(x) && std::fabs(x) < 60.0f; });
            if (!fine) std::fprintf(stderr, "%s broke (case %d)\n", info.name, extreme);
            CHECK(fine);
        }
    }
    return 0;
}

static int tempoEffectsFollowTheSong() {
    Project p;
    p.bpm = 90.0;   // a beat is 0.667 s
    addTone(p, "pad", 8.0, [](double t) { return sine(300.0, t); });
    p.tracks[0].fx_chain = {makeDefaultFxSlot(FxType::TempoDuck, 1u)};
    const auto whole = mixOf(p, 6.0);
    const double beat = 60.0 / 90.0;
    CHECK(rms(whole, 4 * beat + 0.01, 4 * beat + 0.04) < 0.6 * rms(whole, 5 * beat - 0.05, 5 * beat - 0.01));
    // Starting in the middle of the song lands on the same beat.
    for (const FxType type : {FxType::TempoDuck, FxType::Pump, FxType::TempoSyncMod}) {
        p.tracks[0].fx_chain = {makeDefaultFxSlot(type, 1u)};
        const auto all = mixOf(p, 6.0);
        const auto late = mixOf(p, 2.0, 333u, static_cast<std::uint64_t>(3.21 * kSr));
        for (double t = 1.0; t < 1.9; t += 0.05) {
            const double a = rms(all, 3.21 + t, 3.23 + t), b = rms(late, t, t + 0.02);
            if (std::fabs(a - b) > 0.02) std::fprintf(stderr, "%s at %.2f: %f, %f\n", fxTypeName(type), t, a, b);
            CHECK(std::fabs(a - b) < 0.02);
        }
    }
    return 0;
}

static int sidechainFollowsAnotherTrack() {
    Project p;
    const auto kick = addTone(p, "kick", 1.0, [](double t) { return t < 0.5 ? sine(60.0, t, 0.8) : 0.0f; });
    addTone(p, "bass", 1.0, [](double t) { return sine(1000.0, t); });
    p.tracks[0].mute = true;   // a muted key still ducks, but isn't heard
    const auto plain = mixOf(p, 1.0);
    p.tracks[1].sidechain.enabled = true;
    p.tracks[1].sidechain.key_track = kick;
    const auto ducked = mixOf(p, 1.0);
    CHECK(rms(ducked, 0.2, 0.45) < 0.2 * rms(plain, 0.2, 0.45));
    CHECK(rms(ducked, 0.95, 1.0) > 0.7 * rms(plain, 0.95, 1.0));
    // The order of the tracks makes no difference.
    std::swap(p.tracks[0], p.tracks[1]);
    CHECK(mixOf(p, 1.0) == ducked);
    return 0;
}

static int vocoderSpeaksWithAnotherTrack() {
    Project p;
    const auto voice = addTone(p, "voice", 2.0, [](double t) { return t < 1.0 ? sine(220.0, t) + sine(880.0, t) + sine(1760.0, t) : 0.0f; });
    p.tracks[0].mute = true;
    addTone(p, "pad", 2.0, [](double t) { return static_cast<float>(0.3 * (2.0 * std::fmod(110.0 * t, 1.0) - 1.0)); });
    p.tracks[1].vocoder.enabled = true;
    p.tracks[1].vocoder.voice_track = voice;
    const auto out = mixOf(p, 2.0);
    CHECK(rms(out, 0.3, 0.9) > 0.03);
    CHECK(rms(out, 1.5, 1.9) < 0.05 * rms(out, 0.3, 0.9));   // silent when the voice is
    return 0;
}

static int smartDuckMakesRoom() {
    Project p;
    addTone(p, "voice", 3.0, [](double t) { return t < 1.5 ? sine(1000.0, t, 0.2) : 0.0f; });
    p.tracks[0].in_front = true;
    addTone(p, "band", 3.0, [](double t) { return sine(1005.0, t, 0.3) + sine(80.0, t, 0.3); });
    p.smart_duck = 1.0f;
    AssetRateCache rates;
    const auto dips = computeDuckDips(p, kSr, rates);
    CHECK(dips && dips->deepest() > 3.0);

    // The same as Wauvio's own mixer.
    wauvio::fx::Mixer mixer(kSr);
    for (const auto& t : p.tracks) {
        const auto a = p.findAsset(t.clips[0].asset_id);
        wauvio::fx::Source s;
        s.audio.L = a->left;
        s.audio.R = a->right;
        s.gain = static_cast<float>(std::cos(wauvio::PI / 4));
        mixer.add_source(std::move(s));
    }
    mixer.smart_duck(0u, 1.0);
    const auto theirs = mixer.render();
    const auto ours = mixOf(p, 3.0, 777u);
    double worst = 0.0;
    for (std::size_t i = 0u; i < 2 * kSr; ++i) worst = std::max(worst, static_cast<double>(std::fabs(ours[i] - theirs.L[i])));
    if (worst > 1e-4) std::fprintf(stderr, "furthest from Wauvio: %f\n", worst);
    CHECK(worst < 1e-4);
    return 0;
}

static int exportSoundsLikePlayback() {
    Project p;
    p.bpm = 100.0;
    p.master_gain = 0.8f;
    const auto voice = addTone(p, "voice", 2.0, [](double t) { return sine(700.0, t, 0.2 * (0.5 + 0.5 * std::sin(9.0 * t))); });
    addTone(p, "band", 2.0, [](double t) { return sine(710.0, t, 0.25) + sine(90.0, t, 0.2); });
    addTone(p, "kick", 2.0, [](double t) { return std::fmod(t, 0.6) < 0.1 ? sine(55.0, t, 0.6) : 0.0f; });
    p.tracks[0].in_front = true;
    p.tracks[1].sidechain = {true, p.tracks[2].id};
    p.tracks[1].vocoder = {true, voice};
    p.tracks[1].fx_chain = {makeDefaultFxSlot(FxType::TempoDuck, 1u), makeDefaultFxSlot(FxType::EQ, 2u)};
    p.tracks[0].send_reverb = 0.4f;
    p.tracks[2].send_delay = 0.3f;
    p.master_fx_chain = {makeDefaultFxSlot(FxType::Compressor, 3u)};
    p.smart_duck = 0.7f;

    EngineBridge engine;
    engine.prepare(kSr);
    engine.syncArrangement(p);
    engine.waitForDuck();
    engine.setMetronomeEnabled(false);
    engine.play();
    std::vector<float> live(2u * 3u * kSr);
    for (std::size_t i = 0u; i < live.size() / 2u; i += 480u) {
        g_allocs = 0;
        g_watch = true;
        engine.renderBlock(live.data() + 2u * i, 480u);
        g_watch = false;
        CHECK(g_allocs == 0);
    }

    ExportOptions o;
    o.output_path = (kDir / "mix.wav").string();
    o.bit_depth = 32;
    o.sample_rate = kSr;
    o.export_stems = true;
    std::string err;
    wauvio::global_config().watermark_enabled = false;   // it is the only thing playback doesn't have
    CHECK(OfflineExporter::exportSync(p, o, nullptr, &err));
    wauvio::global_config().watermark_enabled = true;
    const auto wav = wauvio::fx::read_wav(o.output_path);
    CHECK(wav.sample_rate == kSr && wav.frames() >= 3u * kSr);
    double diff = 0.0, sum = 0.0;
    for (std::size_t i = 0u; i < 3u * kSr; ++i) {
        const double d = wav.channels[0][i] - live[2u * i];
        diff += d * d;
        sum += static_cast<double>(live[2u * i]) * live[2u * i];
    }
    const double off = 10.0 * std::log10(diff / sum + 1e-20);
    std::printf("    export against playback: %.1f dB\n", off);
    CHECK(sum > 1.0 && off < -90.0);
    for (int i = 1; i <= 3; ++i) CHECK(fs::exists(kDir / ("mix_stem_" + std::to_string(i) + ".wav")));

    // Muting everything in front switches the ducking off again.
    p.tracks[0].mute = true;
    engine.syncArrangement(p);
    engine.waitForDuck();
    CHECK(!engine.isDuckPending());
    return 0;
}

static int convertsAudioOfAnotherRate() {
    Project p;
    auto a = std::make_shared<AudioAsset>();
    a->sample_rate = 24000u;
    for (int i = 0; i < 24000; ++i) a->left.push_back(sine(500.0, i / 24000.0));
    a->right = a->left;
    p.registerAsset(a);
    Track t = p.makeTrack(TrackType::Audio, "slow");
    t.clips.push_back({p.allocateId(), "slow", a->id, 0.0, 1.0});
    p.tracks.push_back(t);
    const auto out = mixOf(p, 1.0);
    int crossings = 0;
    for (std::size_t i = 1u; i < out.size(); ++i) if ((out[i - 1u] < 0.0f) != (out[i] < 0.0f)) ++crossings;
    CHECK(std::abs(crossings - 1000) < 5);
    return 0;
}

int main() {
    fs::create_directories(kDir);
    RUN(effectsNeverAllocateOrBreak);
    RUN(tempoEffectsFollowTheSong);
    RUN(sidechainFollowsAnotherTrack);
    RUN(vocoderSpeaksWithAnotherTrack);
    RUN(smartDuckMakesRoom);
    RUN(exportSoundsLikePlayback);
    RUN(convertsAudioOfAnotherRate);
    std::error_code ec;
    fs::remove_all(kDir, ec);
    return 0;
}
