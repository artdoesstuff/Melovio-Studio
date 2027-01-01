#pragma once

#include "../app/Studio.hpp"
#include "../engine/OfflineExporter.hpp"

#include <string>

namespace melovio::ui {

class ExportModal {
public:
    ExportModal(melovio::app::Studio& studio, melovio::engine::OfflineExporter& exporter) : studio_(studio), exporter_(exporter) {}

    void open() { should_open_ = true; }
    void render();

private:
    melovio::app::Studio& studio_;
    melovio::engine::OfflineExporter& exporter_;
    bool should_open_ = false;
    std::string path_;
    int bit_depth_idx_ = 1; // 0=16, 1=24, 2=32f
    bool export_stems_ = false;
};

} // namespace melovio::ui
