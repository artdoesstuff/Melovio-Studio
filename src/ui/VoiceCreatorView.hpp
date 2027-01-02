#pragma once

#include "../app/Studio.hpp"
#include "../engine/VocalRenderWorker.hpp"
#include <wauvio/melovio/mvc_schema.hpp>

#include <functional>
#include <string>

#include "RetunePanel.hpp"

namespace melovio::ui {

class VoiceCreatorView {
public:
    /// `apply` gives a finished .mvc file to the vocal track that is open.
    VoiceCreatorView(melovio::app::Studio& studio, melovio::engine::VocalRenderWorker& vocal_worker,
                     std::function<void(const std::string&)> apply);

    void render();
    bool inFront() const noexcept { return in_front_; }

    const melovio::format::MvcVoice& currentVoice() const noexcept { return voice_; }
    void createCleanVoice();
    bool loadFromFile(const std::string& path);
    bool convertWvcFromFile(const std::string& wvc_path);
    bool saveMvcToFile(const std::string& path);
    bool exportWvcToFile(const std::string& path);

private:
    void syncBuffersFromVoice();
    void applyToTrack();

    melovio::app::Studio& studio_;
    melovio::engine::VocalRenderWorker& vocal_worker_;
    std::function<void(const std::string&)> apply_;
    melovio::format::MvcVoice voice_;
    RetunePanel retune_;

    char id_buf_[64] = {};
    char name_buf_[128] = {};
    char author_buf_[128] = {};
    char notes_buf_[256] = {};
    char test_lyric_buf_[256] = "さ く ら さ く ら や よ い の そ ら は";
    std::string status_msg_;

    bool open_eula_modal_ = false;
    std::string cached_eula_text_;
    bool in_front_ = false;
};

} // namespace melovio::ui
