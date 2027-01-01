#pragma once

#include "../app/Studio.hpp"

#include <cstdint>
#include <functional>

namespace melovio::ui {

class MixerView {
public:
    explicit MixerView(melovio::app::Studio& studio) : studio_(studio), project_(studio.project), engine_(studio.engine) {}

    void renderMixer();
    void renderFxRack();
    /// Smart ducking, sidechain and vocoder: what tracks do to each other.
    void renderRouting();

private:
    using MixState = melovio::state::MixState;

    bool drawPanKnob(const char* id, float* pan_val);
    void change(std::uint64_t track_id, const char* what, const std::function<void(MixState&)>& edit);
    template <typename T>
    void live(std::uint64_t track_id, const char* what, bool changed, T& value, T now);
    template <typename T, typename Draw>
    void knob(std::uint64_t track_id, const char* what, T& value, Draw&& draw);
    void trackMenu(const char* label, std::uint64_t self, std::uint64_t value, const std::function<void(std::uint64_t)>& pick);

    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;
    MixState held_;                     ///< the mix before the control that is being held
    bool inspecting_master_ = false;
};

} // namespace melovio::ui
