#pragma once

// What a 3D scene has besides its shader: numbers that can change without building the shader again, physics, particles
// and post-processing. The virtual machine works it out for each picture, and the renderer hands it to the shader.

#include "../ir/masl_ir.hpp"
#include "particles.hpp"
#include "physics.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace masl {

/// What an expression of a scene can read.
struct SceneClock {
    float time = 0.0f, beat = 0.0f, audio = 0.0f, bass = 0.0f, mid = 0.0f, high = 0.0f;
};

/// A calculation of a scene file, for the processor. The shader has its own version of it.
struct SceneExpr {
    enum Op : uint8_t {
        Num, Time, Beat, Audio, Bass, Mid, High, Add, Sub, Mul, Div, Mod, Neg,
        Sin, Cos, Tan, Abs, Sqrt, Pow, Min, Max, Clamp, Mix, Smoothstep, Fract, Floor, Ceil, Exp, Sign, Hash, Noise
    };
    struct Step {
        Op    op = Num;
        float value = 0.0f;
    };
    std::vector<Step> steps;

    SceneExpr() = default;
    SceneExpr(float v) : steps{{Num, v}} {}     // NOLINT: a number is an expression
    float eval(const SceneClock& clock) const noexcept;
};

/// A time that is written in seconds or in beats.
struct SceneTime {
    float value = 0.0f;
    bool  beats = false;
    float seconds(float bpm) const noexcept { return beats ? value * 60.0f / (bpm > 0.0f ? bpm : 120.0f) : value; }
};

struct SceneEmitter {
    std::string name;
    SceneTime   at, every, until{-1.0f, false}, life_min{1.0f, false}, life_max{1.0f, false};
    float       rate = 0.0f, burst = 0.0f;
    uint32_t    seed = 1;
    int32_t     body = -1;                                      ///< flies off this body; pos is then counted from its middle
    std::array<SceneExpr, 3> pos{}, dir{0.0f, 1.0f, 0.0f}, area{}, wind{};
    SceneExpr   spread = 25.0f, speed_min = 1.0f, speed_max = 1.0f, gravity = 0.0f;
    SceneExpr   size_min = 0.06f, size_max = 0.06f, size_end = 0.0f;
    float       drag = 0.0f, bounce = 0.3f, floor = 0.0f;
    bool        has_floor = false;
    float       color[4] = {1, 1, 1, 1}, color_end[4] = {1, 1, 1, 0};     ///< linear
    bool        has_end = false;
    float       glow = 1.0f;
    bool        disc = false;                                   ///< with an edge, and not a soft glow
    bool        covers = false;                                 ///< covers what is behind it, and does not add light to it
};

struct SceneKick {
    int32_t   body = -1;
    SceneTime at, every;
    Vec3f     vel, spin;
};

struct ScenePost {
    PostOpType op = PostOpType::Bloom;
    uint32_t   color = 0xFF000000u;
    std::array<SceneExpr, 4> params{0.0f, 0.0f, 0.0f, 0.0f};
};

struct SceneExtras {
    static constexpr uint32_t kMaxMoving = 1024;                ///< vec4s that the shader gets: 16 KB, as every OpenGL 3.3 allows
    static constexpr uint32_t kMaxLive   = 4096;                ///< numbers

    std::vector<float>        live;
    SimDef                    physics;                          ///< without the kicks
    std::vector<SceneKick>    kicks;
    std::vector<SceneEmitter> emitters;
    std::vector<ScenePost>    post;

    bool moves() const noexcept { return !physics.bodies.empty() || !emitters.empty(); }
    bool empty() const noexcept { return live.empty() && !moves() && post.empty(); }
};

/// What a scene shows at a moment. Each post pass is two vec4s: (op, color, 0, 0) as bits and its parameters.
/// `moving` holds position and rotation of each body, then for each emitter (first, count, disc, covers) and the ball around
/// its particles, and then the particles: (position, size) and (color, opacity).
struct SceneFrame {
    std::vector<AuxVec4> post, moving;
};

/// `scene_time`: seconds since the scene began, for physics and particles. `clock_at` tells what expressions read at such a moment.
template <typename ClockAt>
void scene_frame(const SceneExtras& scene, float scene_time, float bpm, SimCache& sims, ClockAt&& clock_at, SceneFrame& out);

namespace scene_detail {
void begin(const SceneExtras& scene, float scene_time, float bpm, SimCache& sims, const SceneClock& now, SceneFrame& out, std::shared_ptr<Simulation>& sim);
void living(const SceneEmitter& e, float scene_time, float bpm, uint32_t most, std::vector<Particle>& out);
void particle(const SceneEmitter& e, const Particle& p, float scene_time, const SceneClock& at_birth, const Simulation* sim, AuxVec4 out[2]);
void close(uint32_t emitter, const SceneExtras& scene, uint32_t first, SceneFrame& out);
}

template <typename ClockAt>
void scene_frame(const SceneExtras& scene, float scene_time, float bpm, SimCache& sims, ClockAt&& clock_at, SceneFrame& out) {
    std::shared_ptr<Simulation> sim;
    scene_detail::begin(scene, scene_time, bpm, sims, clock_at(scene_time), out, sim);
    thread_local std::vector<Particle> alive;
    for (uint32_t i = 0; i < scene.emitters.size(); ++i) {
        const uint32_t first = uint32_t(out.moving.size());
        const uint32_t left  = (SceneExtras::kMaxMoving - std::min(first, SceneExtras::kMaxMoving)) / 2u / uint32_t(scene.emitters.size() - i);
        scene_detail::living(scene.emitters[i], scene_time, bpm, left, alive);
        for (const Particle& p : alive) {
            AuxVec4 v[2];
            scene_detail::particle(scene.emitters[i], p, scene_time, clock_at(p.birth), sim.get(), v);
            out.moving.push_back(v[0]);
            out.moving.push_back(v[1]);
        }
        scene_detail::close(i, scene, first, out);
    }
}

} // namespace masl
