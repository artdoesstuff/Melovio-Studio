#pragma once

#include "../state/ProjectState.hpp"
#include "../state/UndoStack.hpp"

#include <cstdint>
#include <string>

namespace melovio::engine {

/// Imports a Standard MIDI File (.mid) into the project as editable MIDI tracks.
bool importMidiFileToProject(const std::string& path,
                             melovio::state::Project& project,
                             melovio::state::UndoStack& undo_stack,
                             std::string* err = nullptr);

/// Imports the first melodic part of a Standard MIDI File (.mid) directly into a VocalSynth track's notes.
bool importMidiFileToVocalTrack(const std::string& path,
                                melovio::state::Project& project,
                                std::uint64_t vocal_track_id,
                                melovio::state::UndoStack& undo_stack,
                                std::string* err = nullptr);

/// Exports all MIDI and Vocal tracks in the project to a Standard MIDI File (.mid).
bool exportProjectToMidiFile(const melovio::state::Project& project,
                             const std::string& path,
                             std::string* err = nullptr);

} // namespace melovio::engine
