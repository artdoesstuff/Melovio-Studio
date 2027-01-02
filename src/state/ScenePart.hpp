#pragma once

// Parts for sound scenes (.wscene): written by controls, and heard together with Wauvio's own.

#include <wauvio/sfx/scenes/scene_words.hpp>

#include <string>
#include <vector>

namespace melovio::state {

/// A part as a file, with only the options that differ from Wauvio's defaults.
std::string scenePartText(const wauvio::sfx::scenes::Part& part);

/// What is lost when controls write the file again: comments, and the versions of "level:2=-40". Empty if nothing is.
std::string scenePartExtras(const std::string& text);

/// A part with one bed and one event, to start from.
wauvio::sfx::scenes::Part newScenePart();

/// The part, together with what `words` say ("rainy night"). `dir` is where its own sounds (.wsfx) are, if it has any.
wauvio::sfx::scenes::Scene sceneWithPart(const wauvio::sfx::scenes::Part& part, const std::string& words, const std::string& dir);

/// The names of sounds that parts can use: those made for scenes first, then the emoji pack.
const std::vector<std::string>& sceneSoundNames();

/// A name that a .wscene file can have: no spaces, and the ending.
std::string scenePartFileName(const std::string& wanted);

} // namespace melovio::state
