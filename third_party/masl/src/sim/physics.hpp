#pragma once

// Simple physics for 2D and 3D: balls, boxes, floors and walls, springs and kicks.
//
// The state after step n depends on the description alone, never on how the clock got there. Playing, jumping around and
// exporting therefore show the same picture. In 2D everything stays at z = 0 and turns around z only.

#include <cstdint>
#include <memory>
#include <vector>

namespace masl {

struct Vec3f {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
inline Vec3f operator+(Vec3f a, Vec3f b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3f operator-(Vec3f a, Vec3f b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3f operator*(Vec3f a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3f a, Vec3f b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3f cross(Vec3f a, Vec3f b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

struct Quat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
};
Vec3f rotated(Quat q, Vec3f v) noexcept;

struct BodyDef {
    enum Shape : uint32_t { Ball = 0, Box = 1 };
    uint32_t shape = Ball;
    uint32_t fixed = 0;             ///< 1: never moves
    Vec3f    pos, half;             ///< half.x is the radius of a ball
    Quat     rot;
    Vec3f    vel, spin;             ///< per second; spin in radians
    float    mass = 0.0f;           ///< 0: from its size
    float    bounce = 0.3f;
    float    friction = 0.5f;
    float    drag = 0.0f;           ///< share of the speed lost per second, roughly
};

/// Everything in front of it is free: dot(normal, p) >= offset.
struct PlaneDef {
    Vec3f normal{0.0f, 1.0f, 0.0f};
    float offset = 0.0f;
    float bounce = 0.3f;
    float friction = 0.5f;
};

/// Holds two bodies, or a body and a point, `length` apart. freq is how often it swings per second; 0 makes a stiff rod.
struct SpringDef {
    int32_t a = -1, b = -1;         ///< b = -1: the point
    Vec3f   point;
    float   length = -1.0f;         ///< below 0: as far apart as they are at the start
    float   freq = 2.0f;
    float   damping = 0.3f;
};

/// Adds to the speed of a body at a moment, and again after every `every` seconds.
struct KickDef {
    int32_t body = -1;
    float   at = 0.0f, every = 0.0f;
    Vec3f   vel, spin;
};

struct SimDef {
    Vec3f gravity;
    float unit = 1.0f;              ///< how large an ordinary thing is: 1 in 3D, 100 pixels in 2D
    uint32_t flat = 0;              ///< 1 in 2D
    std::vector<BodyDef>   bodies;
    std::vector<PlaneDef>  planes;
    std::vector<SpringDef> springs;
    std::vector<KickDef>   kicks;

    bool operator==(const SimDef& o) const noexcept;
};

struct BodyPose {
    Vec3f pos;
    Quat  rot;
};

/// One description and its course over time.
class Simulation {
public:
    static constexpr float    kStep       = 1.0f / 120.0f;
    static constexpr float    kLongest    = 1800.0f;    ///< seconds; after that everything stands still
    static constexpr uint32_t kMaxBodies  = 256;
    static constexpr float    kLookBack   = 10.0f;      ///< how far before the newest moment pose() can look

    explicit Simulation(SimDef def);

    /// What it was made from.
    const SimDef& def() const noexcept { return asked_; }
    /// Makes this moment, and the kLookBack seconds before it, ready for pose().
    void prepare(float time_sec);
    /// Where a body is at a moment. Before the start it is where it starts.
    BodyPose pose(uint32_t body, float time_sec) const noexcept;

private:
    struct State {
        Vec3f pos, vel, spin;
        Quat  rot;
        float still = 0.0f;         ///< seconds without moving; above kSleep it rests until something hits it
    };
    struct Contact {
        int32_t a = -1, b = -1;         // b = -1: a plane, or nothing that moves
        Vec3f   point, normal;          // the normal points from b to a
        float   depth = 0.0f;
        float   bounce = 0.0f, friction = 0.0f;
        // For solving
        Vec3f   ra, rb, side[2];
        float   push = 0.0f, rub[2] = {0.0f, 0.0f};
        float   mass_n = 0.0f, mass_s[2] = {0.0f, 0.0f};
        float   target = 0.0f;
    };

    /// What held a contact in the step before. The solver starts from it, which is what keeps towers standing.
    struct Held {
        uint32_t pair = 0;              // both bodies, to find it by
        Vec3f    ra, rub;
        float    push = 0.0f;
    };
    /// All that the next step depends on.
    struct Mark {
        std::vector<State> bodies;
        std::vector<Held>  held;
    };

    void step(uint32_t number);
    void remember();
    void find_contacts(std::vector<Contact>& out) const;

    SimDef                          def_;           // tidied up
    SimDef                          asked_;
    std::vector<State>              now_;
    std::vector<float>              inv_mass_;
    std::vector<Vec3f>              inv_inertia_;
    std::vector<float>              reach_;         // radius of the ball around each body
    std::vector<float>              lengths_;       // of the springs
    uint32_t                        step_ = 0;      // number of steps that now_ has behind it
    std::vector<Held>               held_;          // in the order of `pair`
    std::vector<Mark>               marks_;         // after every kMarkEvery steps
    std::vector<BodyPose>           track_;         // the newest kTrack poses, as a ring
    uint32_t                        track_first_ = 0;
    // Kept between steps so that stepping allocates nothing.
    std::vector<Contact>            contacts_;
    std::vector<uint32_t>           order_;
    std::vector<uint8_t>            touched_;
};

/// The simulations of a script, found again by what they describe.
class SimCache {
public:
    /// The simulation for a description, prepared for a moment.
    std::shared_ptr<Simulation> get(const SimDef& def, float time_sec);
    void clear() noexcept { entries_.clear(); }

private:
    struct Entry {
        std::shared_ptr<Simulation> sim;
        uint64_t                    used = 0;
    };
    std::vector<Entry> entries_;
    uint64_t           clock_ = 0;
};

} // namespace masl
