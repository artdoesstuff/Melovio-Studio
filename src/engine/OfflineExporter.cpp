#include "OfflineExporter.hpp"

#include "../dsp/RtFxChain.hpp"

#include <wauvio/ext.hpp>
#include <wauvio/ext/files/converter.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>

namespace melovio::engine {

OfflineExporter::~OfflineExporter() {
    if (worker_.joinable()) worker_.join();
}

std::string OfflineExporter::statusText() const {
    std::lock_guard<std::mutex> lk(status_mtx_);
    return status_;
}

bool OfflineExporter::startExport(const melovio::state::Project& project, const ExportOptions& opts) {
    if (running_.load(std::memory_order_relaxed)) return false;
    if (worker_.joinable()) worker_.join();

    running_.store(true, std::memory_order_relaxed);
    ok_.store(false, std::memory_order_relaxed);
    progress_.store(0.0f, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(status_mtx_);
        status_ = "Exporting...";
    }

    melovio::state::Project snap = project;
    worker_ = std::thread([this, snap = std::move(snap), opts]() {
        std::string err;
        bool success = false;
        try {
            success = exportSync(snap, opts, &progress_, &err);
        } catch (const std::exception& e) {
            err = e.what();
        } catch (...) {
            err = "Unknown export error";
        }
        ok_.store(success, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lk(status_mtx_);
            status_ = success ? ("Export complete: " + opts.output_path) : ("Export failed: " + err);
        }
        running_.store(false, std::memory_order_relaxed);
    });
    return true;
}

bool OfflineExporter::exportSync(const melovio::state::Project& project,
                                 const ExportOptions& opts,
                                 std::atomic<float>* progress_out,
                                 std::string* err_out) {
    namespace fs = std::filesystem;
    if (opts.output_path.empty()) {
        if (err_out) *err_out = "Output path is empty";
        return false;
    }

    const int sr = static_cast<int>(opts.sample_rate > 0u ? opts.sample_rate : 48000u);
    double max_end_sec = 1.0;
    for (const auto& t : project.tracks) {
        for (const auto& c : t.clips) {
            max_end_sec = std::max(max_end_sec, c.start_sec + c.duration_sec);
        }
    }
    const std::size_t total_frames = static_cast<std::size_t>(std::ceil((max_end_sec + 1.0) * sr));
    wauvio::StereoBuffer master_mix(total_frames, 0.0f);
    // Reuse a single track buffer across all tracks to avoid peak RAM spikes on large projects
    wauvio::StereoBuffer tr_buf(total_frames, 0.0f);

    bool any_solo = false;
    for (const auto& t : project.tracks) if (t.solo) { any_solo = true; break; }

    const std::size_t num_tracks = std::max<std::size_t>(1u, project.tracks.size());
    for (std::size_t ti = 0u; ti < project.tracks.size(); ++ti) {
        const auto& t = project.tracks[ti];
        const bool audible = any_solo ? t.solo : !t.mute;
        if (!audible) continue;

        std::fill(tr_buf.L.begin(), tr_buf.L.end(), 0.0f);
        std::fill(tr_buf.R.begin(), tr_buf.R.end(), 0.0f);

        for (const auto& c : t.clips) {
            auto asset = project.findAsset(c.asset_id);
            if (!asset || asset->numFrames() == 0u) continue;

            // Resample clip on the fly if export SR differs from asset SR
            const std::vector<float>* src_l = &asset->left;
            const std::vector<float>* src_r = (asset->right.size() == asset->left.size()) ? &asset->right : &asset->left;
            std::vector<float> resamp_l;
            std::vector<float> resamp_r;
            const int asset_sr = (asset->sample_rate > 0u) ? static_cast<int>(asset->sample_rate) : sr;
            if (asset_sr != sr) {
                resamp_l = wauvio::fx::resample_linear(asset->left, asset_sr, sr);
                if (asset->right.size() == asset->left.size() && asset->right != asset->left) {
                    resamp_r = wauvio::fx::resample_linear(asset->right, asset_sr, sr);
                    src_r = &resamp_r;
                } else {
                    src_r = &resamp_l;
                }
                src_l = &resamp_l;
            }
            const std::size_t src_frames = src_l->size();

            const std::size_t start_i = static_cast<std::size_t>(std::max(0.0, c.start_sec * sr));
            const std::size_t dur_i = static_cast<std::size_t>(std::max(0.0, c.duration_sec * sr));
            const std::size_t off_i = static_cast<std::size_t>(std::max(0.0, c.source_offset_sec * sr));
            const std::size_t fin_i = static_cast<std::size_t>(std::max(0.0, c.fade_in_sec * sr));
            const std::size_t fout_i = static_cast<std::size_t>(std::max(0.0, c.fade_out_sec * sr));

            for (std::size_t k = 0u; k < dur_i && (start_i + k) < total_frames; ++k) {
                const std::size_t src = off_i + k;
                if (src >= src_frames) break;
                float env = c.gain;
                if (fin_i > 0u && k < fin_i) env *= static_cast<float>(k) / static_cast<float>(fin_i);
                const std::size_t rem = dur_i - k;
                if (fout_i > 0u && rem <= fout_i) env *= static_cast<float>(rem) / static_cast<float>(fout_i);
                tr_buf.L[start_i + k] += (*src_l)[src] * env;
                tr_buf.R[start_i + k] += (*src_r)[src] * env;
            }
        }

        auto chain = melovio::dsp::buildPreparedFxChain(t.fx_chain, sr);
        chain.processInPlace(tr_buf.L.data(), tr_buf.R.data(), total_frames);

        const double pan_norm = (std::clamp(static_cast<double>(t.pan), -1.0, 1.0) + 1.0) * 0.5;
        const float gl = t.gain * static_cast<float>(std::cos(pan_norm * wauvio::PI * 0.5));
        const float gr = t.gain * static_cast<float>(std::sin(pan_norm * wauvio::PI * 0.5));

        for (std::size_t i = 0u; i < total_frames; ++i) {
            tr_buf.L[i] *= gl;
            tr_buf.R[i] *= gr;
            master_mix.L[i] += tr_buf.L[i];
            master_mix.R[i] += tr_buf.R[i];
        }

        if (opts.export_stems) {
            const fs::path base(opts.output_path);
            const fs::path stem_path = base.parent_path() /
                (base.stem().string() + "_stem_" + std::to_string(ti + 1u) + ".wav");
            wauvio::RenderOptions ro;
            ro.sample_rate = sr;
            ro.bit_depth = opts.bit_depth;
            ro.normalize = false;
            wauvio::render(tr_buf, stem_path.string(), ro);
        }

        if (progress_out) {
            progress_out->store(0.75f * static_cast<float>(ti + 1u) / static_cast<float>(num_tracks),
                                std::memory_order_relaxed);
        }
    }

    auto mchain = melovio::dsp::buildPreparedFxChain(project.master_fx_chain, sr);
    mchain.processInPlace(master_mix.L.data(), master_mix.R.data(), total_frames);
    wauvio::apply_gain(master_mix, project.master_gain);

    if (opts.apply_mastering) {
        wauvio::fx::master(master_mix, sr, opts.master_settings);
    }

    try {
        std::string ext = fs::path(opts.output_path).extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        wauvio::RenderOptions ro;
        ro.sample_rate = sr;
        ro.bit_depth = opts.bit_depth;
        ro.normalize = false;
        ro.dither = (opts.bit_depth == 16) ? wauvio::DitherType::Triangular : wauvio::DitherType::None;

        if (ext == ".wav" || ext.empty()) {
            wauvio::render(master_mix, opts.output_path, ro);
        } else {
            const fs::path tmp_wav = fs::path(opts.output_path).replace_extension(".tmp_export.wav");
            wauvio::render(master_mix, tmp_wav.string(), ro);
            wauvio::files::ConvertOptions co;
            co.format = wauvio::files::Format::Auto;
            co.overwrite = true;
            co.delete_source = true;
            wauvio::files::convert(tmp_wav.string(), opts.output_path, co);
        }
        if (progress_out) progress_out->store(1.0f, std::memory_order_relaxed);
        return true;
    } catch (const std::exception& e) {
        if (err_out) *err_out = e.what();
        return false;
    }
}

} // namespace melovio::engine
