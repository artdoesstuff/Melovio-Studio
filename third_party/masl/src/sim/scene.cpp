#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace masl {

namespace {

constexpr float kPi = 3.14159265358979f;

float fract(float v) noexcept { return v - std::floor(v); }
float hash1(float n) noexcept { return fract(std::sin(n * 127.1f + 11.7f) * 43758.5453f); }
float noise1(float x) noexcept {
    const float i = std::floor(x), f = x - i, s = f * f * (3.0f - 2.0f * f);
    return hash1(i) * (1.0f - s) + hash1(i + 1.0f) * s;
}
AuxVec4 vec(Vec3f v, float w) noexcept { return {v.x, v.y, v.z, w}; }

} // namespace

float SceneExpr::eval(const SceneClock& c) const noexcept {
    float s[64];
    int   n = 0;
    const auto arg = [&](int back) -> float& { return s[n - back]; };
    for (const Step& step : steps) {
        // The parser lets nothing through that is deeper than this or takes more than there is.
        switch (step.op) {
            case Num:   s[n++] = step.value; break;
            case Time:  s[n++] = c.time; break;
            case Beat:  s[n++] = c.beat; break;
            case Audio: s[n++] = c.audio; break;
            case Bass:  s[n++] = c.bass; break;
            case Mid:   s[n++] = c.mid; break;
            case High:  s[n++] = c.high; break;
            case Add:   arg(2) += arg(1); --n; break;
            case Sub:   arg(2) -= arg(1); --n; break;
            case Mul:   arg(2) *= arg(1); --n; break;
            case Div:   arg(2) = arg(1) != 0.0f ? arg(2) / arg(1) : 0.0f; --n; break;
            case Mod:   arg(2) = arg(1) != 0.0f ? arg(2) - arg(1) * std::floor(arg(2) / arg(1)) : 0.0f; --n; break;
            case Neg:   arg(1) = -arg(1); break;
            case Sin:   arg(1) = std::sin(arg(1)); break;
            case Cos:   arg(1) = std::cos(arg(1)); break;
            case Tan:   arg(1) = std::tan(arg(1)); break;
            case Abs:   arg(1) = std::fabs(arg(1)); break;
            case Sqrt:  arg(1) = std::sqrt(std::max(arg(1), 0.0f)); break;
            case Pow:   arg(2) = std::pow(std::max(arg(2), 0.0f), arg(1)); --n; break;
            case Min:   arg(2) = std::min(arg(2), arg(1)); --n; break;
            case Max:   arg(2) = std::max(arg(2), arg(1)); --n; break;
            case Clamp: arg(3) = std::min(std::max(arg(3), arg(2)), arg(1)); n -= 2; break;
            case Mix:   arg(3) = arg(3) + (arg(2) - arg(3)) * arg(1); n -= 2; break;
            case Smoothstep: {
                const float d = arg(2) - arg(3), t = d != 0.0f ? std::clamp((arg(1) - arg(3)) / d, 0.0f, 1.0f) : 0.0f;
                arg(3) = t * t * (3.0f - 2.0f * t);
                n -= 2;
                break;
            }
            case Fract: arg(1) = fract(arg(1)); break;
            case Floor: arg(1) = std::floor(arg(1)); break;
            case Ceil:  arg(1) = std::ceil(arg(1)); break;
            case Exp:   arg(1) = std::exp(arg(1)); break;
            case Sign:  arg(1) = arg(1) > 0.0f ? 1.0f : arg(1) < 0.0f ? -1.0f : 0.0f; break;
            case Hash:  arg(1) = hash1(arg(1)); break;
            case Noise: arg(1) = noise1(arg(1)); break;
        }
    }
    return n > 0 && std::isfinite(s[0]) ? s[0] : 0.0f;
}

namespace scene_detail {

void begin(const SceneExtras& scene, float scene_time, float bpm, SimCache& sims, const SceneClock& now, SceneFrame& out, std::shared_ptr<Simulation>& sim) {
    out.post.clear();
    out.moving.clear();
    for (const ScenePost& p : scene.post) {
        const uint32_t op = static_cast<uint32_t>(p.op);
        AuxVec4 head{};
        std::memcpy(&head.x, &op, sizeof(op));
        std::memcpy(&head.y, &p.color, sizeof(p.color));
        out.post.push_back(head);
        out.post.push_back({p.params[0].eval(now), p.params[1].eval(now), p.params[2].eval(now), p.params[3].eval(now)});
    }
    if (!scene.physics.bodies.empty()) {
        SimDef def = scene.physics;
        for (const SceneKick& k : scene.kicks) def.kicks.push_back({k.body, k.at.seconds(bpm), k.every.seconds(bpm), k.vel, k.spin});
        sim = sims.get(def, scene_time);
        for (uint32_t i = 0; i < scene.physics.bodies.size(); ++i) {
            const BodyPose at = sim->pose(i, scene_time);
            out.moving.push_back(vec(at.pos, 0.0f));
            out.moving.push_back({at.rot.x, at.rot.y, at.rot.z, at.rot.w});
        }
    }
    out.moving.resize(out.moving.size() + scene.emitters.size() * 2u);
}

void living(const SceneEmitter& e, float scene_time, float bpm, uint32_t most, std::vector<Particle>& out) {
    Emission em;
    em.rate     = e.rate;
    em.burst    = e.burst;
    em.at       = e.at.seconds(bpm);
    em.every    = e.every.seconds(bpm);
    em.until    = e.until.value > -1.0f ? e.until.seconds(bpm) : em.at;
    em.life_min = e.life_min.seconds(bpm);
    em.life_max = e.life_max.seconds(bpm);
    em.seed     = e.seed;
    living_particles(em, scene_time, most, out);
}

void particle(const SceneEmitter& e, const Particle& p, float scene_time, const SceneClock& born, const Simulation* sim, AuxVec4 out[2]) {
    const auto rnd  = [&](uint32_t what) { return particle_random(e.seed, p.id, what); };
    const auto vec3 = [&](const std::array<SceneExpr, 3>& v) { return Vec3f{v[0].eval(born), v[1].eval(born), v[2].eval(born)}; };
    const auto between = [&](const SceneExpr& lo, const SceneExpr& hi, uint32_t what) {
        const float a = lo.eval(born), b = hi.eval(born);
        return a + (b - a) * rnd(what);
    };
    const float age = std::max(scene_time - p.birth, 0.0f), share = std::clamp(age / p.life, 0.0f, 1.0f);

    Vec3f start = vec3(e.pos);
    if (sim && e.body >= 0) {
        const BodyPose at = sim->pose(uint32_t(e.body), p.birth);
        start = at.pos + rotated(at.rot, start);
    }
    const Vec3f area = vec3(e.area);
    start = start + Vec3f{area.x * (rnd(1) - 0.5f), area.y * (rnd(2) - 0.5f), area.z * (rnd(3) - 0.5f)};

    // A direction inside of a cone around dir, evenly spread.
    Vec3f dir = vec3(e.dir);
    const float l = std::sqrt(dot(dir, dir));
    dir = l > 1e-6f ? dir * (1.0f / l) : Vec3f{0, 1, 0};
    const Vec3f side = cross(dir, std::fabs(dir.y) > 0.9f ? Vec3f{1, 0, 0} : Vec3f{0, 1, 0});
    const Vec3f u = side * (1.0f / std::sqrt(dot(side, side))), v = cross(dir, u);
    const float widest = std::cos(std::clamp(e.spread.eval(born), 0.0f, 180.0f) * kPi / 180.0f);
    const float c = 1.0f - rnd(4) * (1.0f - widest), s = std::sqrt(std::max(1.0f - c * c, 0.0f)), turn = rnd(5) * 2.0f * kPi;

    Flight f;
    f.speed     = (dir * c + u * (s * std::cos(turn)) + v * (s * std::sin(turn))) * between(e.speed_min, e.speed_max, 6);
    f.pull      = vec3(e.wind) + Vec3f{0.0f, -e.gravity.eval(born), 0.0f};
    f.drag      = e.drag;
    f.has_floor = e.has_floor;
    f.down      = -1.0f;
    f.bounce    = e.bounce;
    const float size = between(e.size_min, e.size_max, 7);
    const float now  = std::max(size + (e.size_end.eval(born) * (e.size_min.eval(born) > 0.0f ? size / e.size_min.eval(born) : 1.0f) - size) * share, 0.0f);
    f.floor = e.floor + (e.disc ? now : 0.0f);
    out[0] = vec(particle_at(f, start, age).pos, now);

    float col[4];
    for (int i = 0; i < 4; ++i) {
        const float end = i == 3 || e.has_end ? e.color_end[i] : e.color[i];
        col[i] = e.color[i] + (end - e.color[i]) * share;
    }
    out[1] = {col[0] * e.glow, col[1] * e.glow, col[2] * e.glow, col[3]};
}

void close(uint32_t emitter, const SceneExtras& scene, uint32_t first, SceneFrame& out) {
    const uint32_t count = (uint32_t(out.moving.size()) - first) / 2u;
    Vec3f lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (uint32_t i = 0; i < count; ++i) {
        const AuxVec4 p = out.moving[first + i * 2u];
        lo = {std::min(lo.x, p.x - p.w), std::min(lo.y, p.y - p.w), std::min(lo.z, p.z - p.w)};
        hi = {std::max(hi.x, p.x + p.w), std::max(hi.y, p.y + p.w), std::max(hi.z, p.z + p.w)};
    }
    const Vec3f mid = count ? (lo + hi) * 0.5f : Vec3f{}, half = count ? (hi - lo) * 0.5f : Vec3f{};
    const uint32_t head = uint32_t(scene.physics.bodies.size()) * 2u + emitter * 2u;
    const SceneEmitter& e = scene.emitters[emitter];
    out.moving[head]      = {float(first), float(count), e.disc ? 1.0f : 0.0f, e.covers ? 1.0f : 0.0f};
    out.moving[head + 1u] = vec(mid, std::sqrt(dot(half, half)));
}

} // namespace scene_detail
} // namespace masl
