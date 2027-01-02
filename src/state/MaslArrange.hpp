#pragma once

// Arranging what a .masl script draws: several elements at once, groups, and the order in which they are drawn.
// A "unit" is a draw call or a group { } with everything in it, named by the line (from 1) on which it starts.

#include "MaslSourcePatcher.hpp"
#include "MaslTimelineModel.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace melovio::state {

struct MaslUnit {
    bool valid = false;
    bool group = false;
    int line = 0;
    int last_line = 0;
    std::size_t begin = 0u, end = 0u;       ///< whole lines, with the last line end
    std::string name;                       ///< of a group: what the comment behind its "{" says; else the function
    bool alone = false;                     ///< nothing else is on its lines, so it can be taken somewhere else
};
MaslUnit maslUnitAt(const std::string& source, int line);

struct MaslGroup {
    MaslUnit unit;
    int parent = 0;                         ///< the line of the group around it, or 0
    std::size_t open = 0u, close = 0u;      ///< behind "{", and at "}"
    std::size_t head_end = 0u;              ///< behind the name and the four statements below
    std::size_t head = 0u;                  ///< where these begin
    /// Groups made here turn and grow around a point: translate(x, y) rotate(turn) scale(size) translate(-px, -py).
    bool plain = false;                     ///< it has these four and nothing else of that kind in front of its contents
    float x = 0.0f, y = 0.0f, turn = 0.0f, size = 1.0f, px = 0.0f, py = 0.0f;
};
std::vector<MaslGroup> findMaslGroups(const std::string& source);
/// The line of the outermost (or innermost) group around `line`, or 0.
int maslGroupAround(const std::vector<MaslGroup>& groups, int line, bool outermost);

/// Puts units in one group, where the last of them is. `px`, `py` is the middle of them. Returns the group's line or 0.
int groupMaslUnits(std::string& source, std::vector<int> lines, float px, float py, const std::string& name);
/// Takes a group apart. Elements keep their looks; returns their new lines.
std::vector<int> ungroupMasl(std::string& source, int line);
/// Writes the place, turn and size of a plain group.
bool setMaslGroup(std::string& source, int line, float x, float y, float turn, float size);
bool renameMaslGroup(std::string& source, int line, const std::string& name);

/// Moves units right behind (drawn later, so in front of) or ahead of `target`. Returns their new lines; empty if it can't be done.
std::vector<int> reorderMaslUnits(std::string& source, std::vector<int> lines, int target, bool in_front);
std::vector<int> duplicateMaslUnits(std::string& source, std::vector<int> lines);
bool deleteMaslUnits(std::string& source, std::vector<int> lines);

/// Moves units by pixels, as they count inside of the groups around them. Computed positions keep what they compute.
/// False if nothing could move.
struct MaslShift {
    int line = 0;
    float dx = 0.0f, dy = 0.0f;
};
bool shiftMaslUnits(std::string& source, const std::vector<MaslShift>& shifts, float canvas_w, float canvas_h, float snap = 0.0f);
/// The same at a moment of the shot: where a position has keyframes, it gets one there.
bool shiftMaslUnitsAt(std::string& source, const std::vector<MaslShift>& shifts, float canvas_w, float canvas_h, float time_sec, float snap = 0.0f);

/// Sets "fill", "stroke" or "color" of every unit that has it, also inside of groups. Returns how many.
int recolorMaslUnits(std::string& source, const std::vector<int>& lines, const std::string& key, const std::string& value);

/// What the screens ask about a script at every frame. Scripts have thousands of lines, so it is worked out once per text and
/// kept: `of` only compares while nothing changes. What it returns is good until `of` is called with another text.
class MaslIndex {
public:
    MaslIndex();
    ~MaslIndex();
    MaslIndex& of(const std::string& source);

    const std::string& source() const;
    const MaslUnit& unit(int line);
    const ParsedMaslCall& call(int line);
    const std::vector<MaslGroup>& groups();
    const std::vector<MaslShotBlock>& shots();
    const std::vector<MaslKeyframeTrack>& tracks();     ///< with names that say what moves
    const std::vector<MaslBezierCall>& beziers();

private:
    struct Found;
    std::unique_ptr<Found> found_;
};

/// Where a line of `before` is in `now`, when one place in the text was changed.
int followLine(const std::string& before, const std::string& now, int line);

} // namespace melovio::state
