#pragma once

#include "MaslTimelineModel.hpp"
#include "ProjectState.hpp"

#include <optional>
#include <string>
#include <vector>

namespace melovio::state {

/// Animating a value of a drawing call in its place: `circle(400, ...)` becomes `circle(keyframes(0s: 400, 2s: 900), ...)`.

/// Two keyframes closer together than this are the same one.
inline constexpr float kSameKeySec = 0.012f;

/// The keyframes that stand where `arg` is. Empty when the value is a number, a formula or a name.
std::optional<MaslKeyframeTrack> keyframesOf(const std::string& source, const MaslParsedArg& arg);

/// Index of the keyframe at this moment, or -1.
int keyAt(const MaslKeyframeTrack& track, float time_sec) noexcept;

/// What to write in place of `arg` so that it has `value` at `time_sec`. A value without keyframes becomes animated, with
/// this as its first keyframe.
MaslArgPatch withKey(const std::string& source, const MaslParsedArg& arg, float value, float time_sec);

/// Without the keyframe at this moment. The last one leaves a plain number behind. Empty when there is none.
std::optional<MaslArgPatch> withoutKey(const std::string& source, const MaslParsedArg& arg, float time_sec);

/// Changes a value that is `now` by `delta`, whatever it is made of: a number and a share of the picture stay what they
/// are, keyframes get one at this moment, and a formula gets a number added to it.
MaslArgPatch movedBy(const std::string& source, const MaslParsedArg& arg, float now, float delta, float time_sec,
                     float canvas_w, float canvas_h);

/// A number of a drawing call that can be animated, in the words of the interface.
struct MotionValue {
    std::string label;
    std::string key;                ///< of a named value; empty for one that is known by its place
    std::size_t position = 0u;
    float otherwise = 0.0f;         ///< what it is while the call doesn't name it
};
std::vector<MotionValue> motionValues(const ParsedMaslCall& call);
const MaslParsedArg* find(const ParsedMaslCall& call, const MotionValue& value);

/// "blit" is a "picture", and "rounded_rect" a "rounded rect".
std::string elementName(const std::string& function);

/// "circle Radius" for the keyframes that stand in a drawing call or an effect, else what the track is called already.
std::string trackName(const std::string& source, const MaslKeyframeTrack& track);

/// An effect on the finished picture, and what its settings start with.
struct MaslEffectKind {
    const char* name;               ///< in MASL
    const char* label;
    const char* about;
    const char* code;
    struct Setting { const char* key; const char* label; float low, high, otherwise; };
    std::vector<Setting> settings;
};
const std::vector<MaslEffectKind>& maslEffectKinds();
/// The effects in the post { } of a shot, in order.
std::vector<ParsedMaslCall> shotEffects(const std::string& source, const std::string& shot_name);
bool addEffect(std::string& source, const std::string& shot_name, const std::string& code);
bool removeCall(std::string& source, const ParsedMaslCall& call);

/// Names a picture file in assets { }. Returns the name, which is the old one if the file is there already; empty if there is no shot.
std::string nameAsset(std::string& source, const std::string& path);

/// One line of a song's words.
struct LyricLine {
    std::string text;
    float start_sec = 0.0f;
    float end_sec = 0.0f;
};

/// Puts the syllables of a voice track together, with a new line at every breath.
std::vector<LyricLine> lyricLines(std::vector<VocalNoteData> notes, float pause_sec = 0.45f);

/// Writes the lines as lists at the top of the script, and one text that shows them into the shot. When the lists are there
/// already, only they change, so that how the text looks and where it stands is kept.
MaslInsertResult writeLyrics(std::string& source, const std::vector<LyricLine>& lines, const std::string& active_shot_name = {});

/// Makes the last shot longer or shorter, so that the animation ends with the song. False if the song ends before that shot starts.
bool fitToSong(std::string& source, float song_sec, float last_shot_start_sec);

} // namespace melovio::state
