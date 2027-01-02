#pragma once

#include "../app/Studio.hpp"
#include "../voice/VoicebankTools.hpp"

#include <wauvio/retune/melovio.hpp>

#include <cstdint>
#include <functional>
#include <string>

namespace melovio::ui {

/// Wauvio Retune in the voice creator: voices from a seed, twelve plain sliders, blends, recordings and calibration.
class RetunePanel {
public:
    explicit RetunePanel(melovio::app::Studio& studio) : studio_(studio) {}

    /// Draws the panel. Returns true when `voice` has changed.
    bool render(melovio::format::MvcVoice& voice);

private:
    using Profile = wauvio::vocal::v3::VoiceProfile;

    void follow(const melovio::format::MvcVoice& voice);
    void take(melovio::format::MvcVoice& voice, const Profile& p, bool new_voice);
    void run(const char* what, std::function<Profile(std::string& remark)> work, bool new_voice);

    melovio::app::Studio& studio_;

    std::string known_;                 ///< the voice that base_ and traits_ were read from
    Profile base_;
    wauvio::retune::VoiceTraits traits_;
    wauvio::retune::VoiceTraits target_;
    wauvio::retune::ProfileAudit audit_;

    int archetype_ = 0;
    std::string seed_ = "melovio";
    float variation_ = 0.35f;
    float sibling_ = 0.28f;
    std::uint32_t sibling_count_ = 0u;
    std::string other_;
    float blend_ = 0.5f;
    int blend_part_ = 0;

    // What a job has finished, taken over in the next frame.
    bool ready_ = false;
    bool ready_is_new_ = false;
    Profile result_;
    std::string remark_;
    std::uint64_t edits_ = 0u;          ///< a job's result is dropped when the voice was changed meanwhile
};

} // namespace melovio::ui
