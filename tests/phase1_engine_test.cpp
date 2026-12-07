#include "engine/EngineBridge.hpp"
#include "engine/Transport.hpp"

#include <Cask.hpp>

#define MELOVIO_CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #expr); \
    return 1; } } while (0)
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

struct TestCaskProbe {
    std::string project_name;
    double bpm = 120.0;
    std::filesystem::path sample_path;
    std::vector<float> curve;
};
CASK_STRUCT(TestCaskProbe, project_name, bpm, sample_path, curve)

int main() {
    using namespace melovio::engine;

    // 1. Test SPSC Ring Buffer
    {
        SpscRingBuffer<int, 8> q;
        for (int i = 1; i <= 7; ++i) MELOVIO_CHECK(q.push(i));
        MELOVIO_CHECK(!q.push(8)); // full at Capacity - 1
        for (int i = 1; i <= 7; ++i) {
            int v = 0;
            MELOVIO_CHECK(q.pop(v));
            MELOVIO_CHECK(v == i);
        }
        int dummy = 0;
        MELOVIO_CHECK(!q.pop(dummy));
    }

    // 2. Test Transport formatting & loop wrapping
    {
        auto pos = Transport::computePosition(48000u * 2u, 48000u, 120.0, 4, 4);
        MELOVIO_CHECK(pos.bar == 2 && pos.beat == 1 && pos.tick == 0);
        MELOVIO_CHECK(Transport::formatBarsBeatsTicks(pos) == "002:01:000");
        MELOVIO_CHECK(Transport::formatTimecode(65.125) == "01:05.125");
    }

    // 3. Test EngineBridge: Metronome click + Test Sine + Telemetry + Analysis Tap
    {
        EngineBridge bridge;
        bridge.prepare(48000u);
        bridge.setBpm(120.0);
        bridge.setMetronomeEnabled(true);
        bridge.setMetronomeGain(0.8f);
        bridge.setLoopEnabled(true);
        bridge.setLoopRange(0u, 24000u);
        bridge.play();

        std::vector<float> buf(512u * 2u, 0.0f);
        bridge.renderBlock(buf.data(), 512u);

        // Downbeat click should fire at sample 0
        const float pk = bridge.telemetry().master_peak_l.load();
        MELOVIO_CHECK(pk > 0.2f);
        MELOVIO_CHECK(bridge.telemetry().is_playing.load());
        MELOVIO_CHECK(bridge.telemetry().playhead_samples.load() == 512u);

        // Pop analysis tap samples
        std::vector<float> tap(512u * 2u, 0.0f);
        MELOVIO_CHECK(bridge.popAnalysisSamples(tap.data(), tap.size()) == 1024u);

        // Test sine wave when stopped
        bridge.stop();
        bridge.setMetronomeEnabled(false);
        bridge.setTestToneEnabled(true);
        bridge.setTestToneFreq(440.0);
        bridge.renderBlock(buf.data(), 512u);
        MELOVIO_CHECK(bridge.telemetry().master_rms_l.load() > 0.1f);
        MELOVIO_CHECK(!bridge.telemetry().is_playing.load());
    }

    // 4. Test Cask.hpp under C++20 (including std::filesystem::path u8string shim + LZ77)
    {
        TestCaskProbe in{"Melovio Phase 1", 128.5, std::filesystem::path("audio/test.wav"), {0.1f, 0.5f, 0.9f}};
        const auto bytes = cask::serialize(in, cask::SaveOptions{true, false});
        const auto out = cask::deserialize<TestCaskProbe>(bytes);
        MELOVIO_CHECK(out.project_name == in.project_name);
        MELOVIO_CHECK(std::fabs(out.bpm - in.bpm) < 1e-9);
        MELOVIO_CHECK(out.sample_path == in.sample_path);
        MELOVIO_CHECK(out.curve == in.curve);
    }

    std::printf("ALL PHASE 1 ENGINE & CASK C++20 TESTS PASSED!\n");
    return 0;
}
