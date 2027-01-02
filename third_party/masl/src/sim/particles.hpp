#pragma once

// Particles without a memory: where a particle is follows from its number and its age alone. So there is nothing to run
// through first when the clock jumps, and every picture comes out the same each time.

#include "physics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace masl {

/// A fixed random number from 0 up to 1 for a particle. `what` tells its numbers apart.
inline float particle_random(uint32_t seed, uint32_t id, uint32_t what) noexcept {
    uint32_t h = seed * 0x9E3779B1u ^ id * 0x85EBCA77u ^ what * 0xC2B2AE3Du;
    h ^= h >> 16; h *= 0x7FEB352Du;
    h ^= h >> 15; h *= 0x846CA68Bu;
    h ^= h >> 16;
    return float(h >> 8) * (1.0f / 16777216.0f);
}

/// When particles are born, and how long they live. In seconds.
struct Emission {
    float    rate = 0.0f;                   ///< born per second, one after the other
    float    burst = 0.0f;                  ///< born all at once at `at`, and again after every `every` seconds
    float    at = 0.0f, every = 0.0f;
    float    until = -1.0f;                 ///< nothing is born after it; not above `at`: no end
    float    life_min = 1.0f, life_max = 1.0f;
    uint32_t seed = 1;
};

struct Particle {
    uint32_t id = 0;
    float    birth = 0.0f, life = 1.0f;
};

/// The particles that are there at a moment, the oldest first. With more than `most`, the newest are kept.
inline void living_particles(const Emission& e, float time_sec, uint32_t most, std::vector<Particle>& out) {
    out.clear();
    const double now  = time_sec, at = e.at;
    const double life = std::clamp(std::max(e.life_min, e.life_max), 0.0f, 60.0f);
    const bool   ends = e.until > e.at;
    if (!(now >= at) || life <= 0.0 || most == 0u) return;
    const auto add = [&](uint32_t id, double birth) {
        const float l = e.life_min + (e.life_max - e.life_min) * particle_random(e.seed, id, 0u);
        if (l > 0.0f && now - birth < double(l)) out.push_back({id, float(birth), l});
    };
    if (e.rate > 0.0f) {
        const double rate = std::min(double(e.rate), 100000.0);
        const double last = std::floor((std::min(now, ends ? double(e.until) : now) - at) * rate);
        double first = std::max(0.0, std::ceil((now - life - at) * rate));
        first = std::max(first, last - double(most) * 2.0);
        for (double i = first; i <= last; i += 1.0) add(uint32_t(std::fmod(i, 2147483648.0)) * 2u, at + i / rate);
    }
    if (e.burst >= 1.0f) {
        const uint32_t count = uint32_t(std::min(e.burst, float(most)));
        const double   every = e.every > 0.0f ? std::max(double(e.every), 1.0 / 240.0) : 0.0;
        double last  = every > 0.0 ? std::floor((std::min(now, ends ? double(e.until) : now) - at) / every) : 0.0;
        double first = every > 0.0 ? std::max(0.0, std::ceil((now - life - at) / every)) : 0.0;
        first = std::max(first, last - std::ceil(double(most) / double(count)));
        for (double n = first; n <= last; n += 1.0)
            for (uint32_t i = 0; i < count; ++i) add((uint32_t(std::fmod(n, 65536.0)) * 65537u + i) * 2u + 1u, at + n * every);
    }
    std::stable_sort(out.begin(), out.end(), [](const Particle& a, const Particle& b) { return a.birth < b.birth; });
    if (out.size() > most) out.erase(out.begin(), out.end() - std::ptrdiff_t(most));
}

/// How one particle flies.
struct Flight {
    Vec3f speed, pull;              ///< pull: gravity and wind together
    float drag = 0.0f;
    bool  has_floor = false;
    float floor = 0.0f;             ///< a height (y) that it can't fall through
    float down = 1.0f;              ///< 1 if y grows downwards, as in 2D, and -1 if it grows upwards
    float bounce = 0.0f;
};

struct FlightPoint {
    Vec3f pos, speed;
};

inline FlightPoint flown(const FlightPoint& from, Vec3f pull, float drag, float t) noexcept {
    if (drag < 1e-3f) return {from.pos + from.speed * t + pull * (0.5f * t * t), from.speed + pull * t};
    const float e = std::exp(-drag * t), a = (1.0f - e) / drag;
    return {from.pos + from.speed * a + pull * ((t - a) / drag), from.speed * e + pull * a};
}

inline FlightPoint particle_at(const Flight& f, Vec3f start, float age) noexcept {
    FlightPoint p{start, f.speed};
    const float fall = f.pull.y * f.down;
    if (!f.has_floor || fall <= 0.0f || start.y * f.down > f.floor * f.down) return flown(p, f.pull, f.drag, age);
    const auto below = [&](const FlightPoint& q) { return (q.pos.y - f.floor) * f.down > 0.0f; };
    for (int hit = 0; hit < 12; ++hit) {
        const FlightPoint end = flown(p, f.pull, f.drag, age);
        if (!below(end)) return end;
        // It rises at most once and then falls, so it is below from one moment on.
        float lo = 0.0f, hi = age;
        for (int i = 0; i < 22; ++i) {
            const float mid = 0.5f * (lo + hi);
            (below(flown(p, f.pull, f.drag, mid)) ? hi : lo) = mid;
        }
        p = flown(p, f.pull, f.drag, lo);
        age -= lo;
        p.pos.y   = f.floor;
        p.speed.y = -p.speed.y * std::clamp(f.bounce, 0.0f, 1.0f);
        p.speed.x *= 0.8f;
        p.speed.z *= 0.8f;
        if (std::fabs(p.speed.y) < fall * 0.02f) break;
    }
    // It lies on the floor, slides a little and stops.
    const float slide = (1.0f - std::exp(-6.0f * age)) / 6.0f;
    p.pos = {p.pos.x + p.speed.x * slide, f.floor, p.pos.z + p.speed.z * slide};
    p.speed = {};
    return p;
}

} // namespace masl
