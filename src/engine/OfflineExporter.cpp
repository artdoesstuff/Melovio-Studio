#include "OfflineExporter.hpp"

#include "MixGraph.hpp"

#include <wauvio/ext.hpp>
#include <wauvio/ext/files/converter.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <vector>

namespace melovio::engine {

namespace {

/// What Wauvio writes into its watermark: where the audio of these tracks comes from and who sings in it.
wauvio::StereoBuffer originOf(const melovio::state::Project& project, const std::vector<std::size_t>& tracks) {
    wauvio::StereoBuffer o;
    wauvio::WatermarkMix marks;
    const auto add = [&](const melovio::state::Track& t) {
        for (const auto& c : t.clips) {
            const auto a = project.findAsset(c.asset_id);
            if (!a) continue;
            o.provenance = static_cast<std::uint8_t>(o.provenance | a->provenance);
            o.sub_flags = static_cast<std::uint8_t>(o.sub_flags | a->sub_flags);
            marks.add(a->watermarked);
            wauvio::merge_singers(o.singers, a->singers);
        }
        if (!t.fx_chain.empty() || t.sidechain.enabled || t.vocoder.enabled || project.smart_duck > 0.0f)
            o.sub_flags = static_cast<std::uint8_t>(o.sub_flags | wauvio::SUB_FX);
    };
    for (const std::size_t i : tracks) {
        const auto& t = project.tracks[i];
        add(t);
        if (t.vocoder.enabled)   // its words come from another track, which may be muted
            if (const auto* voice = project.findTrack(t.vocoder.voice_track)) add(*voice);
    }
    o.watermarked = marks.marked();
    return o;
}

void applyOrigin(wauvio::StereoBuffer& audio, const wauvio::StereoBuffer& origin) {
    audio.provenance = origin.provenance;
    audio.sub_flags = origin.sub_flags;
    audio.watermarked = origin.watermarked;
    audio.singers = origin.singers;
}

} // namespace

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

wauvio::fx::MasterSettings masterSettings(const melovio::state::MasterData& m) {
    wauvio::fx::MasterSettings s;
    s.preset = static_cast<wauvio::fx::MasterPreset>(std::clamp(m.preset, 0, 5));
    s.target_lufs = m.target_lufs;
    s.ceiling_dbtp = m.ceiling_dbtp;
    s.glue = m.glue;
    s.saturation = m.saturation;
    s.width = m.width;
    s.tilt_db = m.tilt_db;
    s.bass_mono = m.bass_mono;
    return s;
}

wauvio::StereoBuffer OfflineExporter::mixDown(const melovio::state::Project& project, const ExportOptions& opts,
                                              std::atomic<float>* progress_out) {
    namespace fs = std::filesystem;
    const int sr = static_cast<int>(opts.sample_rate > 0u ? opts.sample_rate : 48000u);
    AssetRateCache rates;
    const auto progress = [&](double p) { if (progress_out) progress_out->store(static_cast<float>(p), std::memory_order_relaxed); };

    // Smart ducking has to hear the whole song before it can start.
    const auto dips = computeDuckDips(project, sr, rates);
    if (dips) progress(0.3);

    auto graph = std::make_unique<MixGraph>(project, sr, rates);
    const auto song = std::max<std::size_t>(static_cast<std::size_t>(graph->endSample()), static_cast<std::size_t>(sr));
    const double tail = std::clamp(graph->tailSeconds(), 1.0, 20.0);
    std::size_t frames = song + static_cast<std::size_t>(tail * sr);
    wauvio::StereoBuffer master_mix(frames, 0.0f);

    std::vector<std::size_t> stems;
    if (opts.export_stems)
        for (std::size_t i = 0u; i < graph->trackCount(); ++i) if (graph->audible(i)) stems.push_back(i);

    // Stems are whole songs in memory, so only a few are collected per pass.
    constexpr std::size_t kStemsPerPass = 8u;
    const std::size_t passes = std::max<std::size_t>(1u, (stems.size() + kStemsPerPass - 1u) / kStemsPerPass);
    for (std::size_t pass = 0u; pass < passes; ++pass) {
        struct Stems final : MixGraph::Listener {
            std::unordered_map<std::size_t, wauvio::StereoBuffer> audio;
            bool mix = true;
            void onTrack(std::size_t track, std::uint64_t pos, const float* l, const float* r, std::size_t n) override {
                const auto it = audio.find(track);
                if (it == audio.end()) return;
                std::copy_n(l, n, it->second.L.data() + pos);
                std::copy_n(r, n, it->second.R.data() + pos);
            }
            bool wantsMix() const override { return mix; }
        } keep;
        keep.mix = (pass == 0u);
        for (std::size_t k = pass * kStemsPerPass; k < std::min(stems.size(), (pass + 1u) * kStemsPerPass); ++k)
            keep.audio.emplace(stems[k], wauvio::StereoBuffer(frames, 0.0f));

        if (pass > 0u) graph = std::make_unique<MixGraph>(project, sr, rates);
        graph->setDips(dips.get());
        graph->syncTo(0u);
        std::vector<float> l(MixGraph::kBlock), r(MixGraph::kBlock);
        for (std::size_t pos = 0u; pos < frames; pos += MixGraph::kBlock) {
            const std::size_t n = std::min(MixGraph::kBlock, frames - pos);
            graph->render(pos, l.data(), r.data(), n, nullptr, 0u, &keep);
            if (pass == 0u) {
                std::copy_n(l.data(), n, master_mix.L.data() + pos);
                std::copy_n(r.data(), n, master_mix.R.data() + pos);
            }
            if (pos % (MixGraph::kBlock * 64u) == 0u)
                progress(0.3 + 0.5 * (static_cast<double>(pass) + static_cast<double>(pos) / static_cast<double>(frames)) / static_cast<double>(passes));
        }

        if (pass == 0u) {
            // The tail ends where nothing is heard any more, a second after the song at the earliest.
            const auto quiet = [&](std::size_t i) { return std::fabs(master_mix.L[i]) < 3e-5f && std::fabs(master_mix.R[i]) < 3e-5f; };
            const std::size_t shortest = song + static_cast<std::size_t>(sr);
            while (frames > shortest && quiet(frames - 1u)) --frames;
            master_mix.resize(frames);
        }
        for (auto& [track, audio] : keep.audio) {
            audio.resize(frames);
            const auto origin = originOf(project, {track});
            applyOrigin(audio, origin);
            const fs::path base(opts.output_path);
            const fs::path stem_path = base.parent_path() / (base.stem().string() + "_stem_" + std::to_string(track + 1u) + ".wav");
            wauvio::RenderOptions ro;
            ro.sample_rate = sr;
            ro.bit_depth = opts.bit_depth;
            ro.normalize = false;
            wauvio::render(audio, stem_path.string(), ro);
        }
    }

    std::vector<std::size_t> heard;
    for (std::size_t i = 0u; i < graph->trackCount(); ++i) if (graph->audible(i)) heard.push_back(i);
    applyOrigin(master_mix, originOf(project, heard));
    if (!project.master_fx_chain.empty()) master_mix.sub_flags = static_cast<std::uint8_t>(master_mix.sub_flags | wauvio::SUB_FX);
    wauvio::apply_gain(master_mix, project.master_gain);

    if (opts.apply_mastering) {
        progress(0.85);
        wauvio::fx::master(master_mix, sr, opts.master_settings);
    }
    return master_mix;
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

    try {
        const int sr = static_cast<int>(opts.sample_rate > 0u ? opts.sample_rate : 48000u);
        const auto master_mix = mixDown(project, opts, progress_out);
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
