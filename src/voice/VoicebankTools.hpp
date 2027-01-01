#pragma once

// Studio's additions to Wauvio's .mvc reader: finding voicebanks on disk, scratch-built voices and .wvc import.

// MSVC <corecrt_math.h> defines `#define SING 2`, colliding with enum PIdx::SING in yune-v3/synth.hpp.
#include <cmath>
#include <math.h>
#ifdef SING
#undef SING
#endif

#include <wauvio/melovio/mvc_resolver.hpp>
#include <wauvio/vocal/v2.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace melovio::format {

inline bool hasExtensionCI(const std::string& path, const char* ext_lower) {
    const std::size_t elen = std::char_traits<char>::length(ext_lower);
    if (path.size() < elen) return false;
    std::string ext = path.substr(path.size() - elen);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ext_lower;
}

inline bool isWvcPath(const std::string& path) { return hasExtensionCI(path, ".wvc"); }
inline bool isWvbPath(const std::string& path) { return hasExtensionCI(path, ".wvb"); }

/// The folder of the program. main() sets it, so voices are also found when Studio is started from another folder.
inline std::filesystem::path& appBaseDir() {
    static std::filesystem::path dir;
    return dir;
}

/// Where the voices of one Yune generation ("yune-v2", "yune-v3", "yune-v4") may be, best place first.
inline std::vector<std::filesystem::path> voicebankDirs(const std::string& generation) {
    namespace fs = std::filesystem;
    std::vector<fs::path> dirs;
    if (const char* env = std::getenv("MELOVIO_VOICEBANKS_DIR"); env && env[0] != '\0') dirs.emplace_back(env);
    std::vector<fs::path> roots{fs::path()};
    if (!appBaseDir().empty()) roots.push_back(appBaseDir());
    for (const auto& root : roots) {
        for (const auto& up : {fs::path(), fs::path("..")}) {
            const fs::path base = root / up;
            dirs.push_back(base / "wauvio" / "vocal" / generation / "voicebanks");
            dirs.push_back(base / "third_party" / "wauvio" / "wauvio" / "vocal" / generation / "voicebanks");
            dirs.push_back(base / "voicebanks" / generation);
            dirs.push_back(base / "voicebanks");
        }
    }
    return dirs;
}

inline std::string firstDirWithVoices(const std::string& generation, const char* ext) {
    namespace fs = std::filesystem;
    for (const auto& d : voicebankDirs(generation)) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) continue;
        for (const auto& entry : fs::directory_iterator(d, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ext) return d.string();
        }
    }
    return {};
}

inline void ensureV3VoicebankDir() {
    static const bool once = [] {   // render threads and the UI both come here
        if (!wauvio::vocal::v3::voicebank_dir_override().empty()) return true;
        if (const auto d = firstDirWithVoices("yune-v3", ".wvc"); !d.empty()) wauvio::vocal::v3::set_voicebank_dir(d);
        return true;
    }();
    (void)once;
}

inline void ensureV2VoicebankDir() {
    static const bool once = [] {   // render threads and the UI both come here
        if (!wauvio::vocal::v2::voicebank_dir_override().empty()) return true;
        if (const auto d = firstDirWithVoices("yune-v2", ".wvc"); !d.empty()) wauvio::vocal::v2::set_voicebank_dir(d);
        return true;
    }();
    (void)once;
}

inline std::vector<std::string> availableV3VoiceIds() {
    ensureV3VoicebankDir();
    auto ids = wauvio::vocal::v3::voice_ids();
    if (ids.empty()) ids.push_back("neutral");
    return ids;
}

inline std::vector<std::string> availableV2VoiceIds() {
    ensureV2VoicebankDir();
    auto ids = wauvio::vocal::v2::voice_ids();
    if (ids.empty()) ids.push_back("neutral");
    return ids;
}

/// The built-in V3 voice called `id`, else Yune, else the neutral voice (when no voicebank is installed).
inline wauvio::vocal::v3::VoiceProfile voiceOrYune(const std::string& id) {
    ensureV3VoicebankDir();
    wauvio::vocal::v3::VoiceProfile prof;
    if (id != "neutral") {
        if (!id.empty() && wauvio::vocal::v3::make_voice(id, prof)) return prof;
        if (wauvio::vocal::v3::make_voice("yune", prof)) return prof;
    }
    return wauvio::vocal::v3::default_profile();
}

inline wauvio::vocal::v2::VoiceProfile v2VoiceOrYune(const std::string& id) {
    ensureV2VoicebankDir();
    wauvio::vocal::v2::VoiceProfile prof;
    if (id != "neutral") {
        if (!id.empty() && wauvio::vocal::v2::make_voice(id, prof)) return prof;
        if (wauvio::vocal::v2::make_voice("yune", prof)) return prof;
    }
    return wauvio::vocal::v2::default_profile();
}

/// The .wvb file of a Yune V4 voice: `external_path` if that is one, else the first one found. Empty if there is none.
inline std::string resolveV4VoicebankPath(const std::string& voice_id, const std::string& external_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!external_path.empty() && isWvbPath(external_path) && fs::is_regular_file(external_path, ec)) return external_path;
    const std::string fname = (voice_id.empty() ? std::string("yune") : voice_id) + ".wvb";
    for (const auto& d : voicebankDirs("yune-v4")) {
        ec.clear();
        if (fs::is_regular_file(d / fname, ec)) return (d / fname).string();
    }
    return {};
}

/// A blank voice: no base voice, no style settings.
inline MvcVoice makeCleanMvc() {
    MvcVoice mvc;
    mvc.schema_version = 1u;
    mvc.id = "new_voice";
    mvc.display_name = "New Voice";
    mvc.version = "1.0.0";
    mvc.language = "ja";
    mvc.natural_amount = 0.5f;
    mvc.post.vocal_fx_preset = "none";

    auto& m = mvc.model;
    m.f4 = 4300.f; m.f5 = 5600.f; m.f6 = 7200.f;
    m.singer_formant_hz = 3100.f; m.singer_formant_bw = 600.f;
    m.rd_base = 0.95f; m.aspiration = 0.020f;
    m.tilt_hz_min = 2600.f; m.tilt_hz_max = 11000.f; m.synthetic = 0.65f;
    m.vib_depth_st = 0.32f; m.vib_rate_hz = 5.7f;
    m.range_low = 55; m.range_high = 81; m.hard_low = 48; m.hard_high = 88;
    auto& t = mvc.tune;
    t.out_scale = 0.65f; t.asp_gain = 3.0f; t.fric_gain = 0.30f; t.upper_gain = 4.4f; t.sing_gain = 2.4f; t.f23_gain = 30.f;
    return mvc;
}

/// Reads a .wvc voice into an .mvc one that holds the whole original, so it works on its own.
inline bool importWvcToMvc(const std::string& wvc_path, MvcVoice& out, std::string* err = nullptr) {
    std::ifstream ifs(wvc_path, std::ios::binary);
    if (!ifs) {
        if (err) *err = "Cannot open .wvc file: " + wvc_path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string text = oss.str();
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());   // files saved on Windows

    wauvio::vocal::v3::VoiceProfile prof;
    std::string parse_err;
    if (!wauvio::vocal::v3::profile_from_text(text, prof, &parse_err)) {
        if (err) *err = "Invalid .wvc file: " + parse_err;
        return false;
    }
    const std::filesystem::path p(wvc_path);
    if (prof.id.empty()) prof.id = p.stem().string();
    if (prof.language.empty()) prof.language = "ja";
    if (prof.notes.empty()) prof.notes = "Converted from " + p.filename().string();
    out = makeMvcFromProfile(prof, true);
    out.embedded_base_wvc = std::move(text);
    out.post.vocal_fx_preset = "natural";
    return true;
}

inline bool convertWvcFileToMvcFile(const std::string& wvc_path, const std::string& mvc_path, std::string* err = nullptr) {
    MvcVoice mvc;
    if (!importWvcToMvc(wvc_path, mvc, err)) return false;
    if (auto r = saveMvc(mvc_path, mvc); !r.ok()) {
        if (err) *err = r.error();
        return false;
    }
    return true;
}

} // namespace melovio::format
