#pragma once

#include "../engine/OfflineExporter.hpp"
#include "../state/ProjectState.hpp"

#include <wauvio/fx/mastering/master.hpp>

#include <string>

namespace melovio::ui {

struct ExportModalActions {
    bool request_browse_output = false;
};

class ExportModal {
public:
    ExportModal(melovio::state::Project& project,
                melovio::engine::OfflineExporter& exporter);

    void open(const wauvio::fx::MasterSettings& master_settings);
    void setOutputPath(const std::string& path);
    ExportModalActions render();

private:
    melovio::state::Project& project_;
    melovio::engine::OfflineExporter& exporter_;
    bool should_open_ = false;
    char path_buf_[512] = "melovio_mixdown.wav";
    int bit_depth_idx_ = 1; // 0=16, 1=24, 2=32f
    bool export_stems_ = false;
    bool apply_master_ = false;
    wauvio::fx::MasterSettings master_settings_{};
};

} // namespace melovio::ui
