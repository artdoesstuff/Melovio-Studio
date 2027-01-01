#pragma once

#include "../dsp/RtFxChain.hpp"
#include "../state/ProjectState.hpp"

#include <wauvio/fx/effects/smart_duck.hpp>
#include <wauvio/fx/effects/vocoder.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace melovio::engine {

using DuckDips = wauvio::fx::SmartDuck::Dips;

/// Audio at the rate a mix runs at. Assets that have another rate are converted once and then kept while they are in use.
class AssetRateCache {
public:
    std::shared_ptr<const melovio::state::AudioAsset> at(const std::shared_ptr<melovio::state::AudioAsset>& asset, int sample_rate);

private:
    struct Entry {
        std::weak_ptr<melovio::state::AudioAsset> from;
        const float* samples = nullptr;   ///< changes when the asset gets other audio
        std::size_t frames = 0u;
        int sample_rate = 0;
        std::shared_ptr<const melovio::state::AudioAsset> converted;
    };
    std::unordered_map<std::uint64_t, Entry> entries_;
};

/// The whole mix of a project, built off the audio thread. Playback and export both run this, so they sound the same.
///
/// Per track: clips, inserts, vocoder, sidechain, smart ducking, fader and pan, sends. Then the return effects and the
/// master inserts. render() allocates nothing.
class MixGraph {
public:
    static constexpr std::size_t kBlock = 1024u;

    /// Lets the exporter have the parts of a mix, one block at a time.
    class Listener {
    public:
        virtual ~Listener() = default;
        /// One track after its fader.
        virtual void onTrack(std::size_t track, std::uint64_t pos, const float* l, const float* r, std::size_t n) = 0;
        /// False when only the tracks are wanted: sends and master are then left out.
        virtual bool wantsMix() const { return true; }
    };

    MixGraph(const melovio::state::Project& project, int sample_rate, AssetRateCache& rates);

    /// Call when playback starts or jumps: puts everything that follows the song's beat in its place.
    void syncTo(std::uint64_t pos) noexcept;

    /// Renders `n` samples from `pos` into L and R (overwriting them). `track_peaks` gets the level of the first
    /// `num_peaks` tracks.
    void render(std::uint64_t pos, float* L, float* R, std::size_t n, float* track_peaks = nullptr, std::size_t num_peaks = 0u,
                Listener* listener = nullptr) noexcept;

    /// How far smart ducking turns the band down. Null = not at all. Not owned; exchange it only between two render() calls.
    void setDips(const DuckDips* dips) noexcept { dips_ = dips; }
    bool wantsDips() const noexcept { return wants_dips_; }

    std::uint64_t endSample() const noexcept { return end_sample_; }   ///< the end of the last clip
    double tailSeconds() const noexcept { return tail_seconds_; }      ///< how long the effects may ring after that
    std::size_t trackCount() const noexcept { return tracks_.size(); }
    bool audible(std::size_t track) const noexcept { return tracks_[track].audible; }
    bool inFront(std::size_t track) const noexcept { return tracks_[track].in_front; }

private:
    struct ClipRun {
        std::shared_ptr<const melovio::state::AudioAsset> asset;
        const float* left = nullptr;
        const float* right = nullptr;
        std::size_t asset_frames = 0u;
        std::uint64_t start = 0u;
        std::uint64_t end = 0u;
        std::uint64_t source_offset = 0u;
        std::uint64_t fade_in = 0u;
        std::uint64_t fade_out = 0u;
        float gain = 1.0f;
    };
    struct Audio {
        std::vector<float> l, r;
        void make() { l.assign(kBlock, 0.0f); r.assign(kBlock, 0.0f); }
    };
    /// The filters that turn a track down where smart ducking says so. The same sum as wauvio::fx::SmartDuck::apply(), but
    /// it can run block by block.
    struct Duck {
        static constexpr int kBands = wauvio::fx::SmartDuck::kBands;
        std::array<double, kBands> z1l{}, z2l{}, z1r{}, z2r{};
    };
    struct TrackRun {
        float gain_l = 0.0f;
        float gain_r = 0.0f;
        float send_reverb = 0.0f;
        float send_delay = 0.0f;
        bool audible = true;
        bool needed = true;      ///< heard, or used by a vocoder or sidechain that is heard
        bool in_front = false;
        std::vector<ClipRun> clips;
        melovio::dsp::RtFxChain inserts;
        int voice = -1;
        std::unique_ptr<wauvio::fx::Vocoder> vocoder;
        int key = -1;
        std::unique_ptr<wauvio::fx::Compressor> ducker;
        Duck duck;
        Audio dry;               ///< after the inserts
        Audio spoken;            ///< after the vocoder, if there is one
        Audio out;               ///< after the sidechain
        const Audio& afterVocoder() const { return vocoder ? spoken : dry; }
    };

    void renderBlock(std::uint64_t pos, float* L, float* R, std::size_t n, float* peaks, std::size_t num_peaks, Listener* listener) noexcept;
    void playClips(TrackRun& t, std::uint64_t pos, std::size_t n) noexcept;
    void duck(TrackRun& t, std::uint64_t pos, std::size_t n) noexcept;

    int sample_rate_;
    std::vector<TrackRun> tracks_;
    melovio::dsp::RtFxChain master_;
    wauvio::fx::FdnReverb reverb_;
    wauvio::fx::StereoDelay delay_;
    Audio to_reverb_, to_delay_;
    bool uses_reverb_ = false;
    bool uses_delay_ = false;
    bool wants_dips_ = false;
    const DuckDips* dips_ = nullptr;
    std::array<double, Duck::kBands> b0_{}, a1_{}, a2_{};
    std::uint64_t end_sample_ = 0u;
    double tail_seconds_ = 0.0;
};

/// Plays the whole project once to work out its smart ducking. Empty when it has none. `stop` ends it early.
std::shared_ptr<const DuckDips> computeDuckDips(const melovio::state::Project& project, int sample_rate, AssetRateCache& rates,
                                                const std::atomic<bool>* stop = nullptr);

} // namespace melovio::engine
