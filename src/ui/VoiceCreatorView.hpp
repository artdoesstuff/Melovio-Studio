#pragma once

#include "../engine/EngineBridge.hpp"
#include "../engine/VocalRenderWorker.hpp"
#include "../state/ProjectState.hpp"
#include <melovio/format/mvc_schema.hpp>

#include <string>

namespace melovio::ui {

struct VoiceCreatorActions {
    bool request_save_mvc = false;
    bool request_load_mvc = false;
    bool request_convert_wvc_to_mvc = false;
    bool request_export_wvc = false;
    bool apply_to_active_vocal_track = false;
};

class VoiceCreatorView {
public:
    VoiceCreatorView(melovio::engine::EngineBridge& engine,
                     melovio::engine::VocalRenderWorker& vocal_worker);

    VoiceCreatorActions render();

    const melovio::format::MvcVoice& currentVoice() const noexcept { return voice_; }
    void createCleanVoice();
    bool loadFromFile(const std::string& path);
    bool convertWvcFromFile(const std::string& wvc_path);
    bool saveMvcToFile(const std::string& path);
    bool exportWvcToFile(const std::string& path);

private:
    void syncBuffersFromVoice();

    melovio::engine::EngineBridge& engine_;
    melovio::engine::VocalRenderWorker& vocal_worker_;
    melovio::format::MvcVoice voice_;

    char id_buf_[64] = {};
    char name_buf_[128] = {};
    char author_buf_[128] = {};
    char notes_buf_[256] = {};
    char test_lyric_buf_[256] = "さ く ら さ く ら や よ い の そ ら は";
    std::string status_msg_;

    bool open_eula_modal_ = false;
    std::string cached_eula_text_;
};

} // namespace melovio::ui
