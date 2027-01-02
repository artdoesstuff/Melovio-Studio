#include "VideoExportPanel.hpp"

#include "../engine/OfflineExporter.hpp"
#include "MaslGlState.hpp"
#include "Widgets.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace melovio::ui {

namespace {
using melovio::engine::VideoCodec;
constexpr std::array<const char*, 5> kSizes = {"As the script says", "720p", "1080p", "1440p", "2160p (4K)"};
constexpr std::array<std::uint32_t, 5> kHeights = {0u, 720u, 1080u, 1440u, 2160u};
constexpr std::array<const char*, 5> kRates = {"As the script says", "24", "30", "50", "60"};
constexpr std::array<float, 5> kFps = {0.0f, 24.0f, 30.0f, 50.0f, 60.0f};
constexpr std::array<const char*, 3> kQualities = {"Small file", "Good", "Best"};
constexpr std::array<const char*, 4> kSounds = {"The script's audio, or else the song", "The song", "The script's audio", "None"};

int crfOf(VideoCodec codec, int quality) {
    static constexpr int kCrf[3][3] = {{26, 18, 12}, {28, 21, 15}, {36, 28, 18}};
    const int row = codec == VideoCodec::H265 ? 1 : codec == VideoCodec::Vp9 ? 2 : 0;
    return kCrf[row][std::clamp(quality, 0, 2)];
}
} // namespace

VideoExportPanel::Run::~Run() {
    pipe.cancel();
    if (gl) masl_gl_destroy(gl);
    if (engine) masl_destroy(engine);
}

void VideoExportPanel::open(Script script) {
    if (run_) { studio_.complain("A video is being made already."); return; }
    script_ = std::move(script);
    range_ = 0;
    open_ = true;
}

void VideoExportPanel::dialog() {
    if (open_) { ImGui::OpenPopup("Export video"); open_ = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("Export video", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::PushItemWidth(ImGui::GetFontSize() * 17.0f);
    combo("Format", codec_, melovio::engine::kVideoCodecNames);
    if (static_cast<VideoCodec>(codec_) != VideoCodec::ProRes) combo("Quality", quality_, kQualities);
    combo("Size", size_, kSizes);
    hint("The picture is drawn at the size in the script's canvas line, then scaled.");
    combo("Frames per second", rate_, kRates);

    const auto label = [&](int i) {
        if (i == 0) return std::string("Everything");
        const auto& s = script_.shots[static_cast<std::size_t>(i - 1)];
        char b[64];
        std::snprintf(b, sizeof(b), " (%.1f s)", s.length);
        return s.name + b;
    };
    if (ImGui::BeginCombo("Part", label(range_).c_str())) {
        for (int i = 0; i <= static_cast<int>(script_.shots.size()); ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(label(i).c_str(), i == range_)) range_ = i;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    combo("Sound", sound_, kSounds);
    ImGui::PopItemWidth();
    ImGui::Spacing();
    if (primaryButton("Choose a file...")) {
        ImGui::CloseCurrentPopup();
        const std::string ending = melovio::engine::videoCodecExtension(static_cast<VideoCodec>(codec_));
        studio_.dialogs.save({{"Video", ending.substr(1u)}}, [this](const std::string& p) { begin(p); }, studio_.song_name);
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void VideoExportPanel::begin(const std::string& path) {
    auto run = std::make_shared<Run>();
    run->engine = masl_create(8u * 1024u * 1024u);
    std::vector<const char*> names, sources;
    for (const auto& [name, text] : script_.files) { names.push_back(name.c_str()); sources.push_back(text.c_str()); }
    if (run->engine) masl_set_open_files(run->engine, names.data(), sources.data(), static_cast<std::uint32_t>(names.size()));
    const bool ok = run->engine && (script_.path.empty()
        ? masl_compile(run->engine, script_.text.data(), script_.text.size())
        : masl_compile_with_path(run->engine, script_.text.data(), script_.text.size(), script_.path.c_str()));
    if (!ok) {
        const char* why = run->engine ? masl_get_error(run->engine) : nullptr;
        studio_.complain(std::string("The script has an error, so there is no video: ") + (why ? why : "unknown"));
        return;
    }
    const masl_info_t info = masl_get_info(run->engine);
    auto& cfg = run->cfg;
    cfg.output_mp4 = path;
    cfg.codec = static_cast<VideoCodec>(codec_);
    cfg.crf = crfOf(cfg.codec, quality_);
    cfg.width = std::clamp(info.width > 0u ? info.width : 1280u, 16u, 7680u);
    cfg.height = std::clamp(info.height > 0u ? info.height : 720u, 16u, 4320u);
    cfg.out_height = kHeights[static_cast<std::size_t>(size_)];
    cfg.fps = rate_ > 0 ? kFps[static_cast<std::size_t>(rate_)] : std::clamp(info.fps > 0.0f ? info.fps : 60.0f, 1.0f, 240.0f);
    cfg.metadata = studio_.project.export_metadata;

    float length = std::max(0.1f, info.total_duration_sec);
    if (range_ > 0 && static_cast<std::size_t>(range_) <= script_.shots.size()) {
        const auto& s = script_.shots[static_cast<std::size_t>(range_ - 1)];
        run->start = s.start;
        length = std::max(1.0f / cfg.fps, s.length);
    }
    run->frames = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(std::lround(length * cfg.fps)));
    cfg.duration_sec = static_cast<double>(run->frames) / cfg.fps;

    run->gl = masl_gl_create(cfg.width, cfg.height);
    if (!run->gl) { studio_.complain("There is not enough graphics memory for this video."); return; }
    masl_gl_sync_assets(run->gl, run->engine);
    restoreGlStateAfterMasl();
    run->rgba.resize(static_cast<std::size_t>(cfg.width) * cfg.height * 4u);

    const char* file = masl_get_audio_path(run->engine);
    std::error_code ec;
    const bool has_file = file && file[0] && std::filesystem::exists(std::filesystem::path(reinterpret_cast<const char8_t*>(file)), ec);
    if (has_file && (sound_ == 0 || sound_ == 2)) {
        cfg.audio_path = file;
        cfg.audio_start_sec = -static_cast<double>(run->start + masl_get_audio_offset(run->engine));
    } else if (sound_ == 2) {
        studio_.complain("The script names no audio file that exists, so the video has no sound.");
    }

    run_ = run;
    bool clips = false;
    for (const auto& t : studio_.project.tracks) clips = clips || !t.clips.empty();
    if (!cfg.audio_path.empty() || sound_ >= 2 || !clips) { openPipe(); return; }

    // The song is mixed on a thread of its own, from a copy.
    run->mixing = true;
    const std::string wav = path + ".sound.wav";
    const bool started = studio_.jobs.start("Mixing the song for the video", [this, run, wav, song = studio_.project]() -> melovio::app::Jobs::Then {
        melovio::engine::ExportOptions opts{};
        opts.output_path = wav;
        opts.sample_rate = 48000u;
        opts.bit_depth = 24;
        opts.apply_mastering = song.mastering.enabled;
        opts.master_settings = melovio::engine::masterSettings(song.mastering);
        std::string error;
        const bool mixed = melovio::engine::OfflineExporter::exportSync(song, opts, &run->mix_progress, &error);
        return [this, run, wav, mixed, error] {
            std::error_code ignored;
            if (run_ != run) { std::filesystem::remove(std::filesystem::path(reinterpret_cast<const char8_t*>(wav.c_str())), ignored); return; }
            if (!mixed) { fail(error); return; }
            run->cfg.audio_path = wav;
            run->cfg.delete_audio_on_close = true;
            run->cfg.audio_start_sec = studio_.project.masl.time_offset_sec - run->start;
            run->mixing = false;
            openPipe();
        };
    }, [this, run](const std::string& e) { if (run_ == run) fail(e); });
    if (!started) fail("The last mix is still running. Try again in a moment.");
}

void VideoExportPanel::openPipe() {
    std::string error;
    if (!run_->pipe.open(run_->cfg, error)) { fail(error); return; }
    run_->began = std::chrono::steady_clock::now();
}

void VideoExportPanel::step() {
    if (!run_ || run_->mixing || run_->finishing) return;
    auto& r = *run_;
    std::string error;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(14);
    while (r.frame < r.frames && r.pipe.ready() && std::chrono::steady_clock::now() < until) {
        // The middle of a frame would fall into the next shot at a cut, so its beginning is drawn.
        const void* packet = masl_eval_frame(r.engine, r.start + static_cast<float>(static_cast<double>(r.frame) / r.cfg.fps));
        if (packet) masl_gl_render(r.gl, packet);
        const bool first = r.frame == 0u;
        if (!masl_gl_readback_rgba_pipelined(r.gl, first ? nullptr : r.rgba.data(), true, !first)) error = "The picture could not be read back.";
        else if (!first) r.pipe.writeRgbaFrame(r.rgba.data(), r.rgba.size(), error);
        if (!error.empty()) break;
        ++r.frame;
    }
    if (error.empty() && r.frame >= r.frames) {
        if (masl_gl_readback_rgba_pipelined(r.gl, r.rgba.data(), false, true)) r.pipe.writeRgbaFrame(r.rgba.data(), r.rgba.size(), error);
        else error = "The last picture could not be read back.";
    }
    restoreGlStateAfterMasl();
    if (!error.empty()) { fail(error); return; }
    if (r.frame < r.frames) return;

    // The encoder may still need a while.
    r.finishing = true;
    auto run = run_;
    studio_.jobs.start("Finishing the video", [this, run]() -> melovio::app::Jobs::Then {
        const std::string path = run->cfg.output_mp4;
        std::string why;
        const bool ok = run->pipe.close(why);
        return [this, run, path, ok, why] {
            if (run_ != run) return;
            run_.reset();
            if (ok) studio_.say("Wrote " + fileName(path));
            else studio_.complain("The video could not be made: " + why);
        };
    }, [this](const std::string& e) { fail(e); });
}

void VideoExportPanel::fail(const std::string& why) {
    run_.reset();
    studio_.complain("The video could not be made: " + why);
}

void VideoExportPanel::cancel() {
    if (!run_ || run_->finishing) return;
    run_.reset();
    studio_.say("The video export was cancelled.");
}

void VideoExportPanel::shutdownGl() {
    if (run_ && run_->finishing) while (!studio_.jobs.idle()) { studio_.jobs.poll(); SDL_Delay(10); }
    run_.reset();
}

void VideoExportPanel::render() {
    dialog();
    step();
}

float VideoExportPanel::progress() const noexcept {
    if (!run_) return 0.0f;
    if (run_->mixing) return run_->mix_progress.load(std::memory_order_relaxed);
    return static_cast<float>(run_->frame) / static_cast<float>(std::max<std::uint32_t>(1u, run_->frames));
}

std::string VideoExportPanel::progressText() const {
    if (!run_) return {};
    if (run_->mixing) return "Mixing the song";
    if (run_->finishing) return "Finishing";
    const double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - run_->began).count();
    char b[96];
    if (run_->frame < 10u || spent < 1.0) std::snprintf(b, sizeof(b), "%u of %u frames", run_->frame, run_->frames);
    else {
        const double left = spent / run_->frame * (run_->frames - run_->frame);
        std::snprintf(b, sizeof(b), "%.0f fps, %d:%02d left", run_->frame / spent, static_cast<int>(left) / 60, static_cast<int>(left) % 60);
    }
    return b;
}

} // namespace melovio::ui
