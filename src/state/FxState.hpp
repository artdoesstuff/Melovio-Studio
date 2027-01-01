#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>

namespace melovio::state {

/// Stored by number in .mvp files: only ever append before Count.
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
    Tape,
    Vinyl,
    ShimmerReverb,
    DeEsser,
    TransientShaper,
    TempoDuck,
    TempoSyncMod,
    TempoSyncDelay,
    RoomReverb,
    SoftLimiter,
    Count
};

inline constexpr std::size_t kFxParams = 16u;

/// One knob of an effect. `label == nullptr` ends the list; `choices` turns the knob into a menu.
struct FxParamInfo {
    const char* label = nullptr;
    float min = 0.0f;
    float max = 1.0f;
    float def = 0.0f;
    const char* const* choices = nullptr;
    int choice_count = 0;
    bool logarithmic = false;
    bool toggle = false;
};

struct FxTypeInfo {
    const char* name = "Utility";
    const char* group = "Level";
    std::array<FxParamInfo, kFxParams> params{};
};

namespace fx_detail {

inline constexpr const char* kSatModes[6] = {"Soft", "Tube", "Tape", "Hard", "Fold", "Asym"};
inline constexpr const char* kIrNames[5] = {"Room", "Chamber", "Hall", "Cathedral", "Plate"};
inline constexpr const char* kSyncModes[5] = {"Tremolo", "Auto pan", "Filter (low pass)", "Filter (band pass)", "Gate"};
inline constexpr const char* kSyncWaves[5] = {"Sine", "Triangle", "Saw up", "Saw down", "Square"};
inline constexpr const char* kRpm[3] = {"33", "45", "78"};

inline FxParamInfo knob(const char* label, float lo, float hi, float def) { return {label, lo, hi, def}; }
inline FxParamInfo hz(const char* label, float lo, float hi, float def) { return {label, lo, hi, def, nullptr, 0, true}; }
inline FxParamInfo onoff(const char* label, bool def) { return {label, 0.f, 1.f, def ? 1.f : 0.f, nullptr, 0, false, true}; }
template <int N>
FxParamInfo menu(const char* label, const char* const (&names)[N], int def) {
    return {label, 0.f, static_cast<float>(N - 1), static_cast<float>(def), names, N};
}
inline FxTypeInfo info(const char* name, const char* group, std::initializer_list<FxParamInfo> ps) {
    FxTypeInfo t;
    t.name = name;
    t.group = group;
    std::size_t i = 0u;
    for (const auto& p : ps) if (i < kFxParams) t.params[i++] = p;
    return t;
}

} // namespace fx_detail

/// Name, group and knobs of every effect. The order of the knobs is the order of FxSlotState::params, which is saved in projects:
/// new knobs go at the end. "Tempo (0 = song)" follows the song's tempo when left at 0.
inline const FxTypeInfo& fxInfo(FxType type) {
    using namespace fx_detail;
    static const std::array<FxTypeInfo, static_cast<std::size_t>(FxType::Count)> table = {{
        info("Utility", "Level", {knob("Gain dB", -24, 24, 0), knob("Pan", -1, 1, 0), onoff("Mono", false),
                                  onoff("Invert left", false), onoff("Invert right", false), onoff("Remove DC", false)}),
        info("Parametric EQ", "Tone", {hz("High pass Hz (20 = off)", 20, 1000, 40), knob("Low dB", -18, 18, 0), hz("Mid Hz", 60, 12000, 1000),
                                       knob("Mid dB", -18, 18, 0), knob("Mid Q", 0.2f, 12, 1), knob("High dB", -18, 18, 0),
                                       hz("Low shelf Hz", 40, 500, 120), hz("High shelf Hz", 2000, 14000, 8000),
                                       hz("Low pass Hz (20000 = off)", 200, 20000, 20000)}),
        info("Compressor", "Level", {knob("Threshold dB", -60, 0, -18), knob("Ratio", 1, 20, 4), knob("Attack ms", 0.5f, 200, 10),
                                     knob("Release ms", 10, 2000, 100), knob("Makeup dB", -6, 24, 0), knob("Mix", 0, 1, 1)}),
        info("Limiter", "Level", {knob("Ceiling dB", -12, 0, -1), knob("Drive dB", 0, 18, 0), knob("Release ms", 10, 500, 80)}),
        info("Gate", "Level", {knob("Threshold dB", -80, 0, -45), knob("Range dB", -96, 0, -60), knob("Attack ms", 0.5f, 100, 2),
                               knob("Release ms", 10, 2000, 120)}),
        info("Pump", "Tempo", {knob("Tempo (0 = song)", 0, 300, 0), knob("Depth", 0, 1, 0.7f), knob("Release ms", 20, 1000, 220),
                               knob("Shape", 0.3f, 4, 1.6f)}),
        info("Multiband Comp", "Level", {hz("Low split Hz", 40, 600, 120), hz("High split Hz", 800, 10000, 2500),
                                         knob("Low threshold", -60, 0, -20), knob("Mid threshold", -60, 0, -20),
                                         knob("High threshold", -60, 0, -20), knob("Mix", 0, 1, 1)}),
        info("Saturator", "Tone", {menu("Mode", kSatModes, 0), knob("Drive dB", 0, 36, 8), knob("Bias", -1, 1, 0), knob("Mix", 0, 1, 0.7f),
                                   knob("Output dB", -24, 12, 0)}),
        info("Bitcrusher", "Tone", {knob("Bits", 2, 16, 8), knob("Downsample", 1, 32, 2), knob("Mix", 0, 1, 0.8f)}),
        info("Tremolo", "Movement", {knob("Rate Hz", 0.1f, 20, 5), knob("Depth", 0, 1, 0.5f), knob("Stereo phase", 0, 360, 90)}),
        info("Auto Pan", "Movement", {knob("Rate Hz", 0.05f, 10, 0.5f), knob("Depth", 0, 1, 0.8f)}),
        info("Stereo Chorus", "Movement", {knob("Rate Hz", 0.05f, 6, 0.6f), knob("Depth ms", 0.1f, 10, 2.5f), knob("Delay ms", 2, 40, 14),
                                           knob("Spread", 0, 1, 1), knob("Mix", 0, 1, 0.45f)}),
        info("Stereo Delay", "Space", {knob("Time ms", 10, 2000, 320), knob("Feedback", 0, 0.92f, 0.38f), onoff("Ping pong", true),
                                       hz("High cut Hz", 500, 18000, 6000), knob("Mix", 0, 1, 0.3f)}),
        info("Stereo Imager", "Space", {knob("Width", 0, 2, 1), knob("Mid dB", -24, 24, 0), knob("Side dB", -24, 24, 0),
                                        knob("Mono below Hz", 0, 500, 120), knob("Balance", -1, 1, 0)}),
        info("Reverb", "Space", {knob("Decay s", 0.1f, 15, 2.2f), knob("Predelay ms", 0, 150, 15), knob("Size", 0.4f, 2.5f, 1),
                                 hz("Damping Hz", 500, 18000, 6000), knob("Low cut Hz", 0, 500, 80), knob("Mix", 0, 1, 0.28f)}),
        info("Convolution Reverb", "Space", {menu("Room", kIrNames, 2), knob("Predelay ms", 0, 150, 10), knob("Mix", 0, 1, 0.3f)}),
        info("Tape", "Character", {knob("Wow cents", 0, 60, 7), knob("Flutter cents", 0, 30, 2.5f), knob("Drive dB", 0, 24, 8),
                                   knob("Bump dB", 0, 6, 1.5f), hz("Tone Hz", 1500, 20000, 11000), knob("Hiss dB", -90, -30, -62),
                                   knob("Dropouts", 0, 1, 0), knob("Mix", 0, 1, 1), knob("Output dB", -18, 12, 0)}),
        info("Vinyl", "Character", {knob("Crackle", 0, 1, 0.4f), knob("Pops", 0, 1, 0.3f), knob("Scratch", 0, 1, 0),
                                    knob("Noise dB", -90, -30, -54), knob("Rumble dB", -90, -30, -60), knob("Warp cents", 0, 40, 4),
                                    knob("Drive dB", 0, 18, 4), hz("Low cut Hz", 10, 400, 40), hz("Tone Hz", 1500, 20000, 9000),
                                    knob("Width", 0, 1, 0.7f), menu("RPM", kRpm, 0), knob("Mix", 0, 1, 1), knob("Output dB", -18, 12, 0)}),
        info("Shimmer Reverb", "Space", {knob("Shimmer", 0, 1, 0.5f), knob("Octaves", -1, 2, 1), knob("Decay s", 0.3f, 20, 5),
                                         knob("Size", 0.4f, 2.5f, 1.5f), knob("Predelay ms", 0, 150, 25), hz("Damping Hz", 500, 18000, 7000),
                                         hz("Tone Hz", 500, 18000, 6500), knob("Low cut Hz", 0, 500, 150), knob("Width", 0, 1, 1),
                                         knob("Mix", 0, 1, 0.35f)}),
        info("De-Esser", "Tone", {knob("Amount dB", 0, 24, 8), hz("Frequency Hz", 2000, 12000, 5000), knob("Threshold dB", -48, 0, -12),
                                  knob("Attack ms", 0.1f, 20, 1), knob("Release ms", 5, 300, 40), onoff("Listen", false)}),
        info("Transient Shaper", "Level", {knob("Attack dB", -18, 18, 6), knob("Sustain dB", -18, 18, 0), knob("Speed ms", 2, 100, 20),
                                           knob("Mix", 0, 1, 1), knob("Output dB", -18, 12, 0)}),
        info("Tempo Duck", "Tempo", {knob("Tempo (0 = song)", 0, 300, 0), knob("Every (beats)", 0.0625f, 4, 1), knob("Offset (beats)", 0, 4, 0),
                                     knob("Depth dB", 0, 48, 14), knob("Attack ms", 0.5f, 100, 4), knob("Hold ms", 0, 300, 15),
                                     knob("Release ms", 5, 1000, 180), knob("Curve", 0.25f, 4, 1.5f), knob("Mix", 0, 1, 1)}),
        info("Tempo Mod", "Tempo", {menu("Mode", kSyncModes, 0), menu("Wave", kSyncWaves, 0), knob("Tempo (0 = song)", 0, 300, 0),
                                    knob("Every (beats)", 0.0625f, 8, 0.5f), knob("Depth", 0, 1, 0.65f), knob("Phase", 0, 1, 0),
                                    knob("Stereo spread", 0, 0.5f, 0), hz("Cutoff Hz", 40, 12000, 600), hz("Sweep Hz", 50, 12000, 2400),
                                    knob("Resonance", 0.3f, 12, 2), knob("Gate length", 0.05f, 0.95f, 0.5f), knob("Mix", 0, 1, 1)}),
        info("Tempo Delay", "Tempo", {knob("Tempo (0 = song)", 0, 300, 0), knob("Left (beats)", 0.0625f, 4, 0.75f),
                                      knob("Right (beats)", 0.0625f, 4, 0.5f), knob("Feedback", 0, 0.92f, 0.38f),
                                      hz("Damping Hz", 500, 18000, 5500), onoff("Ping pong", true), knob("Mix", 0, 1, 0.28f)}),
        info("Room", "Space", {knob("Size", 0, 0.98f, 0.5f), knob("Mix", 0, 1, 0.2f), knob("Damping", 0, 1, 0.5f)}),
        info("Soft Limiter", "Level", {knob("Ceiling", 0.05f, 1, 0.92f)}),
    }};
    const auto i = static_cast<std::size_t>(type);
    return table[i < table.size() ? i : 0u];
}

inline const char* fxTypeName(FxType t) { return fxInfo(t).name; }

/// Serializable insert FX slot (used by Mixer, RT FX builder, and .mvp files). `params` follow fxInfo(type).params.
struct FxSlotState {
    std::uint64_t id = 0;
    FxType type = FxType::Utility;
    bool bypass = false;
    std::array<float, kFxParams> params{};
    std::string extra_path; ///< WAV file with an impulse response for ConvolutionReverb, instead of a built-in room
};

inline FxSlotState makeDefaultFxSlot(FxType type, std::uint64_t id) {
    FxSlotState s;
    s.id = id;
    s.type = type;
    const auto& info = fxInfo(type);
    for (std::size_t i = 0u; i < kFxParams; ++i) s.params[i] = info.params[i].label ? info.params[i].def : 0.0f;
    return s;
}

} // namespace melovio::state
