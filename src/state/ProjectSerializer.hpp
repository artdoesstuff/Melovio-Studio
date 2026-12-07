#pragma once

#include "ProjectState.hpp"
#include <melovio/format/mvp_schema.hpp>

#include <string>

namespace melovio::state {

melovio::format::MvpDocument projectToMvp(const Project& project);
bool saveProjectMvp(const Project& project, const std::string& path, std::string* err = nullptr);
bool loadProjectMvp(Project& project, const std::string& path, std::uint32_t sample_rate, std::string* err = nullptr);

} // namespace melovio::state
