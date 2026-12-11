#ifndef MELOVIO_FORMAT_MVC_RESOLVER_HPP
#define MELOVIO_FORMAT_MVC_RESOLVER_HPP
#pragma once

#include "mvc_schema.hpp"

// MSVC <corecrt_math.h> defines `#define SING 2`, colliding with enum PIdx::SING in yune-v3/synth.hpp.
#include <cmath>
#include <math.h>
#ifdef SING
#undef SING
#endif

#include <wauvio/vocal/v3.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace melovio::format {

inline constexpr const char* MVC_EXT = ".mvc";
inline constexpr const char* WVC_EXT = ".wvc";
inline constexpr const char* WVB_EXT = ".wvb";

inline bool hasExtensionCI(const std::string& path, const char* ext_lower) {
    const std::size_t elen = std::char_traits<char>::length(ext_lower);
    if (path.size() < elen) return false;
    std::string ext = path.substr(path.size() - elen);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ext_lower;
}

inline bool isMvcPath(const std::string& path) { return hasExtensionCI(path, MVC_EXT); }
inline bool isWvcPath(const std::string& path) { return hasExtensionCI(path, WVC_EXT); }
inline bool isWvbPath(const std::string& path) { return hasExtensionCI(path, WVB_EXT); }

/// Configures Wauvio's Yune V3 voicebank search directory if an external voicebanks folder exists on disk.
inline void ensureV3VoicebankDir() {
    namespace fs = std::filesystem;
    if (!wauvio::vocal::v3::voicebank_dir_override().empty()) return;
    const fs::path candidates[] = {
        fs::path("wauvio") / "vocal" / "yune-v3" / "voicebanks",
        fs::path("third_party") / "wauvio" / "wauvio" / "vocal" / "yune-v3" / "voicebanks",
        fs::path("voicebanks") / "yune-v3",
        fs::path("..") / "third_party" / "wauvio" / "wauvio" / "vocal" / "yune-v3" / "voicebanks",
        fs::path("voicebanks")
    };
    for (const auto& d : candidates) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) continue;
        for (const auto& entry : fs::directory_iterator(d, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".wvc") {
                wauvio::vocal::v3::set_voicebank_dir(d.string());
                return;
            }
        }
    }
}

/// Discovers available Yune V3 .wvc voicebank IDs on disk.
inline std::vector<std::string> availableV3VoiceIds() {
    ensureV3VoicebankDir();
    auto ids = wauvio::vocal::v3::voice_ids();
    if (ids.empty()) ids.push_back("neutral");
    return ids;
}

inline wauvio::vocal::v3::VoiceProfile findBuiltinVoiceProfile(const std::string& base_id) {
    ensureV3VoicebankDir();
    if (!base_id.empty() && base_id != "neutral") {
        wauvio::vocal::v3::VoiceProfile prof;
        if (wauvio::vocal::v3::make_voice(base_id, prof)) return prof;
    }
    wauvio::vocal::v3::VoiceProfile yune;
    if (base_id != "neutral" && wauvio::vocal::v3::make_voice("yune", yune)) return yune;
    return wauvio::vocal::v3::default_profile();
}

/// Resolves a Yune V4 .wvb voicebank path from an explicit external path or standard search directories.
/// Returns empty string if no .wvb file is found on disk.
inline std::string resolveV4VoicebankPath(const std::string& voice_id,
                                          const std::string& external_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!external_path.empty() && isWvbPath(external_path)) {
        if (fs::is_regular_file(external_path, ec)) return external_path;
    }

    const std::string fname = (voice_id.empty() ? std::string("yune") : voice_id) + ".wvb";
    std::vector<fs::path> candidates;
    if (const char* env_dir = std::getenv("MELOVIO_VOICEBANKS_DIR"); env_dir && env_dir[0] != '\0') {
        candidates.push_back(fs::path(env_dir) / fname);
    }
    candidates.push_back(fs::path("voicebanks") / fname);
    candidates.push_back(fs::path("wauvio") / "vocal" / "yune-v4" / "voicebanks" / fname);
    candidates.push_back(fs::path("third_party") / "wauvio" / "wauvio" / "vocal" / "yune-v4" / "voicebanks" / fname);
    candidates.push_back(fs::path("..") / "voicebanks" / fname);
    candidates.push_back(fs::path("..") / "third_party" / "wauvio" / "wauvio" / "vocal" / "yune-v4" / "voicebanks" / fname);

    for (const auto& p : candidates) {
        ec.clear();
        if (fs::is_regular_file(p, ec)) return p.string();
    }
    return {};
}

/// Creates a clean, scratch-built MvcVoice with zero pre-seeded style overrides or base voice dependency.
inline MvcVoice makeCleanMvc() {
    MvcVoice mvc;
    mvc.schema_version = 1u;
    mvc.id = "new_voice";
    mvc.display_name = "New Voice";
    mvc.author.clear();
    mvc.version = "1.0.0";
    mvc.language = "ja";
    mvc.notes.clear();
    mvc.tags.clear();
    mvc.base_voice_id.clear();
    mvc.embedded_base_wvc.clear();
    mvc.model = MvcModelOverrides{};
    mvc.tune = MvcTuneOverrides{};
    mvc.natural_amount = 0.5f;
    mvc.style_overrides.clear();
    mvc.custom_personas.clear();
    mvc.post = MvcPostDefaults{};
    mvc.post.vocal_fx_preset = "none";
    return mvc;
}

/// Copies a resolved VoiceProfile's model, tune, and style fields into an MvcVoice.
inline void populateMvcFromProfile(MvcVoice& mvc, const wauvio::vocal::v3::VoiceProfile& base) {
    mvc.model = MvcModelOverrides{};
    mvc.model.f4 = base.model.f4;
    mvc.model.f5 = base.model.f5;
    mvc.model.f6 = base.model.f6;
    mvc.model.singer_formant_hz = base.model.singer_formant_hz;
    mvc.model.singer_formant_bw = base.model.singer_formant_bw;
    mvc.model.rd_base = base.model.rd_base;
    mvc.model.aspiration = base.model.aspiration;
    mvc.model.tilt_hz_min = base.model.tilt_hz_min;
    mvc.model.tilt_hz_max = base.model.tilt_hz_max;
    mvc.model.synthetic = base.model.synthetic;
    mvc.model.vib_depth_st = base.model.vib_depth_st;
    mvc.model.vib_rate_hz = base.model.vib_rate_hz;
    mvc.model.vib_delay = base.model.vib_delay;
    mvc.model.vib_fade = base.model.vib_fade;
    mvc.model.range_low = base.model.range_low;
    mvc.model.range_high = base.model.range_high;
    mvc.model.hard_low = base.model.hard_low;
    mvc.model.hard_high = base.model.hard_high;

    mvc.tune.out_scale = base.model.tune.out_scale;
    mvc.tune.asp_gain = base.model.tune.asp_gain;
    mvc.tune.fric_gain = base.model.tune.fric_gain;
    mvc.tune.upper_gain = base.model.tune.upper_gain;
    mvc.tune.sing_gain = base.model.tune.sing_gain;
    mvc.tune.air_gain = base.model.tune.air_gain;
    mvc.tune.pre_gain = base.model.tune.pre_gain;
    mvc.tune.f23_gain = base.model.tune.f23_gain;

    mvc.style_overrides.clear();
    mvc.style_overrides["brightness"] = base.style.brightness;
    mvc.style_overrides["breathiness"] = base.style.breathiness;
    mvc.style_overrides["tension"] = base.style.tension;
    mvc.style_overrides["power"] = base.style.power;
    mvc.style_overrides["resonance"] = base.style.resonance;
    mvc.style_overrides["femininity"] = base.style.femininity;
    mvc.style_overrides["formant_shift"] = base.style.formant_shift;
    mvc.style_overrides["growl"] = base.style.growl;
    mvc.style_overrides["fry"] = base.style.fry;
    mvc.style_overrides["air"] = base.style.air;
    mvc.style_overrides["reg"] = base.style.reg;
}

/// Initializes an MvcVoice derived from a built-in Yune V3 voice.
inline MvcVoice makeMvcFromBase(const std::string& base_id) {
    const auto base = findBuiltinVoiceProfile(base_id);
    MvcVoice mvc;
    mvc.base_voice_id = base.id;
    mvc.id = base.id + "_custom";
    mvc.display_name = base.display + " (Derived)";
    mvc.language = base.language;
    mvc.notes = "Derived from " + base.display;
    mvc.natural_amount = base.natural_amount;
    populateMvcFromProfile(mvc, base);
    return mvc;
}

/// Converts a plain-text Wauvio .wvc voicebank file into a Melovio .mvc voice structure.
inline bool importWvcToMvc(const std::string& wvc_path,
                           MvcVoice& out,
                           std::string* err = nullptr) {
    std::ifstream ifs(wvc_path);
    if (!ifs) {
        if (err) *err = "Cannot open .wvc file: " + wvc_path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string text = oss.str();
    // Normalize CRLF -> LF so Windows-saved .wvc files parse cleanly on all platforms.
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());

    wauvio::vocal::v3::VoiceProfile prof;
    std::string parse_err;
    if (!wauvio::vocal::v3::profile_from_text(text, prof, &parse_err)) {
        if (err) *err = "Invalid .wvc file: " + parse_err;
        return false;
    }

    MvcVoice mvc = makeCleanMvc();
    mvc.id = prof.id.empty()
        ? std::filesystem::path(wvc_path).stem().string()
        : prof.id;
    mvc.display_name = prof.display.empty() ? mvc.id : prof.display;
    mvc.language = prof.language.empty() ? "ja" : prof.language;
    mvc.notes = prof.notes.empty()
        ? ("Converted from " + std::filesystem::path(wvc_path).filename().string())
        : prof.notes;
    mvc.natural_amount = std::clamp(prof.natural_amount, 0.0f, 1.0f);
    mvc.base_voice_id.clear();
    mvc.embedded_base_wvc = text;
    mvc.post.vocal_fx_preset = "natural";
    populateMvcFromProfile(mvc, prof);

    out = std::move(mvc);
    return true;
}

/// Resolves an MvcVoice into a full Yune V3 VoiceProfile ready for Singer::set_profile().
inline wauvio::vocal::v3::VoiceProfile resolveMvcToProfile(const MvcVoice& mvc) {
    using namespace wauvio::vocal::v3;
    VoiceProfile p;
    if (!mvc.embedded_base_wvc.empty()) {
        VoiceProfile parsed;
        if (profile_from_text(mvc.embedded_base_wvc, parsed)) {
            p = std::move(parsed);
        } else {
            p = default_profile();
        }
    } else if (!mvc.base_voice_id.empty()) {
        p = findBuiltinVoiceProfile(mvc.base_voice_id);
    } else {
        // Scratch-built / clean .mvc: neutral baseline with no official voice style overrides.
        p = default_profile();
        p.style = Style{};
        p.personas = PersonaLibrary{};
    }

    p.id = mvc.id;
    p.display = mvc.display_name;
    p.language = mvc.language;
    p.notes = mvc.notes;
    p.natural_amount = std::clamp(mvc.natural_amount, 0.0f, 1.0f);
    p.model.name = mvc.display_name;

    // Apply formant scaling & per-vowel Hz deltas
    for (int v = 0; v < 5; ++v) {
        auto& vt = p.model.vowel[v];
        vt.f1 = std::clamp(vt.f1 * mvc.model.formant_scale * mvc.model.f1_scale +
                               mvc.model.vowel_f1_delta[static_cast<std::size_t>(v)],
                           180.f, 1600.f);
        vt.f2 = std::clamp(vt.f2 * mvc.model.formant_scale * mvc.model.f2_scale +
                               mvc.model.vowel_f2_delta[static_cast<std::size_t>(v)],
                           500.f, 3600.f);
        vt.f3 = std::clamp(vt.f3 * mvc.model.formant_scale * mvc.model.f3_scale +
                               mvc.model.vowel_f3_delta[static_cast<std::size_t>(v)],
                           1500.f, 4800.f);
        vt.b1 = std::clamp(vt.b1 * mvc.model.bw_scale, 20.f, 500.f);
        vt.b2 = std::clamp(vt.b2 * mvc.model.bw_scale, 30.f, 600.f);
        vt.b3 = std::clamp(vt.b3 * mvc.model.bw_scale, 40.f, 800.f);
    }

    p.model.f4 = mvc.model.f4;
    p.model.f5 = mvc.model.f5;
    p.model.f6 = mvc.model.f6;
    p.model.singer_formant_hz = mvc.model.singer_formant_hz;
    p.model.singer_formant_bw = mvc.model.singer_formant_bw;
    p.model.rd_base = mvc.model.rd_base;
    p.model.aspiration = mvc.model.aspiration;
    p.model.tilt_hz_min = mvc.model.tilt_hz_min;
    p.model.tilt_hz_max = mvc.model.tilt_hz_max;
    p.model.synthetic = mvc.model.synthetic;
    p.model.vib_depth_st = mvc.model.vib_depth_st;
    p.model.vib_rate_hz = mvc.model.vib_rate_hz;
    p.model.vib_delay = mvc.model.vib_delay;
    p.model.vib_fade = mvc.model.vib_fade;
    p.model.range_low = mvc.model.range_low;
    p.model.range_high = mvc.model.range_high;
    p.model.hard_low = mvc.model.hard_low;
    p.model.hard_high = mvc.model.hard_high;

    p.model.tune.out_scale = mvc.tune.out_scale;
    p.model.tune.asp_gain = mvc.tune.asp_gain;
    p.model.tune.fric_gain = mvc.tune.fric_gain;
    p.model.tune.upper_gain = mvc.tune.upper_gain;
    p.model.tune.sing_gain = mvc.tune.sing_gain;
    p.model.tune.air_gain = mvc.tune.air_gain;
    p.model.tune.pre_gain = mvc.tune.pre_gain;
    p.model.tune.f23_gain = mvc.tune.f23_gain;

    // Apply sparse Style overrides
    for (const auto& [k, val] : mvc.style_overrides) {
        if (auto field = style_field(k)) {
            p.style.*field = val;
        }
    }

    // Add/override custom personas
    for (const auto& [pname, fields] : mvc.custom_personas) {
        Style ps = p.style;
        for (const auto& [k, val] : fields) {
            if (auto field = style_field(k)) {
                ps.*field = val;
            }
        }
        p.personas.add(pname, ps);
    }

    return p;
}

inline cask::Result<void> saveMvc(const std::filesystem::path& path, const MvcVoice& mvc) {
    return cask::try_save(path, mvc, cask::SaveOptions{true, false});
}

inline cask::Result<MvcVoice> loadMvc(const std::filesystem::path& path) {
    return cask::try_load<MvcVoice>(path);
}

inline bool exportMvcToWvc(const std::filesystem::path& path, const MvcVoice& mvc) {
    const auto profile = resolveMvcToProfile(mvc);
    return wauvio::vocal::v3::save_profile(profile, path.string());
}

/// Converts a .wvc file directly to a .mvc file on disk.
inline bool convertWvcFileToMvcFile(const std::string& wvc_path,
                                    const std::string& mvc_path,
                                    std::string* err = nullptr) {
    MvcVoice mvc;
    if (!importWvcToMvc(wvc_path, mvc, err)) return false;
    auto r = saveMvc(mvc_path, mvc);
    if (!r.ok()) {
        if (err) *err = r.error();
        return false;
    }
    return true;
}

/// Alias matching wauvio::vocal::v3::translate_wvc_to_mvc().
inline bool exportWvcToMvc(const std::filesystem::path& wvc_path,
                           const std::filesystem::path& mvc_out_path,
                           std::string* err = nullptr) {
    return convertWvcFileToMvcFile(wvc_path.string(), mvc_out_path.string(), err);
}

/// Unified loader accepting either Melovio .mvc (Cask binary) or Wauvio .wvc (plain text).
inline bool loadAnyVoicebank(const std::string& path,
                             wauvio::vocal::v3::VoiceProfile& out,
                             std::string* err = nullptr) {
    if (isMvcPath(path)) {
        auto r = loadMvc(path);
        if (!r.ok()) {
            if (err) *err = r.error();
            return false;
        }
        out = resolveMvcToProfile(r.value());
        return true;
    }
    return wauvio::vocal::v3::load_profile(path, out, err);
}

} // namespace melovio::format

#endif // MELOVIO_FORMAT_MVC_RESOLVER_HPP
