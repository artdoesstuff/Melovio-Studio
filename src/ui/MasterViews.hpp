#pragma once

#include "../app/Studio.hpp"
#include "../state/ProjectState.hpp"

#include <wauvio/analyze/harmony.hpp>
#include <wauvio/analyze/metering.hpp>
#include <wauvio/analyze/rhythm.hpp>
#include <wauvio/core/watermark.hpp>
#include <wauvio/fx/mastering/master.hpp>

#include <memory>
#include <string>
#include <vector>

namespace melovio::ui {

/// The right side of the Master tab: the mastering of the project, what the ear and the meter say about audio, and the check
/// for Wauvio's watermark.
class MasterViews {
public:
    explicit MasterViews(melovio::app::Studio& studio) : studio_(studio), project_(studio.project) {}

    void render() {
        renderMastering();
        renderAnalysis();
        renderWatermark();
    }

private:
    struct Analysis {
        std::string name;
        wauvio::analyze::LoudnessMeterReport level;
        wauvio::analyze::TempoEstimate tempo;
        wauvio::analyze::KeyEstimate key;
        std::vector<wauvio::analyze::ChordSegment> chords;
    };

    void renderMastering();
    void renderAnalysis();
    void renderWatermark();
    void analyse(std::string name, std::function<std::shared_ptr<melovio::state::AudioAsset>()> audio);
    void checkMark(const std::string& path);
    void addOriginal(const std::string& path);

    melovio::app::Studio& studio_;
    melovio::state::Project& project_;

    melovio::state::MasterData held_;                   ///< the settings before the slider was touched
    wauvio::fx::MasterReport report_;
    std::string report_name_;                           ///< what report_ is about; "" = nothing yet

    std::shared_ptr<const Analysis> analysis_;

    int search_ = 1;                                    ///< wauvio::watermark::SpeedSearch
    std::vector<wauvio::watermark::KnownMark> known_;
    std::vector<std::string> known_names_;
    std::unique_ptr<wauvio::watermark::VerifyResult> mark_;
    std::string mark_file_;
};

} // namespace melovio::ui
