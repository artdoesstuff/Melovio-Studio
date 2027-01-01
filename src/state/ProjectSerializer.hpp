#pragma once

#include "ProjectFormat.hpp"
#include "ProjectState.hpp"

#include <string>
#include <vector>

namespace melovio::state {

melovio::project::Document projectToDocument(const Project& project);
bool saveProjectMvp(const Project& project, const std::string& path, std::string* err = nullptr);

/// Opens Studio's own projects (also those of Studio 1.0) and .mvp files written by Wauvio.
/// `converted` tells whether the file is one of those, which saving under the same name would replace with today's format.
bool loadProjectMvp(Project& project, const std::string& path, std::uint32_t sample_rate, std::string* err = nullptr,
                    bool* converted = nullptr);

/// The project as a .mvp that Wauvio itself can render. `left_out` lists what Wauvio's format has no place for. Tracks it
/// can't play itself (samplers, .winst and General MIDI sounds, voices other than Yune V3) go in as finished audio.
melovio::format::MvpDocument projectToWauvio(const Project& project, std::vector<std::string>* left_out = nullptr);
bool exportWauvioMvp(const Project& project, const std::string& path, std::vector<std::string>* left_out = nullptr,
                     std::string* err = nullptr);

} // namespace melovio::state
