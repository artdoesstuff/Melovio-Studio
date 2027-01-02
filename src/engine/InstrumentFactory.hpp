#pragma once

#include "../state/ProjectState.hpp"

#include <wauvio/ext.hpp>

#include <memory>
#include <string>
#include <vector>

namespace melovio::engine {

/// What a MIDI track plays with: an instrument or a drum kit.
struct TrackSound {
    wauvio::music::InstrumentPtr instrument;
    std::shared_ptr<wauvio::music::DrumKit> kit;
    std::string name;
    std::string problem;   ///< why another sound plays than the one that was asked for; empty = all is well
};

/// Always returns something that plays, so that a project from another computer keeps every note.
TrackSound makeTrackSound(const melovio::state::MidiTrackData& midi);

/// The sampler of a track, as an instrument. Throws when the recording can't be read.
std::shared_ptr<wauvio::music::SamplerInstrument> makeSampler(const melovio::state::SamplerData& s);

struct CatalogEntry {
    const char* family;
    const char* name;           ///< one word, as scores write it: "TenorSaxophone", "smoky_tenor_sax"
    const char* title;          ///< as the screens show it and projects keep it. Wauvio finds both
    const char* tags;           ///< words to find it by: "wind, warm, jazz"
};
/// Every instrument and drum kit of Wauvio, and the variants of them that it makes from .winst texts.
const std::vector<CatalogEntry>& instrumentCatalog();

/// Wauvio's instruments for the 128 General MIDI programs.
const std::vector<std::string>& gmProgramNames();

/// The names of the presets in a SoundFont, for a menu. Throws when the file can't be read.
struct SoundFontPreset {
    std::string name;
    int bank = 0;
    int program = 0;
};
std::vector<SoundFontPreset> soundFontPresets(const std::string& path);

/// The General MIDI program that comes closest to a track's sound, for .mid files.
int midiProgramOf(const melovio::state::MidiTrackData& midi);
bool playsDrums(const melovio::state::MidiTrackData& midi);

} // namespace melovio::engine
