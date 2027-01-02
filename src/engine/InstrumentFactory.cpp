#include "InstrumentFactory.hpp"

#include "AudioImporter.hpp"

#include <wauvio/ext/core/builtin_registry.hpp>
#include <wauvio/ext/presets/winst_format.hpp>
#include <wauvio/ext/samples/sampler.hpp>
#include <wauvio/ext/tools/instrument_catalog.hpp>
#include <wauvio/midi.hpp>
#include <wauvio/sf2.hpp>

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <string_view>
#include <unordered_map>

namespace melovio::engine {

namespace {

namespace fs = std::filesystem;
using melovio::state::MidiSource;

/// SoundFonts and recordings are large, so the last few stay in memory until their file changes.
template <typename T>
class FileCache {
public:
    template <typename Load>
    std::shared_ptr<const T> get(const std::string& path, Load&& load) {
        std::error_code ec;
        const auto mtime = fs::last_write_time(path, ec);
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (const auto it = items_.find(path); it != items_.end() && !ec && it->second.mtime == mtime) return it->second.data;
        }
        std::shared_ptr<const T> data = load(path);
        std::lock_guard<std::mutex> lk(mtx_);
        if (items_.size() >= 4u) items_.clear();
        items_[path] = {mtime, data};
        return data;
    }

private:
    struct Item {
        fs::file_time_type mtime{};
        std::shared_ptr<const T> data;
    };
    std::mutex mtx_;
    std::unordered_map<std::string, Item> items_;
};

std::shared_ptr<const wauvio::sf2::SoundFont> soundFont(const std::string& path) {
    static FileCache<wauvio::sf2::SoundFont> cache;
    return cache.get(path, [](const std::string& p) { return std::make_shared<const wauvio::sf2::SoundFont>(p); });
}

std::shared_ptr<const melovio::state::AudioAsset> recording(const std::string& path) {
    static FileCache<melovio::state::AudioAsset> cache;
    return cache.get(path, [](const std::string& p) -> std::shared_ptr<const melovio::state::AudioAsset> {
        auto r = importAudioFile(p, 48000u);
        if (!r.ok()) throw std::runtime_error(r.error);
        return r.asset;
    });
}

} // namespace

std::shared_ptr<wauvio::music::SamplerInstrument> makeSampler(const melovio::state::SamplerData& s) {
    if (s.path.empty()) throw std::runtime_error("The sampler has no recording yet.");
    const auto rec = recording(s.path);
    wauvio::StereoBuffer audio(rec->left.size());
    audio.L = rec->left;
    audio.R = rec->right;
    auto smp = std::make_shared<wauvio::music::SamplerInstrument>(wauvio::music::SamplerInstrument::from_buffer(
        std::move(audio), static_cast<int>(rec->sample_rate), s.root_note, fs::path(s.path).stem().string()));
    if (s.reverse) smp->reverse();
    smp->set_envelope(s.attack, s.decay, s.sustain, s.release);
    if (s.cutoff_hz < 19500.0f) smp->set_filter(s.cutoff_hz, s.resonance);
    if (s.coarse != 0.0f || s.fine != 0.0f) smp->set_tuning(s.coarse, s.fine);
    if (s.loop) {
        const double end = (s.loop_end > s.loop_start) ? s.loop_end : rec->durationSeconds();
        smp->set_loop(s.loop_start, end, wauvio::music::LoopMode::Forward, s.loop_fade);
    }
    if (s.slice_mode == 1) smp->slice_equal(std::clamp(s.slices, 1, 128 - std::clamp(s.slice_base, 0, 127)), s.slice_base, s.pitch_lock);
    if (s.slice_mode == 2) smp->slice_by_onsets(s.slice_base, {}, static_cast<std::size_t>(std::clamp(s.slices, 1, 128)), s.pitch_lock);
    return smp;
}

TrackSound makeTrackSound(const melovio::state::MidiTrackData& midi) {
    TrackSound out;
    const auto missing = [&](const std::string& what) { out.problem = what + ". A piano plays instead."; };
    try {
        switch (midi.source) {
            case MidiSource::Named:
                out.name = midi.instrument_name;
                out.kit = wauvio::instruments::create_kit_by_name(midi.instrument_name);
                if (!out.kit) out.instrument = wauvio::instruments::create_by_name(midi.instrument_name);
                if (!out.kit && !out.instrument) missing("Wauvio has no instrument called " + midi.instrument_name);
                break;
            case MidiSource::SoundFont:
                out.name = fs::path(midi.sf2_path).filename().string();
                if (!fs::exists(midi.sf2_path)) {
                    missing("SoundFont not found: " + midi.sf2_path);
                } else {
                    out.instrument = soundFont(midi.sf2_path)->create_instrument(midi.sf2_bank, 0, midi.sf2_program);
                    if (!out.instrument) missing("The SoundFont has no preset " + std::to_string(midi.sf2_program) + " in bank " + std::to_string(midi.sf2_bank));
                }
                break;
            case MidiSource::PresetFile: {
                wauvio::music::winst::WinstPreset preset;
                std::string err;
                out.name = fs::path(midi.preset_path).filename().string();
                if (wauvio::music::winst::load(midi.preset_path, preset, &err)) {
                    out.instrument = wauvio::music::winst::instantiate(preset);
                    if (!preset.name.empty()) out.name = preset.name;
                }
                if (!out.instrument) missing("Can't load " + midi.preset_path + (err.empty() ? "" : ": " + err));
                break;
            }
            case MidiSource::Sampler:
                out.instrument = makeSampler(midi.sampler);
                out.name = out.instrument->name;
                break;
            case MidiSource::GeneralMidi: {
                const wauvio::midi::InstrumentResolver gm;
                if (midi.percussion) {
                    out.name = "General MIDI drums";
                    out.kit = std::make_shared<wauvio::music::DrumKit>(out.name);
                    for (const auto& n : midi.notes)
                        if (!out.kit->has(n.midi_note)) out.kit->map(n.midi_note, gm.resolve_percussion(9, n.midi_note));
                } else {
                    out.instrument = gm.resolve_melodic(0, std::clamp(midi.gm_program, 0, 127));
                    out.name = out.instrument ? out.instrument->name : "General MIDI";
                }
                break;
            }
        }
    } catch (const std::exception& e) {
        out.instrument.reset();
        out.kit.reset();
        missing(e.what());
    }
    if (out.instrument && !midi.genre.empty()) {
        namespace genre = wauvio::music::genre;
        genre::GenrePresetPtr style;
        try {
            style = genre::wgp::is_wgp_path(midi.genre) ? genre::wgp::load_ptr(midi.genre) : genre::find(midi.genre);
        } catch (const std::exception&) {}
        if (style) genre::style_instrument(*out.instrument, *genre::scaled(style, midi.genre_strength), midi.genre_bass ? genre::Role::Bass : genre::Role::Melodic);
        else out.problem = "Genre not found: " + midi.genre + ". The instrument plays without it.";
    }
    if (!out.instrument && !out.kit) {
        out.instrument = std::make_shared<wauvio::instruments::AcousticGrandPiano>();
        if (out.name.empty()) out.name = "Piano";
    }
    return out;
}

const std::vector<CatalogEntry>& instrumentCatalog() {
#define MELOVIO_ENTRY(family, name, base) {#family, #name, #name, ""},
    static const std::vector<CatalogEntry> all = [] {
        std::vector<CatalogEntry> v = {WAUVIO_CLASS_CATALOG(MELOVIO_ENTRY)};
        std::unordered_map<std::string_view, const char*> tags;
        for (const auto& t : wauvio::instruments::kInstrumentTags) tags[t.name] = t.tags;
        for (auto& e : v)
            if (const auto it = tags.find(e.name); it != tags.end()) e.tags = it->second;
        for (const auto& e : wauvio::instruments::variant_pack::kPack) v.push_back({e.family, e.id, e.name, e.tags});
        return v;
    }();
#undef MELOVIO_ENTRY
    return all;
}

const std::vector<std::string>& gmProgramNames() {
    static const std::vector<std::string> names = [] {
        const wauvio::midi::InstrumentResolver gm;
        std::vector<std::string> v;
        for (int p = 0; p < 128; ++p) {
            const auto inst = gm.resolve_melodic(0, p);
            v.push_back(std::to_string(p + 1) + "  " + (inst ? inst->name : ""));
        }
        return v;
    }();
    return names;
}

std::vector<SoundFontPreset> soundFontPresets(const std::string& path) {
    std::vector<SoundFontPreset> out;
    for (const auto& p : soundFont(path)->list_presets()) out.push_back({p.name, p.bank, p.program});
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return std::pair(a.bank, a.program) < std::pair(b.bank, b.program); });
    return out;
}

bool playsDrums(const melovio::state::MidiTrackData& midi) {
    if (midi.source == MidiSource::GeneralMidi) return midi.percussion;
    if (midi.source == MidiSource::SoundFont) return midi.sf2_bank == 128;
    return midi.source == MidiSource::Named && wauvio::instruments::create_kit_by_name(midi.instrument_name) != nullptr;
}

int midiProgramOf(const melovio::state::MidiTrackData& midi) {
    if (midi.source == MidiSource::GeneralMidi) return std::clamp(midi.gm_program, 0, 127);
    if (midi.source == MidiSource::SoundFont) return std::clamp(midi.sf2_program, 0, 127);
    if (midi.source != MidiSource::Named) return 0;
    auto inst = wauvio::instruments::create_by_name(midi.instrument_name);
    // A variant has a name of its own, such as "Old Music Box", so the instrument that it is made of says more.
    if (const auto* e = wauvio::instruments::registry().find_instrument(midi.instrument_name); e && e->base_type == "Winst") {
        for (const auto& v : wauvio::instruments::variant_pack::kPack) {
            wauvio::music::winst::WinstPreset preset;
            if (e->id != v.id || !wauvio::music::winst::parse(v.text, preset)) continue;
            if (auto made_of = wauvio::instruments::create_by_name(preset.extends_name)) inst = std::move(made_of);
        }
    }
    return wauvio::midi::gm_program_for_instrument(inst ? inst->name : midi.instrument_name);
}

} // namespace melovio::engine
