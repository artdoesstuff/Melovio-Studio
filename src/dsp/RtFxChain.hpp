#pragma once

#include "../state/FxState.hpp"

#include <wauvio/fx.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace melovio::dsp {

/// Strictly zero-allocation RT peak limiter (replaces std::deque in wauvio::fx::Limiter during live playback).
class RtLimiter final : public wauvio::fx::Effect {
public:
    double ceiling_db = -1.0;
    double input_gain_db = 0.0;
    double release_ms = 80.0;

    std::string name() const override { return "RtLimiter"; }
    void reset() override { env_ = 1.0; }

    using Effect::process;
    void process(float* L, float* R, size_t n) override {
        const float in_g = static_cast<float>(wauvio::fx::db_to_lin(input_gain_db));
        const double ceil_lin = wauvio::fx::db_to_lin(ceiling_db);
        const double rel_coef = std::exp(-1.0 / std::max(1.0, release_ms * 0.001 * sr_));
        for (size_t i = 0; i < n; ++i) {
            const float l = std::isfinite(L[i]) ? (L[i] * in_g) : 0.0f;
            const float r = std::isfinite(R[i]) ? (R[i] * in_g) : 0.0f;
            const double pk = std::max(std::fabs(static_cast<double>(l)),
                                       std::fabs(static_cast<double>(r)));
            const double target_g = (pk > ceil_lin && pk > 1e-12) ? (ceil_lin / pk) : 1.0;
            if (target_g < env_) {
                env_ = target_g;
            } else {
                env_ = target_g + (env_ - target_g) * rel_coef;
                if (std::fabs(target_g - env_) < 1e-12) env_ = target_g; // snap denormals
            }
            const float g = static_cast<float>(env_);
            L[i] = l * g;
            R[i] = r * g;
        }
    }

private:
    double env_ = 1.0;
};

/// Strictly zero-allocation RT waveshaper/saturator (no per-block vector allocations).
class RtSaturator final : public wauvio::fx::Effect {
public:
    int mode = 0; // 0=Soft, 1=Tube, 2=Tape, 3=Hard, 4=Fold, 5=Asym
    double drive_db = 8.0;
    double bias = 0.0;
    double mix = 0.7;
    double output_db = 0.0;

    std::string name() const override { return "RtSaturator"; }
    void reset() override {}

    using Effect::process;
    void process(float* L, float* R, size_t n) override {
        const float drive = static_cast<float>(wauvio::fx::db_to_lin(drive_db));
        const float out_g = static_cast<float>(wauvio::fx::db_to_lin(output_db));
        const float wet = static_cast<float>(std::clamp(mix, 0.0, 1.0));
        const float dry = 1.0f - wet;
        const float b = static_cast<float>(std::clamp(bias, -1.0, 1.0)) * 0.25f;
        const float bias_dc = std::tanh(b); // hoisted out of sample loop

        auto shape = [&](float x) noexcept -> float {
            const float d = x * drive + b;
            float y = d;
            switch (mode) {
                case 0: y = std::tanh(d); break;
                case 1: y = std::tanh(d * 0.9f + 0.15f * d * d); break;
                case 2: y = d / (1.0f + std::fabs(d)); break;
                case 3: y = std::clamp(d, -1.0f, 1.0f); break;
                case 4: y = std::sin(d * 1.5707963f); break;
                default: y = (d >= 0.0f) ? std::tanh(d * 1.2f) : std::tanh(d * 0.8f); break;
            }
            return (y - bias_dc) * out_g;
        };

        for (size_t i = 0; i < n; ++i) {
            const float xl = std::isfinite(L[i]) ? L[i] : 0.0f;
            const float xr = std::isfinite(R[i]) ? R[i] : 0.0f;
            L[i] = xl * dry + shape(xl) * wet;
            R[i] = xr * dry + shape(xr) * wet;
        }
    }
};

/// The limiter Wauvio's composer puts on its songs (`softlimit` in scores).
class RtSoftLimiter : public wauvio::fx::Effect {
public:
    float ceiling = 0.92f;
    std::string name() const override { return "RtSoftLimiter"; }
    void reset() override {}
    using Effect::process;
    void process(float* L, float* R, size_t n) override {
        for (size_t i = 0; i < n; ++i) {
            L[i] = wauvio::fx::basic::distortion::soft_limit(L[i], ceiling);
            R[i] = wauvio::fx::basic::distortion::soft_limit(R[i], ceiling);
        }
    }
};

/// Largest block the effects are prepared for. Longer ones would make them allocate on the audio thread.
inline constexpr std::size_t kMaxFxBlock = 4096u;

/// Prepared FX chain, built off-thread and run lock-free on the audio thread.
struct RtFxChain {
    std::vector<std::unique_ptr<wauvio::fx::Effect>> effects;

    /// Lines the effects that follow the beat up with the song, `seconds` after its start. Call it when playback begins or
    /// jumps. Their other state (filters, delay lines) is left alone, and nothing is allocated.
    void syncTo(double seconds) noexcept {
        for (const auto& s : synced_) s.move(*s.effect, seconds, s.offset);
    }

    void processInPlace(float* L, float* R, size_t n) noexcept {
        for (auto& fx : effects) {
            if (!fx || fx->bypass) continue;
            for (size_t done = 0; done < n; done += kMaxFxBlock) fx->process(L + done, R + done, std::min(kMaxFxBlock, n - done));
        }
    }

    double tailSeconds() const {
        double t = 0.0;
        for (const auto& fx : effects) if (fx && !fx->bypass) t += fx->tail_seconds();
        return t;
    }

    void add(std::unique_ptr<wauvio::fx::Effect> fx) {
        using namespace wauvio::fx;
        if (!fx) return;
        if (auto* pump = dynamic_cast<Pump*>(fx.get())) {
            synced_.push_back({pump, 0.0, [](Effect& e, double sec, double) {
                auto& p = static_cast<Pump&>(e);
                p.offset_sec = -sec;
                p.reset();
            }});
        } else if (auto* duck = dynamic_cast<SidechainDuck*>(fx.get())) {
            synced_.push_back({duck, duck->phase_beats, [](Effect& e, double sec, double offset) {
                auto& d = static_cast<SidechainDuck&>(e);
                const double every = std::max(0.0625, d.division_beats);
                d.phase_beats = std::fmod(sec * d.bpm / 60.0 + std::fmod(offset, every), every);
                d.reset();
            }});
        } else if (auto* mod = dynamic_cast<TempoSyncMod*>(fx.get())) {
            synced_.push_back({mod, mod->phase, [](Effect& e, double sec, double offset) {
                auto& m = static_cast<TempoSyncMod&>(e);
                m.phase = std::fmod(sec * m.bpm / 60.0 / std::max(0.03125, m.division_beats) + offset, 1.0);
                m.reset();
            }});
        }
        effects.push_back(std::move(fx));
    }

private:
    struct Synced {
        wauvio::fx::Effect* effect;
        double offset;   ///< the phase set by the user
        void (*move)(wauvio::fx::Effect&, double seconds, double offset);
    };
    std::vector<Synced> synced_;
};

/// Builds one effect. `song_bpm` is used by the tempo effects whose own tempo is 0.
inline std::unique_ptr<wauvio::fx::Effect> buildPreparedFx(const melovio::state::FxSlotState& slot, int sample_rate,
                                                           double song_bpm = 120.0) {
    using namespace wauvio::fx;
    using T = melovio::state::FxType;

    const int safe_sr = (sample_rate > 0) ? sample_rate : 48000;
    const auto& info = melovio::state::fxInfo(slot.type);
    // A knob's value, kept inside the range the rack shows, so that a damaged project can't blow up an effect.
    const auto p = [&](std::size_t i) -> double {
        const auto& k = info.params[i];
        const float v = slot.params[i];
        return std::isfinite(v) ? std::clamp(static_cast<double>(v), static_cast<double>(k.min), static_cast<double>(k.max))
                                : static_cast<double>(k.def);
    };
    const auto on = [&](std::size_t i) { return p(i) > 0.5; };
    const auto pick = [&](std::size_t i) { return static_cast<int>(std::lround(p(i))); };
    const auto bpm = [&](std::size_t i) { return p(i) >= 20.0 ? p(i) : std::clamp(song_bpm, 20.0, 999.0); };
    std::unique_ptr<Effect> fx;

    switch (slot.type) {
        case T::Utility: {
            auto e = std::make_unique<Utility>();
            e->gain_db = p(0); e->pan = p(1); e->mono = on(2);
            e->invert_left = on(3); e->invert_right = on(4); e->remove_dc = on(5);
            fx = std::move(e);
            break;
        }
        case T::EQ: {
            auto e = std::make_unique<EQ>();
            if (std::isfinite(slot.params[0]) && slot.params[0] > 20.0f) e->highpass(p(0), 12);
            if (p(8) < 19900.0) e->lowpass(p(8), 12);
            e->low_shelf(p(6), p(1), 0.707);
            e->peak(p(2), p(3), p(4));
            e->high_shelf(p(7), p(5), 0.707);
            fx = std::move(e);
            break;
        }
        case T::Compressor: {
            auto e = std::make_unique<Compressor>();
            e->threshold_db = p(0); e->ratio = p(1); e->attack_ms = p(2); e->release_ms = p(3); e->makeup_db = p(4); e->mix = p(5);
            fx = std::move(e);
            break;
        }
        case T::Limiter: {
            auto e = std::make_unique<RtLimiter>();
            e->ceiling_db = p(0); e->input_gain_db = p(1); e->release_ms = p(2);
            fx = std::move(e);
            break;
        }
        case T::Gate: {
            auto e = std::make_unique<Gate>();
            e->threshold_db = p(0); e->range_db = p(1); e->attack_ms = p(2); e->release_ms = p(3);
            fx = std::move(e);
            break;
        }
        case T::Pump: {
            auto e = std::make_unique<Pump>();
            e->bpm = bpm(0); e->depth = p(1); e->release_ms = p(2); e->shape = p(3);
            fx = std::move(e);
            break;
        }
        case T::MultibandCompressor: {
            auto e = std::make_unique<MultibandCompressor>();
            e->low_freq = p(0); e->high_freq = p(1);
            e->low.threshold_db = p(2); e->mid.threshold_db = p(3); e->high.threshold_db = p(4); e->mix = p(5);
            fx = std::move(e);
            break;
        }
        case T::Saturator: {
            auto e = std::make_unique<RtSaturator>();
            e->mode = pick(0); e->drive_db = p(1); e->bias = p(2); e->mix = p(3); e->output_db = p(4);
            fx = std::move(e);
            break;
        }
        case T::Bitcrusher: {
            auto e = std::make_unique<Bitcrusher>();
            e->bits = p(0); e->downsample = p(1); e->mix = p(2);
            fx = std::move(e);
            break;
        }
        case T::Tremolo: {
            auto e = std::make_unique<Tremolo>();
            e->rate_hz = p(0); e->depth = p(1); e->stereo_phase_deg = p(2);
            fx = std::move(e);
            break;
        }
        case T::AutoPan: {
            auto e = std::make_unique<AutoPan>();
            e->rate_hz = p(0); e->depth = p(1);
            fx = std::move(e);
            break;
        }
        case T::StereoChorus: {
            auto e = std::make_unique<StereoChorus>();
            e->rate_hz = p(0); e->depth_ms = p(1); e->delay_ms = p(2); e->spread = p(3); e->mix = p(4);
            fx = std::move(e);
            break;
        }
        case T::StereoDelay: {
            auto e = std::make_unique<StereoDelay>();
            e->time_ms = p(0); e->feedback = p(1); e->ping_pong = on(2); e->highcut_hz = p(3); e->mix = p(4);
            fx = std::move(e);
            break;
        }
        case T::StereoImager: {
            auto e = std::make_unique<StereoImager>();
            e->width = p(0); e->mid_gain_db = p(1); e->side_gain_db = p(2); e->mono_below_hz = p(3); e->balance = p(4);
            fx = std::move(e);
            break;
        }
        case T::FdnReverb: {
            auto e = std::make_unique<FdnReverb>();
            e->decay_s = p(0); e->predelay_ms = p(1); e->size = p(2); e->damping_hz = p(3); e->lowcut_hz = p(4); e->mix = p(5);
            fx = std::move(e);
            break;
        }
        case T::ConvolutionReverb: {
            auto e = std::make_unique<ConvolutionReverb>();
            bool from_file = false;
            if (!slot.extra_path.empty()) {
                try {
                    e->load_ir(slot.extra_path);
                    from_file = true;
                } catch (const std::exception&) {}   // missing or damaged file: the built-in room plays instead
            }
            if (!from_file) {
                switch (pick(0)) {
                    case 0: e->set_ir(ir::room()); break;
                    case 1: e->set_ir(ir::chamber()); break;
                    case 2: e->set_ir(ir::hall()); break;
                    case 3: e->set_ir(ir::cathedral()); break;
                    default: e->set_ir(ir::plate()); break;
                }
            }
            e->predelay_ms = p(1); e->mix = p(2);
            fx = std::move(e);
            break;
        }
        case T::Tape: {
            auto e = std::make_unique<Tape>();
            e->wow_cents = p(0); e->flutter_cents = p(1); e->drive_db = p(2); e->bump_db = p(3); e->tone_hz = p(4);
            e->hiss_db = p(5) <= -89.5 ? -120.0 : p(5);
            e->dropouts = p(6); e->mix = p(7); e->output_db = p(8);
            fx = std::move(e);
            break;
        }
        case T::Vinyl: {
            auto e = std::make_unique<Vinyl>();
            static constexpr double kSpeeds[3] = {33.333, 45.0, 78.0};
            e->crackle = p(0); e->pops = p(1); e->scratch = p(2);
            e->noise_db = p(3) <= -89.5 ? -120.0 : p(3);
            e->rumble_db = p(4) <= -89.5 ? -120.0 : p(4);
            e->warp_cents = p(5); e->drive_db = p(6); e->lowcut_hz = p(7); e->tone_hz = p(8); e->width = p(9);
            e->rpm = kSpeeds[pick(10)]; e->mix = p(11); e->output_db = p(12);
            fx = std::move(e);
            break;
        }
        case T::ShimmerReverb: {
            auto e = std::make_unique<ShimmerReverb>();
            e->shimmer = p(0); e->octaves = pick(1); e->decay_s = p(2); e->size = p(3); e->predelay_ms = p(4);
            e->damping_hz = p(5); e->tone_hz = p(6); e->lowcut_hz = p(7); e->width = p(8); e->mix = p(9);
            fx = std::move(e);
            break;
        }
        case T::DeEsser: {
            auto e = std::make_unique<DeEsser>();
            e->amount_db = p(0); e->freq_hz = p(1); e->threshold_db = p(2); e->attack_ms = p(3); e->release_ms = p(4); e->listen = on(5);
            fx = std::move(e);
            break;
        }
        case T::TransientShaper: {
            auto e = std::make_unique<TransientShaper>();
            e->attack_db = p(0); e->sustain_db = p(1); e->speed_ms = p(2); e->mix = p(3); e->output_db = p(4);
            fx = std::move(e);
            break;
        }
        case T::TempoDuck: {
            auto e = std::make_unique<SidechainDuck>();
            e->bpm = bpm(0); e->division_beats = p(1); e->phase_beats = p(2); e->depth_db = p(3); e->attack_ms = p(4);
            e->hold_ms = p(5); e->release_ms = p(6); e->curve = p(7); e->mix = p(8);
            fx = std::move(e);
            break;
        }
        case T::TempoSyncMod: {
            auto e = std::make_unique<TempoSyncMod>();
            e->mode = static_cast<TempoSyncMod::Mode>(pick(0));
            e->wave = static_cast<TempoSyncMod::Wave>(pick(1));
            e->bpm = bpm(2); e->division_beats = p(3); e->depth = p(4); e->phase = p(5); e->stereo_spread = p(6);
            e->base_cutoff_hz = p(7); e->sweep_hz = p(8); e->resonance = p(9); e->gate_duty = p(10); e->mix = p(11);
            fx = std::move(e);
            break;
        }
        case T::TempoSyncDelay: {
            auto e = std::make_unique<TempoSyncDelay>();
            e->bpm = bpm(0); e->left_beats = p(1); e->right_beats = p(2); e->feedback = p(3); e->damping_hz = p(4);
            e->ping_pong = on(5); e->mix = p(6);
            fx = std::move(e);
            break;
        }
        case T::RoomReverb: {
            auto e = std::make_unique<basic::Reverb>();
            e->room_size = static_cast<float>(p(0)); e->wet = static_cast<float>(p(1)); e->damping = static_cast<float>(p(2));
            fx = std::move(e);
            break;
        }
        case T::SoftLimiter: {
            auto e = std::make_unique<RtSoftLimiter>();
            e->ceiling = static_cast<float>(p(0));
            fx = std::move(e);
            break;
        }
        case T::Count:
            break;
    }

    if (fx) {
        fx->bypass = slot.bypass;
        fx->prepare(safe_sr);
        // Run one full block of quiet noise here, so that whatever an effect allocates on first use happens now and not on
        // the audio thread.
        std::vector<float> l(kMaxFxBlock), r(kMaxFxBlock);
        std::uint32_t noise = 0x9E3779B9u;
        for (std::size_t i = 0; i < kMaxFxBlock; ++i) {
            noise = noise * 1664525u + 1013904223u;
            l[i] = r[i] = static_cast<float>(static_cast<std::int32_t>(noise)) * 1e-11f;
        }
        fx->process(l.data(), r.data(), kMaxFxBlock);
        fx->reset();
    }
    return fx;
}

inline RtFxChain buildPreparedFxChain(const std::vector<melovio::state::FxSlotState>& slots, int sample_rate,
                                      double song_bpm = 120.0) {
    RtFxChain chain;
    chain.effects.reserve(slots.size());
    for (const auto& s : slots) {
        if (!s.bypass) chain.add(buildPreparedFx(s, sample_rate, song_bpm));
    }
    return chain;
}

} // namespace melovio::dsp
