#pragma once

// Building 3D scenes with the mouse: reads .msscene and .msobj files as a tree of things, and adds, moves and removes them
// in the text. Whatever else the author wrote stays as it is.

#include "SourceParams.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace melovio::state {

using Vec3 = std::array<float, 3>;

/// Something in a 3D file. `kind` is "scene", "object", "group", "place", "light", "camera3d", "sky", "fog", "material",
/// "emitter", "physics", "spring", "kick", "post", "effect" or "shape"; the name of a shape or an effect is what it is, such
/// as "box" or "bloom". A spring between two bodies is named by both: "a b".
struct SceneItem : SourceBlock {
    std::size_t end = 0u;                           ///< behind its last character
    std::size_t open = std::string::npos;           ///< behind its "{"; npos without one
    int parent = -1;
};

std::vector<SceneItem> readScene(std::string_view text);

/// What the expressions of a scene can read.
struct SceneClock {
    float time = 0.0f, beat = 0.0f, audio = 0.0f, bass = 0.0f, mid = 0.0f, high = 0.0f;
};
/// Computes "sin(time * 2.0) * 0.15". False if there is something in it that only the shader knows.
bool evalSceneExpression(std::string_view text, const SceneClock& clock, float& out);
/// A vector of an item, such as "pos", at this moment. One number counts for all three.
Vec3 sceneVector(const std::string& text, const SceneItem& item, std::string_view field, const Vec3& otherwise, const SceneClock& clock);

/// Where the middle of a place is, with the groups around it.
Vec3 scenePosition(const std::string& text, const std::vector<SceneItem>& items, int index, const SceneClock& clock);
/// Turns a movement in the world into one that can be added to the item's own "pos".
Vec3 sceneDirectionInside(const std::string& text, const std::vector<SceneItem>& items, int index, const Vec3& world, const SceneClock& clock);

/// Turns by "rot": out of an object into what is around it.
Vec3 sceneTurned(const Vec3& p, const Vec3& rot);

/// "1.5" and 2 give "3.5", "sin(time)" and 2 give "sin(time) + 2.0", and that and -2 give "sin(time)" again.
std::string shiftedExpression(std::string_view expression, float by);

/// Adds to a vector of an item, which is written if it isn't there yet. What moves by itself keeps moving.
void shiftSceneVector(std::string& text, const SceneItem& item, std::string_view field, const Vec3& by, float otherwise = 0.0f);
/// Multiplies "scale".
void growSceneItem(std::string& text, const SceneItem& item, const Vec3& by);
/// Writes one setting, such as "color" and "#FF0000".
void setSceneField(std::string& text, const SceneItem& item, std::string_view field, const std::string& value);

struct SceneShape {
    const char* id;
    const char* name;
    const char* group;                              ///< "Shapes", "Ready-made" or "Ground"
    const char* body;                               ///< what stands in its object { }, one statement per line
    float rest = 0.5f;                              ///< the height at which it stands on the ground
};
const std::vector<SceneShape>& sceneShapes();

/// A scene with a sky, a camera and a light, and nothing in it yet.
std::string emptyScene(const std::string& name);

/// These return the index that the new item has in readScene(), or -1.
int addSceneShape(std::string& text, const SceneShape& shape, const Vec3& at);
int addSceneObject(std::string& text, const std::string& file, const std::string& object, const Vec3& at);      ///< imports it if needed
int addSceneLight(std::string& text, bool lamp, const Vec3& at);
/// Particles, ready to use.
struct SceneEmitter {
    const char* id;
    const char* name;
    const char* about;
    const char* settings;                           ///< everything but where it is
    Vec3 rest{};                                    ///< added to where it is put
};
const std::vector<SceneEmitter>& sceneEmitters();
int addSceneEmitter(std::string& text, const SceneEmitter& emitter, const Vec3& at);
/// Puts an effect such as "bloom(threshold: 0.7)" at the end of the post { } of the scene, which is written if it isn't there.
int addSceneEffect(std::string& text, const std::string& effect);

/// Lets a place fall and bounce. It stands still from then on until the physics move it, and the scene gets a floor and gravity
/// if it has none. `shape` is "ball", "box", or "" for what its object looks like. False if it can't be a body.
bool makeSceneBody(std::string& text, int place, const std::string& shape, const SceneClock& clock);
/// Takes this back, with the springs and kicks of the body.
void freeSceneBody(std::string& text, int place);
/// Hangs a body up above where it is, or lets it jump with the beat. Returns the new item or -1.
int addSceneSpring(std::string& text, int place);
int addSceneKick(std::string& text, int place);

int duplicateSceneItem(std::string& text, int index, const Vec3& by);
/// Also removes an object that is not placed anywhere any more, if it was written for this place.
bool removeSceneItem(std::string& text, int index);
void setSceneCamera(std::string& text, const Vec3& pos, const Vec3& target, float fov);

/// The object { } of a place, if it is in this file.
int sceneObjectOf(const std::vector<SceneItem>& items, int place);
/// Counts places from 0, as the 3D view does. -1 for anything else.
int scenePlaceNumber(const std::vector<SceneItem>& items, int index);
int scenePlaceAt(const std::vector<SceneItem>& items, int number);

enum class SceneMotion { Spin, Bob, Pulse, Still };
/// Lets a place turn, float, or grow with the bass. Still writes down how it is at this moment.
void setSceneMotion(std::string& text, int index, SceneMotion motion, const SceneClock& clock);

/// The choices for settings that are words, such as "style". Empty if it isn't one of them.
std::vector<std::string> sceneWords(const SourceBlock& block, const SourceField& field);

} // namespace melovio::state
