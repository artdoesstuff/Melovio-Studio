#pragma once

#include "../state/FxState.hpp"

#include <wauvio/fx.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace melovio::dsp {

inline double safeParam(float v, double fallback, double lo, double hi) noexcept {
    if (!std::isfinite(v)) return fallback;
    return std::clamp(static_cast<double>(v), lo, hi);
}

inline double safeParamMin(float v, double fallback, double lo) noexcept {
    if (!std::isfinite(v)) return fallback;
    return std::max(lo, static_cast<double>(v));
}

inline double safeParamVal(float v, double fallback) noexcept {
    return std::isfinite(v) ? static_cast<double>(v) : fallback;
}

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

/// Immutable prepared FX chain constructed off-thread and executed lock-free on the audio thread.
struct RtFxChain {
    std::vector<std::unique_ptr<wauvio::fx::Effect>> effects;

    void processInPlace(float* L, float* R, size_t n) noexcept {
        for (auto& fx : effects) {
            if (fx && !fx->bypass) {
                fx->process(L, R, n);
            }
        }
    }
};

inline std::unique_ptr<wauvio::fx::Effect> buildPreparedFx(
    const melovio::state::FxSlotState& slot, int sample_rate) {
    using namespace wauvio::fx;
    using T = melovio::state::FxType;

    const int safe_sr = (sample_rate > 0) ? sample_rate : 48000;
    std::unique_ptr<Effect> fx;
    const auto& p = slot.params;

    switch (slot.type) {
        case T::Utility: {
            auto e = std::make_unique<Utility>();
            e->gain_db = safeParam(p[0], 0.0, -60.0, 24.0);
            e->pan = safeParam(p[1], 0.0, -1.0, 1.0);
            e->mono = (std::isfinite(p[2]) && p[2] > 0.5f);
            e->invert_left = (std::isfinite(p[3]) && p[3] > 0.5f);
            e->invert_right = (std::isfinite(p[4]) && p[4] > 0.5f);
            e->remove_dc = (std::isfinite(p[5]) && p[5] > 0.5f);
            fx = std::move(e);
            break;
        }
        case T::EQ: {
            auto e = std::make_unique<EQ>();
            const double hp = safeParam(p[0], 20.0, 0.0, 1000.0);
            if (hp > 20.0) e->highpass(hp, 12);
            e->low_shelf(120.0, safeParam(p[1], 0.0, -24.0, 24.0), 0.707);
            e->peak(safeParam(p[2], 1000.0, 60.0, 12000.0),
                    safeParam(p[3], 0.0, -24.0, 24.0),
                    safeParam(p[4], 1.0, 0.2, 12.0));
            e->high_shelf(8000.0, safeParam(p[5], 0.0, -24.0, 24.0), 0.707);
            fx = std::move(e);
            break;
        }
        case T::Compressor: {
            auto e = std::make_unique<Compressor>();
            e->threshold_db = safeParam(p[0], -18.0, -60.0, 0.0);
            e->ratio = safeParam(p[1], 4.0, 1.0, 20.0);
            e->attack_ms = safeParam(p[2], 10.0, 0.5, 200.0);
            e->release_ms = safeParam(p[3], 120.0, 10.0, 2000.0);
            e->makeup_db = safeParam(p[4], 0.0, -24.0, 24.0);
            e->mix = safeParam(p[5], 1.0, 0.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::Limiter: {
            auto e = std::make_unique<RtLimiter>();
            e->ceiling_db = safeParam(p[0], -1.0, -12.0, 0.0);
            e->input_gain_db = safeParam(p[1], 0.0, -12.0, 24.0);
            e->release_ms = safeParam(p[2], 80.0, 10.0, 500.0);
            fx = std::move(e);
            break;
        }
        case T::Gate: {
            auto e = std::make_unique<Gate>();
            e->threshold_db = safeParam(p[0], -40.0, -80.0, 0.0);
            e->range_db = safeParam(p[1], -60.0, -96.0, 0.0);
            e->attack_ms = safeParam(p[2], 2.0, 0.5, 100.0);
            e->release_ms = safeParam(p[3], 120.0, 10.0, 2000.0);
            fx = std::move(e);
            break;
        }
        case T::Pump: {
            auto e = std::make_unique<Pump>();
            e->bpm = safeParam(p[0], 120.0, 40.0, 300.0);
            e->depth = safeParam(p[1], 0.7, 0.0, 1.0);
            e->release_ms = safeParam(p[2], 200.0, 20.0, 1000.0);
            e->shape = safeParam(p[3], 1.5, 0.3, 4.0);
            fx = std::move(e);
            break;
        }
        case T::MultibandCompressor: {
            auto e = std::make_unique<MultibandCompressor>();
            e->low_freq = safeParam(p[0], 200.0, 40.0, 600.0);
            e->high_freq = safeParam(p[1], 3000.0, 800.0, 10000.0);
            e->low.threshold_db = safeParam(p[2], -18.0, -60.0, 0.0);
            e->mid.threshold_db = safeParam(p[3], -18.0, -60.0, 0.0);
            e->high.threshold_db = safeParam(p[4], -18.0, -60.0, 0.0);
            e->mix = safeParam(p[5], 1.0, 0.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::Saturator: {
            auto e = std::make_unique<RtSaturator>();
            e->mode = static_cast<int>(safeParam(p[0], 0.0, 0.0, 5.0));
            e->drive_db = safeParam(p[1], 8.0, 0.0, 36.0);
            e->bias = safeParam(p[2], 0.0, -1.0, 1.0);
            e->mix = safeParam(p[3], 0.7, 0.0, 1.0);
            e->output_db = safeParam(p[4], 0.0, -24.0, 12.0);
            fx = std::move(e);
            break;
        }
        case T::Bitcrusher: {
            auto e = std::make_unique<Bitcrusher>();
            e->bits = safeParam(p[0], 8.0, 2.0, 24.0);
            e->downsample = safeParam(p[1], 4.0, 1.0, 32.0);
            e->mix = safeParam(p[2], 1.0, 0.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::Tremolo: {
            auto e = std::make_unique<Tremolo>();
            e->rate_hz = safeParam(p[0], 4.0, 0.1, 20.0);
            e->depth = safeParam(p[1], 0.5, 0.0, 1.0);
            e->stereo_phase_deg = safeParam(p[2], 90.0, 0.0, 360.0);
            fx = std::move(e);
            break;
        }
        case T::AutoPan: {
            auto e = std::make_unique<AutoPan>();
            e->rate_hz = safeParam(p[0], 1.0, 0.05, 10.0);
            e->depth = safeParam(p[1], 0.8, 0.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::StereoChorus: {
            auto e = std::make_unique<StereoChorus>();
            e->rate_hz = safeParam(p[0], 0.8, 0.05, 6.0);
            e->depth_ms = safeParam(p[1], 2.5, 0.1, 10.0);
            e->delay_ms = safeParam(p[2], 12.0, 2.0, 40.0);
            e->spread = safeParam(p[3], 0.8, 0.0, 1.0);
            e->mix = safeParam(p[4], 0.5, 0.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::StereoDelay: {
            auto e = std::make_unique<StereoDelay>();
            e->time_ms = safeParam(p[0], 320.0, 10.0, 2000.0);
            e->feedback = safeParam(p[1], 0.4, 0.0, 0.92);
            e->ping_pong = (std::isfinite(p[2]) && p[2] > 0.5f);
            e->highcut_hz = safeParam(p[3], 6000.0, 500.0, 18000.0);
            e->mix = safeParam(p[4], 0.35, 0.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::StereoImager: {
            auto e = std::make_unique<StereoImager>();
            e->width = safeParam(p[0], 1.0, 0.0, 2.0);
            e->mid_gain_db = safeParam(p[1], 0.0, -24.0, 24.0);
            e->side_gain_db = safeParam(p[2], 0.0, -24.0, 24.0);
            e->mono_below_hz = safeParam(p[3], 120.0, 0.0, 500.0);
            e->balance = safeParam(p[4], 0.0, -1.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::FdnReverb: {
            auto e = std::make_unique<FdnReverb>();
            e->decay_s = safeParam(p[0], 2.2, 0.1, 15.0);
            e->predelay_ms = safeParam(p[1], 18.0, 0.0, 150.0);
            e->size = safeParam(p[2], 1.0, 0.4, 2.5);
            e->damping_hz = safeParam(p[3], 7000.0, 500.0, 18000.0);
            e->lowcut_hz = safeParam(p[4], 120.0, 0.0, 500.0);
            e->mix = safeParam(p[5], 0.3, 0.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::ConvolutionReverb: {
            auto e = std::make_unique<ConvolutionReverb>();
            const int ir_idx = static_cast<int>(safeParam(p[0], 0.0, 0.0, 4.0));
            if (ir_idx == 0) e->set_ir(ir::room());
            else if (ir_idx == 1) e->set_ir(ir::chamber());
            else if (ir_idx == 2) e->set_ir(ir::hall());
            else if (ir_idx == 3) e->set_ir(ir::cathedral());
            else e->set_ir(ir::plate());
            e->predelay_ms = safeParam(p[1], 10.0, 0.0, 150.0);
            e->mix = safeParam(p[2], 0.3, 0.0, 1.0);
            fx = std::move(e);
            break;
        }
        case T::Count:
            break;
    }

    if (fx) {
        fx->bypass = slot.bypass;
        fx->prepare(safe_sr);
        // Warm up with a full 512-sample zero block off-thread so lazy allocations
        // inside EQ, MultibandCompressor, FdnReverb, and ConvolutionReverb (512-sample
        // partitioned FFT block) happen here instead of on the RT audio thread.
        std::array<float, 512u> dummy_l{};
        std::array<float, 512u> dummy_r{};
        fx->process(dummy_l.data(), dummy_r.data(), dummy_l.size());
        fx->reset();
    }
    return fx;
}

inline RtFxChain buildPreparedFxChain(const std::vector<melovio::state::FxSlotState>& slots,
                                      int sample_rate) {
    RtFxChain chain;
    chain.effects.reserve(slots.size());
    for (const auto& s : slots) {
        if (auto fx = buildPreparedFx(s, sample_rate)) {
            chain.effects.push_back(std::move(fx));
        }
    }
    return chain;
}

} // namespace melovio::dsp
