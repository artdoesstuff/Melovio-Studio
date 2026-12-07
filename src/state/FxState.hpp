#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace melovio::state {

enum class FxType : std::uint8_t {
    Utility = 0,
    EQ,
    Compressor,
    Limiter,
    Gate,
    Pump,
    MultibandCompressor,
    Saturator,
    Bitcrusher,
    Tremolo,
    AutoPan,
    StereoChorus,
    StereoDelay,
    StereoImager,
    FdnReverb,
    ConvolutionReverb,
    Count
};

inline const char* fxTypeName(FxType t) noexcept {
    switch (t) {
        case FxType::Utility:             return "Utility";
        case FxType::EQ:                  return "Parametric EQ";
        case FxType::Compressor:          return "Compressor";
        case FxType::Limiter:             return "Limiter";
        case FxType::Gate:                return "Gate";
        case FxType::Pump:                return "Pump (Ducking)";
        case FxType::MultibandCompressor: return "Multiband Comp";
        case FxType::Saturator:           return "Saturator";
        case FxType::Bitcrusher:          return "Bitcrusher";
        case FxType::Tremolo:             return "Tremolo";
        case FxType::AutoPan:             return "AutoPan";
        case FxType::StereoChorus:        return "Stereo Chorus";
        case FxType::StereoDelay:         return "Stereo Delay";
        case FxType::StereoImager:        return "Stereo Imager";
        case FxType::FdnReverb:           return "FDN Reverb";
        case FxType::ConvolutionReverb:   return "Convolution Reverb";
        case FxType::Count:               break;
    }
    return "Utility";
}

/// Serializable insert FX slot parameters (used by Mixer, RT FX builder, and .mvp Cask files).
struct FxSlotState {
    std::uint64_t id = 0;
    FxType type = FxType::Utility;
    bool bypass = false;
    /// Up to 8 normalized/typed parameters interpreted per FxType:
    /// Utility: [gain_db, pan, mono(0/1), invert_l(0/1), invert_r(0/1), remove_dc(0/1)]
    /// EQ: [hp_hz, low_gain_db, mid_freq_hz, mid_gain_db, mid_q, high_gain_db]
    /// Compressor: [thresh_db, ratio, attack_ms, release_ms, makeup_db, mix]
    /// Limiter: [ceiling_db, input_gain_db, release_ms]
    /// Gate: [thresh_db, range_db, attack_ms, release_ms]
    /// Pump: [bpm, depth, release_ms, shape]
    /// MultibandCompressor: [low_hz, high_hz, low_thresh, mid_thresh, high_thresh, mix]
    /// Saturator: [mode(0..5), drive_db, bias, mix, output_db]
    /// Bitcrusher: [bits, downsample, mix]
    /// Tremolo: [rate_hz, depth, stereo_phase_deg]
    /// AutoPan: [rate_hz, depth]
    /// StereoChorus: [rate_hz, depth_ms, delay_ms, spread, mix]
    /// StereoDelay: [time_ms, feedback, ping_pong(0/1), highcut_hz, mix]
    /// StereoImager: [width, mid_db, side_db, mono_below_hz, balance]
    /// FdnReverb: [decay_s, predelay_ms, size, damping_hz, lowcut_hz, mix]
    /// ConvolutionReverb: [ir_preset(0..4: room/chamber/hall/cathedral/plate), predelay_ms, mix]
    std::array<float, 8> params = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    std::string extra_path; ///< Optional WAV IR path for ConvolutionReverb
};

inline FxSlotState makeDefaultFxSlot(FxType type, std::uint64_t id) {
    FxSlotState s;
    s.id = id;
    s.type = type;
    switch (type) {
        case FxType::Utility:             s.params = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::EQ:                  s.params = {40.f, 0.f, 1000.f, 0.f, 1.0f, 0.f, 0.f, 0.f}; break;
        case FxType::Compressor:          s.params = {-18.f, 4.f, 10.f, 100.f, 0.f, 1.f, 0.f, 0.f}; break;
        case FxType::Limiter:             s.params = {-1.f, 0.f, 80.f, 0.f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::Gate:                s.params = {-45.f, -60.f, 2.f, 120.f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::Pump:                s.params = {120.f, 0.7f, 220.f, 1.6f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::MultibandCompressor: s.params = {120.f, 2500.f, -20.f, -20.f, -20.f, 1.f, 0.f, 0.f}; break;
        case FxType::Saturator:           s.params = {0.f, 8.f, 0.f, 0.7f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::Bitcrusher:          s.params = {8.f, 2.f, 0.8f, 0.f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::Tremolo:             s.params = {5.f, 0.5f, 90.f, 0.f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::AutoPan:             s.params = {0.5f, 0.8f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::StereoChorus:        s.params = {0.6f, 2.5f, 14.f, 1.f, 0.45f, 0.f, 0.f, 0.f}; break;
        case FxType::StereoDelay:         s.params = {320.f, 0.38f, 1.f, 6000.f, 0.30f, 0.f, 0.f, 0.f}; break;
        case FxType::StereoImager:        s.params = {1.0f, 0.f, 0.f, 120.f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::FdnReverb:           s.params = {2.2f, 15.f, 1.0f, 6000.f, 80.f, 0.28f, 0.f, 0.f}; break;
        case FxType::ConvolutionReverb:   s.params = {2.f, 10.f, 0.30f, 0.f, 0.f, 0.f, 0.f, 0.f}; break;
        case FxType::Count:               break;
    }
    return s;
}

} // namespace melovio::state
