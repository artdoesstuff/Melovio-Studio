#include "AudioImporter.hpp"

#include <wauvio/ext/files/converter.hpp>
#include <wauvio/fx/core/fx_io.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>

namespace melovio::engine {

namespace {

std::string lowerExtension(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

bool isFfmpegAvailableCached() {
    static const bool available = wauvio::files::ffmpeg_available();
    return available;
}

} // namespace

ImportResult importAudioFile(const std::string& path, std::uint32_t target_sample_rate) {
    ImportResult res;
    namespace fs = std::filesystem;

    const fs::path src(path);
    std::error_code exist_ec;
    if (!fs::exists(src, exist_ec) || exist_ec) {
        res.error = "File does not exist: " + path;
        return res;
    }

    const int dst_sr = (target_sample_rate > 0u) ? static_cast<int>(target_sample_rate) : 48000;
    std::string wav_path = path;
    fs::path temp_wav;

    const std::string ext = lowerExtension(src);
    if (ext != ".wav") {
        if (!isFfmpegAvailableCached()) {
            res.error = "Cannot decode " + ext + " (FFmpeg not found on PATH; native WAV is supported).";
            return res;
        }
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        temp_wav = fs::temp_directory_path() / ("melovio_import_" + std::to_string(stamp) + ".wav");
        try {
            wauvio::files::ConvertOptions opts;
            opts.format = wauvio::files::Format::Wav;
            opts.sample_rate = dst_sr;
            opts.channels = 2;
            opts.bit_depth = 32;
            opts.overwrite = true;
            wauvio::files::convert(path, temp_wav.string(), opts);
            wav_path = temp_wav.string();
        } catch (const std::exception& e) {
            std::error_code ec;
            fs::remove(temp_wav, ec);
            res.error = std::string("FFmpeg decode failed: ") + e.what();
            return res;
        }
    }

    try {
        wauvio::fx::AudioData data = wauvio::fx::read_wav(wav_path);
        if (!temp_wav.empty()) {
            std::error_code ec;
            fs::remove(temp_wav, ec);
        }

        if (data.channels.empty() || data.frames() == 0u) {
            res.error = "Audio file contains no samples: " + path;
            return res;
        }

        const bool is_mono = (data.channels.size() < 2u);
        std::vector<float> left = std::move(data.channels[0]);
        std::vector<float> right;

        if (data.sample_rate != dst_sr) {
            left = wauvio::fx::resample_linear(left, data.sample_rate, dst_sr);
            if (is_mono) {
                right = left;
            } else {
                right = wauvio::fx::resample_linear(data.channels[1], data.sample_rate, dst_sr);
            }
        } else {
            right = is_mono ? left : std::move(data.channels[1]);
        }

        auto asset = std::make_shared<melovio::state::AudioAsset>();
        asset->source_path = path;
        asset->display_name = src.filename().string();
        asset->sample_rate = static_cast<std::uint32_t>(dst_sr);
        asset->left = std::move(left);
        asset->right = std::move(right);
        asset->provenance = data.provenance;
        asset->watermarked = data.watermarked;
        asset->sub_flags = data.sub_flags;
        asset->singers = data.singers;
        res.asset = std::move(asset);
        return res;
    } catch (const std::exception& e) {
        if (!temp_wav.empty()) {
            std::error_code ec;
            fs::remove(temp_wav, ec);
        }
        res.error = std::string("Audio read error: ") + e.what();
        return res;
    }
}

} // namespace melovio::engine
