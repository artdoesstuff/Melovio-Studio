#include "OfflineExporter.hpp"

#include "MixGraph.hpp"

#include <wauvio/ext.hpp>
#include <wauvio/ext/files/converter.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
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

std::uint32_t readLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

void writeLe32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8u) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 16u) & 0xFFu);
    p[3] = static_cast<std::uint8_t>((v >> 24u) & 0xFFu);
}

void appendSynchsafe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 21u) & 0x7Fu));
    out.push_back(static_cast<std::uint8_t>((v >> 14u) & 0x7Fu));
    out.push_back(static_cast<std::uint8_t>((v >> 7u) & 0x7Fu));
    out.push_back(static_cast<std::uint8_t>(v & 0x7Fu));
}

void appendInfoSubchunk(std::vector<std::uint8_t>& body, const char id[4], const std::string& val) {
    if (val.empty()) return;
    const std::size_t str_len = val.size() + 1u;
    const std::size_t padded = (str_len + 1u) & ~std::size_t(1u);
    const std::size_t off = body.size();
    body.resize(off + 8u + padded, 0u);
    std::memcpy(body.data() + off, id, 4u);
    writeLe32(body.data() + off + 4u, static_cast<std::uint32_t>(str_len));
    std::memcpy(body.data() + off + 8u, val.data(), val.size());
}

void appendUserInfoSubchunks(std::vector<std::uint8_t>& body, const melovio::state::ExportMetadata& m) {
    // Do NOT touch ISFT or ICMT (reserved by Wauvio for origin and WAUVIO_SIG).
    appendInfoSubchunk(body, "INAM", m.title);
    appendInfoSubchunk(body, "IART", m.artist);
    appendInfoSubchunk(body, "IMUS", m.composer);
    appendInfoSubchunk(body, "IPRD", m.album);
    appendInfoSubchunk(body, "IGNR", m.genre);
    appendInfoSubchunk(body, "ICRD", m.year);
    appendInfoSubchunk(body, "ITRK", m.track);
    appendInfoSubchunk(body, "ICOP", m.copyright);
    appendInfoSubchunk(body, "ISBJ", m.comment);
}

std::vector<std::uint8_t> buildId3v24Chunk(const melovio::state::ExportMetadata& m) {
    std::vector<std::uint8_t> frames;
    auto addText = [&](const char id[4], const std::string& val) {
        if (val.empty()) return;
        const std::uint32_t payload_sz = static_cast<std::uint32_t>(1u + val.size());
        frames.insert(frames.end(), id, id + 4);
        appendSynchsafe32(frames, payload_sz);
        frames.push_back(0u);
        frames.push_back(0u);
        frames.push_back(0x03u); // UTF-8
        frames.insert(frames.end(), val.begin(), val.end());
    };
    addText("TIT2", m.title);
    addText("TPE1", m.artist);
    addText("TCOM", m.composer);
    addText("TALB", m.album);
    addText("TPE2", m.album_artist);
    addText("TCON", m.genre);
    addText("TDRC", m.year);
    addText("TRCK", m.track);
    addText("TCOP", m.copyright);
    if (!m.comment.empty()) {
        const std::uint32_t payload_sz = static_cast<std::uint32_t>(5u + m.comment.size());
        static constexpr char kComm[4] = {'C', 'O', 'M', 'M'};
        frames.insert(frames.end(), kComm, kComm + 4);
        appendSynchsafe32(frames, payload_sz);
        frames.push_back(0u);
        frames.push_back(0u);
        frames.push_back(0x03u); // UTF-8
        frames.push_back('e');
        frames.push_back('n');
        frames.push_back('g');
        frames.push_back(0x00u); // empty short description
        frames.insert(frames.end(), m.comment.begin(), m.comment.end());
    }
    if (frames.empty()) return {};

    std::vector<std::uint8_t> tag;
    tag.reserve(10u + frames.size());
    tag.push_back('I');
    tag.push_back('D');
    tag.push_back('3');
    tag.push_back(0x04u); // ID3v2.4
    tag.push_back(0x00u);
    tag.push_back(0x00u);
    appendSynchsafe32(tag, static_cast<std::uint32_t>(frames.size()));
    tag.insert(tag.end(), frames.begin(), frames.end());

    const std::size_t padded = (tag.size() + 1u) & ~std::size_t(1u);
    std::vector<std::uint8_t> chunk(8u + padded, 0u);
    std::memcpy(chunk.data(), "id3 ", 4u);
    writeLe32(chunk.data() + 4u, static_cast<std::uint32_t>(tag.size()));
    std::memcpy(chunk.data() + 8u, tag.data(), tag.size());
    return chunk;
}

} // namespace

bool writeWavMetadata(const std::string& wav_path,
                      const melovio::state::ExportMetadata& meta,
                      std::string* err_out) {
    if (meta.empty()) return true;
    std::ifstream in(wav_path, std::ios::binary);
    if (!in) {
        if (err_out) *err_out = "Cannot open WAV for metadata update: " + wav_path;
        return false;
    }
    std::vector<std::uint8_t> wav((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    if (wav.size() < 12u ||
        std::memcmp(wav.data(), "RIFF", 4u) != 0 ||
        std::memcmp(wav.data() + 8u, "WAVE", 4u) != 0) {
        if (err_out) *err_out = "Invalid RIFF/WAVE header: " + wav_path;
        return false;
    }

    // Check if there is an existing LIST/INFO chunk so we preserve Wauvio's ISFT/ICMT intact.
    std::vector<std::uint8_t> out;
    out.reserve(wav.size() + 512u);
    out.insert(out.end(), wav.begin(), wav.begin() + 12);

    bool merged_list_info = false;
    std::size_t pos = 12u;
    while (pos + 8u <= wav.size()) {
        const std::uint8_t* hdr = wav.data() + pos;
        const std::uint32_t chunk_sz = readLe32(hdr + 4u);
        const std::size_t data_pos = pos + 8u;
        const std::size_t padded_sz = (static_cast<std::size_t>(chunk_sz) + 1u) & ~std::size_t(1u);
        if (data_pos + static_cast<std::size_t>(chunk_sz) > wav.size()) {
            // Copy remaining trailing bytes verbatim and stop.
            out.insert(out.end(), wav.begin() + static_cast<std::ptrdiff_t>(pos), wav.end());
            pos = wav.size();
            break;
        }
        const std::size_t next_pos = std::min(wav.size(), data_pos + padded_sz);

        if (!merged_list_info && std::memcmp(hdr, "LIST", 4u) == 0 && chunk_sz >= 4u &&
            std::memcmp(wav.data() + data_pos, "INFO", 4u) == 0) {
            merged_list_info = true;
            std::vector<std::uint8_t> body(wav.begin() + static_cast<std::ptrdiff_t>(data_pos),
                                           wav.begin() + static_cast<std::ptrdiff_t>(data_pos + chunk_sz));
            if ((body.size() & 1u) != 0u) body.push_back(0u);
            appendUserInfoSubchunks(body, meta);
            const std::size_t info_padded = (body.size() + 1u) & ~std::size_t(1u);
            const std::size_t dst = out.size();
            out.resize(dst + 8u + info_padded, 0u);
            std::memcpy(out.data() + dst, "LIST", 4u);
            writeLe32(out.data() + dst + 4u, static_cast<std::uint32_t>(body.size()));
            std::memcpy(out.data() + dst + 8u, body.data(), body.size());
        } else {
            out.insert(out.end(), wav.begin() + static_cast<std::ptrdiff_t>(pos),
                       wav.begin() + static_cast<std::ptrdiff_t>(next_pos));
        }
        pos = next_pos;
    }

    if ((out.size() & 1u) != 0u) out.push_back(0u);

    if (!merged_list_info) {
        std::vector<std::uint8_t> body = {'I', 'N', 'F', 'O'};
        appendUserInfoSubchunks(body, meta);
        if (body.size() > 4u) {
            const std::size_t info_padded = (body.size() + 1u) & ~std::size_t(1u);
            const std::size_t dst = out.size();
            out.resize(dst + 8u + info_padded, 0u);
            std::memcpy(out.data() + dst, "LIST", 4u);
            writeLe32(out.data() + dst + 4u, static_cast<std::uint32_t>(body.size()));
            std::memcpy(out.data() + dst + 8u, body.data(), body.size());
        }
    }

    const auto id3 = buildId3v24Chunk(meta);
    if (!id3.empty()) out.insert(out.end(), id3.begin(), id3.end());

    writeLe32(out.data() + 4u, static_cast<std::uint32_t>(out.size() - 8u));

    // A full disk must not cost the audio that is already there.
    const std::string next = wav_path + ".tags";
    std::ofstream ofs(next, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (err_out) *err_out = "Cannot write WAV metadata: " + wav_path;
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    ofs.close();
    std::error_code ec;
    if (ofs) std::filesystem::rename(next, wav_path, ec);
    if (!ofs || ec) {
        if (err_out) *err_out = "Failed flushing WAV metadata: " + wav_path;
        std::filesystem::remove(next, ec);
        return false;
    }
    return true;
}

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
            if (!opts.metadata.empty()) {
                auto stem_meta = opts.metadata;
                const std::string& tr_name = project.tracks[track].name;
                stem_meta.title = stem_meta.title.empty() ? tr_name : (stem_meta.title + " - " + tr_name);
                writeWavMetadata(stem_path.string(), stem_meta);
            }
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
            if (!opts.metadata.empty()) {
                std::string meta_err;
                if (!writeWavMetadata(opts.output_path, opts.metadata, &meta_err)) {
                    if (err_out) *err_out = meta_err;
                    return false;
                }
            }
        } else {
            const fs::path tmp_wav = fs::path(opts.output_path).replace_extension(".tmp_export.wav");
            wauvio::render(master_mix, tmp_wav.string(), ro);
            wauvio::files::ConvertOptions co;
            co.format = wauvio::files::Format::Auto;
            co.bit_depth = opts.bit_depth;
            co.overwrite = true;
            co.delete_source = true;
            co.metadata.title = opts.metadata.title;
            co.metadata.artist = opts.metadata.artist;
            co.metadata.album = opts.metadata.album;
            co.metadata.album_artist = opts.metadata.album_artist;
            co.metadata.genre = opts.metadata.genre;
            co.metadata.year = opts.metadata.year;
            co.metadata.track = opts.metadata.track;
            co.metadata.comment = opts.metadata.comment;
            if (!opts.metadata.composer.empty())
                co.metadata.custom.emplace_back("composer", opts.metadata.composer);
            if (!opts.metadata.copyright.empty())
                co.metadata.custom.emplace_back("copyright", opts.metadata.copyright);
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
