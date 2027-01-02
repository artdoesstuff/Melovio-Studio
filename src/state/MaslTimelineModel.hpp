#pragma once

#include "MaslSourcePatcher.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace melovio::state {

struct MaslShotBlock {
    std::string name;
    float start_sec = 0.0f;
    float duration_sec = 0.0f;
    int start_line = 0;
    std::size_t block_start = 0u; ///< Start of line containing `shot`
    std::size_t block_end = 0u;   ///< Offset right after closing `}`
    std::size_t dur_start = 0u;   ///< Start of duration token inside `(...)`
    std::size_t dur_end = 0u;     ///< End of duration token (including its unit)
    float unit_sec = 1.0f;        ///< What one of the written numbers is worth: 1 for seconds, more for beats and bars
    std::string unit = "s";       ///< "s", "b" (beats) or "bars"
    bool anchored = false;        ///< `at 16b`: begins at a fixed time
    std::size_t at_start = 0u;    ///< The time after `at`, when anchored
    std::size_t at_end = 0u;
    float transition_sec = 0.0f;  ///< How long it changes into the next shot; 0 = a cut
    float pad_sec = 0.0f;         ///< `pad: true` adds the transition to the length that is written
    std::string transition;       ///< "crossfade", "wipe"... Empty for a cut
    std::size_t trans_start = 0u; ///< The words from `transition` to its `)`, or an empty place behind the length
    std::size_t trans_end = 0u;
};

struct MaslKeyframeStop {
    float time_sec = 0.0f;
    float value = 0.0f;
    std::string ease = "linear";
    float unit_sec = 1.0f;      ///< As in MaslShotBlock: a stop that was written in beats is written back in beats
    std::string unit = "s";
};

struct MaslKeyframeTrack {
    std::string label;
    int line = 0;
    int shot_index = -1;
    std::size_t call_start = 0u;
    std::size_t call_end = 0u; ///< Offset right after closing `)`
    std::vector<MaslKeyframeStop> stops;
};

struct MaslBezierCall {
    std::string label;
    int line = 0;
    std::size_t call_start = 0u;
    std::size_t call_end = 0u; ///< Offset right after closing `)`
    std::string t_expr;
    float x1 = 0.25f;
    float y1 = 0.1f;
    float x2 = 0.25f;
    float y2 = 1.0f;
};

/// Where a message of the MASL compiler points to. `file` is empty for the script itself; `line` is 0 when it names none.
struct MaslErrorPlace {
    std::string file;
    int line = 0;
};
MaslErrorPlace parseMaslErrorPlace(const std::string& message);

/// Returns all 17 exact MASL 1.0 easing curve names.
const std::vector<const char*>& maslEaseNames();

/// The numbers of "bezier(x1, y1, x2, y2)". False if the easing is another one.
bool parseMaslEaseCurve(std::string_view ease, float (&xy)[4]) noexcept;
std::string formatMaslEaseCurve(float x1, float y1, float x2, float y2);

/// Evaluates a MASL easing, by name or as "bezier(...)", for normalized u in [0, 1].
float evalMaslEase(float u, std::string_view ease_name) noexcept;

/// Evaluates a cubic Bezier curve matching MASL VM's `cubic_bezier(t, x1, y1, x2, y2)`.
float evalCubicBezierCurve(float t, float x1, float y1, float x2, float y2) noexcept;

/// Evaluates a parsed `keyframes(...)` track at shot-local `local_time`.
float evalMaslKeyframeTrack(const MaslKeyframeTrack& track, float local_time) noexcept;

/// Parses top-level `shot "<name>" (<dur>[s]) { ... }` blocks.
std::vector<MaslShotBlock> parseMaslShots(const std::string& source);

/// How this shot changes into the next one: "crossfade", "dip", "wipe" or "slide". Empty = a cut.
/// A change that is there already keeps its length and its options.
bool setMaslShotTransition(std::string& source, std::size_t shot_index, const std::string& kind, float length_sec = 0.5f);

/// Updates a shot's duration in place (clamped to [0.25, 3600] seconds).
bool patchMaslShotDuration(std::string& source, std::size_t shot_index, float new_duration_sec);

/// Swaps two top-level shot blocks safely without offset drift.
bool swapMaslShots(std::string& source, std::size_t index_a, std::size_t index_b);

/// Appends a new shot block to the end of the MASL script.
bool appendMaslShot(std::string& source, const std::string& name, float duration_sec);

/// Clones the given shot right after itself with `<name>_copy` title.
bool duplicateMaslShot(std::string& source, std::size_t shot_index);

/// Deletes a shot block (refuses when only 1 shot remains).
bool deleteMaslShot(std::string& source, std::size_t shot_index);

/// Parses all `keyframes(...)` calls whose times and values are all numbers.
std::vector<MaslKeyframeTrack> parseMaslKeyframeTracks(const std::string& source);

/// Formats a `keyframes(...)` call sorted by time (clamped to 255 stops, no ease on stop 0).
std::string formatMaslKeyframesCall(std::vector<MaslKeyframeStop> stops);

/// Replaces a parsed `keyframes(...)` call in source with updated stops.
bool patchMaslKeyframeTrack(std::string& source,
                            const MaslKeyframeTrack& track,
                            std::vector<MaslKeyframeStop> new_stops);

/// Inserts a starter `let <var_name> = keyframes(...)` near the top of the active shot.
MaslInsertResult insertStarterKeyframeTrack(std::string& source,
                                            const std::string& var_name,
                                            const std::string& active_shot_name = {});

/// Parses all `cubic_bezier(t, x1, y1, x2, y2)` calls with numeric control points.
std::vector<MaslBezierCall> parseMaslBezierCalls(const std::string& source);

/// Replaces control points of a `cubic_bezier(...)` call while preserving its `t_expr`.
bool patchMaslBezierCall(std::string& source,
                         const MaslBezierCall& call,
                         float x1,
                         float y1,
                         float x2,
                         float y2);

/// Inserts a starter `let <var_name> = cubic_bezier(...)` near the top of the active shot.
MaslInsertResult insertStarterBezier(std::string& source,
                                     const std::string& var_name,
                                     const std::string& active_shot_name = {});

} // namespace melovio::state
