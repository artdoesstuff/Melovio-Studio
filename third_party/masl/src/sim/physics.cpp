#include "physics.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace masl {

namespace {

constexpr uint32_t kMarkEvery = 120;
constexpr uint32_t kTrack     = 2400;
constexpr int      kRounds    = 12;
constexpr float    kSleep     = 0.5f;

Quat mul(Quat a, Quat b) noexcept {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Quat normalized(Quat q) noexcept {
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(l > 1e-12f)) return {};
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}

Vec3f back_rotated(Quat q, Vec3f v) noexcept { return rotated({-q.x, -q.y, -q.z, q.w}, v); }

float length(Vec3f v) noexcept { return std::sqrt(dot(v, v)); }

float at(Vec3f v, int i) noexcept { return i == 0 ? v.x : i == 1 ? v.y : v.z; }

struct Axes {
    Vec3f a[3];
    explicit Axes(Quat q) noexcept : a{rotated(q, {1, 0, 0}), rotated(q, {0, 1, 0}), rotated(q, {0, 0, 1})} {}
};

bool same(Vec3f a, Vec3f b) noexcept { return a.x == b.x && a.y == b.y && a.z == b.z; }
bool same(Quat a, Quat b) noexcept { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }
bool finite(Vec3f v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

} // namespace

Vec3f rotated(Quat q, Vec3f v) noexcept {
    const Vec3f u{q.x, q.y, q.z};
    const Vec3f t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

bool SimDef::operator==(const SimDef& o) const noexcept {
    if (!same(gravity, o.gravity) || unit != o.unit || flat != o.flat || bodies.size() != o.bodies.size() ||
        planes.size() != o.planes.size() || springs.size() != o.springs.size() || kicks.size() != o.kicks.size()) return false;
    for (size_t i = 0; i < bodies.size(); ++i) {
        const BodyDef &a = bodies[i], &b = o.bodies[i];
        if (a.shape != b.shape || a.fixed != b.fixed || !same(a.pos, b.pos) || !same(a.half, b.half) || !same(a.rot, b.rot) ||
            !same(a.vel, b.vel) || !same(a.spin, b.spin) || a.mass != b.mass || a.bounce != b.bounce ||
            a.friction != b.friction || a.drag != b.drag) return false;
    }
    for (size_t i = 0; i < planes.size(); ++i) {
        const PlaneDef &a = planes[i], &b = o.planes[i];
        if (!same(a.normal, b.normal) || a.offset != b.offset || a.bounce != b.bounce || a.friction != b.friction) return false;
    }
    for (size_t i = 0; i < springs.size(); ++i) {
        const SpringDef &a = springs[i], &b = o.springs[i];
        if (a.a != b.a || a.b != b.b || !same(a.point, b.point) || a.length != b.length || a.freq != b.freq || a.damping != b.damping) return false;
    }
    for (size_t i = 0; i < kicks.size(); ++i) {
        const KickDef &a = kicks[i], &b = o.kicks[i];
        if (a.body != b.body || a.at != b.at || a.every != b.every || !same(a.vel, b.vel) || !same(a.spin, b.spin)) return false;
    }
    return true;
}

Simulation::Simulation(SimDef def) : def_(std::move(def)), asked_(def_) {
    if (def_.bodies.size() > kMaxBodies) def_.bodies.resize(kMaxBodies);
    const size_t n = def_.bodies.size();
    now_.resize(n);
    inv_mass_.resize(n);
    inv_inertia_.resize(n);
    reach_.resize(n);
    touched_.resize(n);
    order_.resize(n);
    std::iota(order_.begin(), order_.end(), 0u);
    const float small = 1e-4f * def_.unit;
    for (size_t i = 0; i < n; ++i) {
        BodyDef& b = def_.bodies[i];
        if (!finite(b.pos)) b.pos = {};
        if (!finite(b.vel)) b.vel = {};
        if (!finite(b.spin)) b.spin = {};
        b.half = {std::max(std::fabs(b.half.x), small), std::max(std::fabs(b.half.y), small), std::max(std::fabs(b.half.z), small)};
        b.rot = normalized(b.rot);
        now_[i] = {b.pos, b.fixed ? Vec3f{} : b.vel, b.fixed ? Vec3f{} : b.spin, b.rot, 0.0f};
        const Vec3f h = b.half;
        const float u = def_.unit;
        float mass = b.mass;
        if (!(mass > 0.0f)) {
            if (b.shape == BodyDef::Ball) mass = def_.flat ? 3.14159f * h.x * h.x / (u * u) : 4.18879f * h.x * h.x * h.x / (u * u * u);
            else mass = def_.flat ? 4.0f * h.x * h.y / (u * u) : 8.0f * h.x * h.y * h.z / (u * u * u);
        }
        mass = std::clamp(mass, 1e-5f, 1e9f);
        reach_[i] = b.shape == BodyDef::Ball ? h.x : def_.flat ? std::sqrt(h.x * h.x + h.y * h.y) : length(h);
        if (b.fixed) continue;
        inv_mass_[i] = 1.0f / mass;
        if (b.shape == BodyDef::Ball) {
            const float k = 1.0f / (mass * h.x * h.x * (def_.flat ? 0.5f : 0.4f));
            inv_inertia_[i] = {k, k, k};
        } else {
            inv_inertia_[i] = {3.0f / (mass * (h.y * h.y + h.z * h.z)), 3.0f / (mass * (h.x * h.x + h.z * h.z)), 3.0f / (mass * (h.x * h.x + h.y * h.y))};
        }
        if (def_.flat) inv_inertia_[i].x = inv_inertia_[i].y = 0.0f;
    }
    // In 2D a box reaches far to both sides of the page, so that the solver never pushes along z.
    if (def_.flat) for (BodyDef& b : def_.bodies) if (b.shape == BodyDef::Box) b.half.z = 100.0f * (b.half.x + b.half.y) + 1000.0f * def_.unit;

    const int32_t count = int32_t(n);
    const auto bad = [count](int32_t body) { return body < 0 || body >= count; };
    def_.springs.erase(std::remove_if(def_.springs.begin(), def_.springs.end(), [&](const SpringDef& s) { return bad(s.a) || s.b >= count || s.a == s.b; }), def_.springs.end());
    def_.kicks.erase(std::remove_if(def_.kicks.begin(), def_.kicks.end(), [&](const KickDef& k) { return bad(k.body) || !finite(k.vel) || !finite(k.spin); }), def_.kicks.end());
    for (const SpringDef& s : def_.springs) {
        const Vec3f other = s.b >= 0 ? def_.bodies[size_t(s.b)].pos : s.point;
        lengths_.push_back(s.length >= 0.0f ? s.length : length(def_.bodies[size_t(s.a)].pos - other));
    }
    track_.resize(size_t(kTrack) * n);
    marks_.push_back({now_, {}});
    remember();
}

void Simulation::remember() {
    const size_t n = now_.size();
    for (size_t i = 0; i < n; ++i) track_[size_t(step_ % kTrack) * n + i] = {now_[i].pos, now_[i].rot};
    if (step_ + 1u > track_first_ + kTrack) track_first_ = step_ + 1u - kTrack;
}

void Simulation::prepare(float time_sec) {
    if (now_.empty()) return;
    const float    t     = std::clamp(time_sec, 0.0f, kLongest);
    const uint32_t last  = uint32_t(t / kStep) + 1u;
    const uint32_t back  = uint32_t(kLookBack / kStep) + 1u;
    const uint32_t first = last > back ? last - back : 0u;
    // Forward from where it is, if what is remembered then reaches back far enough. Else from the mark before.
    const bool reachable = track_first_ <= first && first <= step_;
    const uint32_t mark = std::min<uint32_t>(first / kMarkEvery, uint32_t(marks_.size()) - 1u);
    if (!reachable && (first < track_first_ || mark * kMarkEvery > step_)) {
        now_         = marks_[mark].bodies;
        held_        = marks_[mark].held;
        step_        = mark * kMarkEvery;
        track_first_ = step_;
        remember();
    }
    while (step_ < last) {
        step(step_);
        ++step_;
        if (step_ % kMarkEvery == 0u && step_ / kMarkEvery == marks_.size()) marks_.push_back({now_, held_});
        remember();
    }
}

BodyPose Simulation::pose(uint32_t body, float time_sec) const noexcept {
    const size_t n = now_.size();
    if (body >= n) return {};
    const float t = std::clamp(time_sec, 0.0f, kLongest) / kStep;
    const uint32_t k0 = std::clamp(uint32_t(t), track_first_, step_);
    const uint32_t k1 = std::min(k0 + 1u, step_);
    const float    f  = std::clamp(t - float(k0), 0.0f, 1.0f);
    const BodyPose& a = track_[size_t(k0 % kTrack) * n + body];
    const BodyPose& b = track_[size_t(k1 % kTrack) * n + body];
    BodyPose out;
    out.pos = a.pos + (b.pos - a.pos) * f;
    const float s = a.rot.x * b.rot.x + a.rot.y * b.rot.y + a.rot.z * b.rot.z + a.rot.w * b.rot.w < 0.0f ? -f : f;
    const float r = 1.0f - f;
    out.rot = normalized({a.rot.x * r + b.rot.x * s, a.rot.y * r + b.rot.y * s, a.rot.z * r + b.rot.z * s, a.rot.w * r + b.rot.w * s});
    return out;
}

namespace {

struct Hit {
    Vec3f point, normal;    // the normal points from the second body to the first
    float depth;
};

/// Cuts a polygon at a plane and keeps what is behind it.
int clipped(const Vec3f* in, int count, Vec3f normal, float offset, Vec3f* out) noexcept {
    int n = 0;
    for (int i = 0; i < count; ++i) {
        const Vec3f p = in[i], q = in[(i + 1) % count];
        const float dp = dot(normal, p) - offset, dq = dot(normal, q) - offset;
        if (dp <= 0.0f) out[n++] = p;
        if ((dp < 0.0f && dq > 0.0f) || (dp > 0.0f && dq < 0.0f)) out[n++] = p + (q - p) * (dp / (dp - dq));
    }
    return n;
}

int box_box(const BodyDef& da, Vec3f pa, Quat qa, const BodyDef& db, Vec3f pb, Quat qb, bool flat, float slop, Hit* out) noexcept {
    const Axes A(qa), B(qb);
    const Vec3f d = pa - pb;
    const auto reach = [](const Axes& x, Vec3f h, Vec3f n) {
        return h.x * std::fabs(dot(x.a[0], n)) + h.y * std::fabs(dot(x.a[1], n)) + h.z * std::fabs(dot(x.a[2], n));
    };
    float best = 1e30f, best_edge = 1e30f;
    int   which = -1, edge = -1;
    Vec3f normal, edge_normal;
    for (int i = 0; i < 6; ++i) {
        if (flat && i % 3 == 2) continue;
        const Vec3f n = i < 3 ? A.a[i] : B.a[i - 3];
        const float s = dot(d, n);
        const float depth = reach(A, da.half, n) + reach(B, db.half, n) - std::fabs(s);
        if (depth < 0.0f) return 0;
        // The same axis as before by a hair must not flicker between the two boxes.
        if (depth < best - 0.1f * slop) { best = depth; which = i; normal = s < 0.0f ? n * -1.0f : n; }
    }
    if (!flat) {
        for (int i = 0; i < 9; ++i) {
            Vec3f n = cross(A.a[i / 3], B.a[i % 3]);
            const float l = length(n);
            if (l < 1e-3f) continue;
            n = n * (1.0f / l);
            const float s = dot(d, n);
            const float depth = reach(A, da.half, n) + reach(B, db.half, n) - std::fabs(s);
            if (depth < 0.0f) return 0;
            if (depth < best_edge) { best_edge = depth; edge = i; edge_normal = s < 0.0f ? n * -1.0f : n; }
        }
    }
    if (edge >= 0 && best_edge < best * 0.95f - slop) {
        // Two edges cross: the points on them that are nearest to each other.
        const Vec3f n = edge_normal, u = A.a[edge / 3], v = B.a[edge % 3];
        Vec3f p = pa, q = pb;
        for (int k = 0; k < 3; ++k) {
            if (k != edge / 3) p = p - A.a[k] * (at(da.half, k) * (dot(A.a[k], n) > 0.0f ? 1.0f : -1.0f));
            if (k != edge % 3) q = q + B.a[k] * (at(db.half, k) * (dot(B.a[k], n) > 0.0f ? 1.0f : -1.0f));
        }
        const float uv = dot(u, v), down = std::max(1.0f - uv * uv, 1e-6f);
        const Vec3f w = q - p;
        const float s = (dot(w, u) - dot(w, v) * uv) / down, t = (dot(w, u) * uv - dot(w, v)) / down;
        out[0] = {(p + u * s + q + v * t) * 0.5f, n, best_edge};
        return 1;
    }
    // A face of one box against the other: the facing side of the other one, cut to the face.
    const bool  first = which < 3;
    const Axes &R = first ? A : B, &O = first ? B : A;
    const Vec3f rp = first ? pa : pb, op = first ? pb : pa, rh = first ? da.half : db.half, oh = first ? db.half : da.half;
    const int   ri = which % 3;
    const Vec3f n = first ? normal * -1.0f : normal;        // out of the reference box
    int   oi = 0;
    float facing = 0.0f;
    for (int k = 0; k < (flat ? 2 : 3); ++k) {
        const float c = dot(O.a[k], n);
        if (std::fabs(c) > std::fabs(facing) + 1e-6f) { facing = c; oi = k; }
    }
    const int   o1 = (oi + 1) % 3, o2 = (oi + 2) % 3;
    const Vec3f mid = op + O.a[oi] * (facing > 0.0f ? -at(oh, oi) : at(oh, oi));
    const Vec3f e1 = O.a[o1] * at(oh, o1), e2 = O.a[o2] * at(oh, o2);
    Vec3f poly[2][16] = {{mid + e1 + e2, mid - e1 + e2, mid - e1 - e2, mid + e1 - e2}, {}};
    int   count = 4, cur = 0;
    for (int k = 0; k < 3; ++k) {
        if (k == ri) continue;
        for (const float side : {1.0f, -1.0f}) {
            const Vec3f sn = R.a[k] * side;
            count = clipped(poly[cur], count, sn, dot(sn, rp) + at(rh, k), poly[1 - cur]);
            cur = 1 - cur;
            if (count == 0) return 0;
        }
    }
    const float face = dot(n, rp) + at(rh, ri);
    Hit   found[16];
    int   hits = 0;
    for (int i = 0; i < count; ++i) {
        const float depth = face - dot(n, poly[cur][i]);
        if (depth >= 0.0f) found[hits++] = {poly[cur][i] + n * (depth * 0.5f), normal, depth};
    }
    if (hits <= 4) { std::copy(found, found + hits, out); return hits; }
    // Four are enough: the deepest, and the ones that span the largest area.
    int keep[4] = {0, 0, 0, 0};
    for (int i = 1; i < hits; ++i) if (found[i].depth > found[keep[0]].depth) keep[0] = i;
    float far2 = -1.0f;
    for (int i = 0; i < hits; ++i) if (const Vec3f v = found[i].point - found[keep[0]].point; dot(v, v) > far2) { far2 = dot(v, v); keep[1] = i; }
    float lo = 0.0f, hi = 0.0f;
    keep[2] = keep[3] = -1;
    for (int i = 0; i < hits; ++i) {
        const float area = dot(cross(found[i].point - found[keep[0]].point, found[i].point - found[keep[1]].point), normal);
        if (area > hi) { hi = area; keep[2] = i; }
        if (area < lo) { lo = area; keep[3] = i; }
    }
    int n_out = 0;
    for (const int k : keep) if (k >= 0) out[n_out++] = found[k];
    return n_out;
}

/// The ball is the first body.
int ball_box(Vec3f pa, float r, const BodyDef& box, Vec3f pb, Quat qb, bool flat, Hit* out) noexcept {
    const Vec3f h = box.half;
    const Vec3f p = back_rotated(qb, pa - pb);
    const Vec3f c{std::clamp(p.x, -h.x, h.x), std::clamp(p.y, -h.y, h.y), std::clamp(p.z, -h.z, h.z)};
    const Vec3f d = p - c;
    const float dist2 = dot(d, d);
    if (dist2 > r * r) return 0;
    if (dist2 > 1e-12f * r * r) {
        const float dist = std::sqrt(dist2);
        out[0] = {pb + rotated(qb, c), rotated(qb, d * (1.0f / dist)), r - dist};
        return 1;
    }
    // Its middle is inside: out through the nearest side.
    const float gx = h.x - std::fabs(p.x), gy = h.y - std::fabs(p.y), gz = flat ? 1e30f : h.z - std::fabs(p.z);
    Vec3f n;
    float gap;
    if (gx <= gy && gx <= gz) { n = {p.x < 0.0f ? -1.0f : 1.0f, 0, 0}; gap = gx; }
    else if (gy <= gz)        { n = {0, p.y < 0.0f ? -1.0f : 1.0f, 0}; gap = gy; }
    else                      { n = {0, 0, p.z < 0.0f ? -1.0f : 1.0f}; gap = gz; }
    out[0] = {pa, rotated(qb, n), r + gap};
    return 1;
}

} // namespace

void Simulation::find_contacts(std::vector<Contact>& out) const {
    out.clear();
    const bool  flat = def_.flat != 0u;
    const float slop = 0.005f * def_.unit;
    Hit hits[16];
    const auto add = [&](int32_t a, int32_t b, const Hit& h, float bounce, float friction) {
        Contact c;
        c.a = a; c.b = b;
        c.point = h.point; c.normal = h.normal; c.depth = h.depth;
        c.bounce = bounce; c.friction = friction;
        out.push_back(c);
    };
    // Two that rest have nothing to tell each other.
    const auto rests = [this](size_t i) { return inv_mass_[i] == 0.0f || now_[i].still >= kSleep; };
    for (size_t i = 0; i < now_.size(); ++i) {
        const BodyDef& b = def_.bodies[i];
        if (rests(i)) continue;
        for (const PlaneDef& pl : def_.planes) {
            const float above = dot(pl.normal, now_[i].pos) - pl.offset;
            if (above > reach_[i]) continue;
            const float bounce = std::max(b.bounce, pl.bounce), friction = std::sqrt(b.friction * pl.friction);
            if (b.shape == BodyDef::Ball) {
                add(int32_t(i), -1, {now_[i].pos - pl.normal * above, pl.normal, b.half.x - above}, bounce, friction);
                continue;
            }
            const Axes x(now_[i].rot);
            for (int k = 0; k < (flat ? 4 : 8); ++k) {
                Vec3f p = now_[i].pos + x.a[0] * (k & 1 ? b.half.x : -b.half.x) + x.a[1] * (k & 2 ? b.half.y : -b.half.y);
                if (!flat) p = p + x.a[2] * (k & 4 ? b.half.z : -b.half.z);
                const float depth = pl.offset - dot(pl.normal, p);
                if (depth >= 0.0f) add(int32_t(i), -1, {p, pl.normal, depth}, bounce, friction);
            }
        }
    }
    for (size_t oi = 0; oi < order_.size(); ++oi) {
        const uint32_t first = order_[oi];
        const float    right = now_[first].pos.x + reach_[first];
        for (size_t oj = oi + 1; oj < order_.size(); ++oj) {
            const uint32_t second = order_[oj];
            if (now_[second].pos.x - reach_[second] > right) break;
            uint32_t a = std::min(first, second), b = std::max(first, second);
            if (rests(a) && rests(b)) continue;
            const float r = reach_[a] + reach_[b];
            const Vec3f d = now_[a].pos - now_[b].pos;
            if (dot(d, d) > r * r) continue;
            if (def_.bodies[a].shape == BodyDef::Box && def_.bodies[b].shape == BodyDef::Ball) std::swap(a, b);
            const BodyDef &da = def_.bodies[a], &db = def_.bodies[b];
            int count = 0;
            if (db.shape == BodyDef::Ball) {
                const Vec3f v = now_[a].pos - now_[b].pos;
                const float dist = length(v);
                const Vec3f n = dist > 1e-9f ? v * (1.0f / dist) : Vec3f{0, 1, 0};
                hits[0] = {now_[b].pos + n * db.half.x, n, da.half.x + db.half.x - dist};
                count = 1;
            } else if (da.shape == BodyDef::Ball) {
                count = ball_box(now_[a].pos, da.half.x, db, now_[b].pos, now_[b].rot, flat, hits);
            } else {
                count = box_box(da, now_[a].pos, now_[a].rot, db, now_[b].pos, now_[b].rot, flat, slop, hits);
                if (flat) {
                    // The sides run along z, so each point comes twice, before and behind the page.
                    int kept = 0;
                    for (int k = 0; k < count; ++k) {
                        hits[k].point.z = 0.0f;
                        bool twice = false;
                        for (int m = 0; m < kept; ++m) {
                            const Vec3f v = hits[k].point - hits[m].point;
                            twice = twice || dot(v, v) < slop * slop;
                        }
                        if (!twice) hits[kept++] = hits[k];
                    }
                    count = kept;
                }
            }
            for (int k = 0; k < count; ++k) add(int32_t(a), int32_t(b), hits[k], std::max(da.bounce, db.bounce), std::sqrt(da.friction * db.friction));
        }
    }
}

void Simulation::step(uint32_t number) {
    const size_t n    = now_.size();
    const float  h    = kStep;
    const float  unit = def_.unit;

    for (const KickDef& k : def_.kicks) {
        const float first = std::max(k.at, 0.0f) / h + 0.5f;
        if (first > 1e9f) continue;
        uint32_t when = uint32_t(first);
        if (k.every > 0.0f && number > when) {
            const uint32_t turn = uint32_t((float(number) * h - std::max(k.at, 0.0f)) / k.every + 0.5f);
            when = uint32_t((std::max(k.at, 0.0f) + float(turn) * k.every) / h + 0.5f);
        }
        if (when != number) continue;
        State& s = now_[size_t(k.body)];
        if (inv_mass_[size_t(k.body)] == 0.0f) continue;
        s.vel  = s.vel + k.vel;
        s.spin = s.spin + k.spin;
        s.still = 0.0f;
    }

    for (size_t i = 0; i < n; ++i) {
        if (inv_mass_[i] == 0.0f || now_[i].still >= kSleep) continue;
        const float keep = 1.0f / (1.0f + h * std::max(def_.bodies[i].drag, 0.0f));
        now_[i].vel  = (now_[i].vel + def_.gravity * h) * keep;
        now_[i].spin = now_[i].spin * (keep / (1.0f + h * 0.05f));
    }

    std::sort(order_.begin(), order_.end(), [this](uint32_t a, uint32_t b) {
        const float l = now_[a].pos.x - reach_[a], r = now_[b].pos.x - reach_[b];
        return l != r ? l < r : a < b;
    });
    find_contacts(contacts_);

    // What is hit by something that moves wakes up.
    for (const Contact& c : contacts_) {
        if (c.b < 0) continue;
        State &a = now_[size_t(c.a)], &b = now_[size_t(c.b)];
        const bool a_rests = a.still >= kSleep, b_rests = b.still >= kSleep;
        const auto lively = [unit](const State& s) { return length(s.vel) > 0.15f * unit; };
        if (a_rests && inv_mass_[size_t(c.b)] > 0.0f && !b_rests && lively(b)) a.still = 0.0f;
        if (b_rests && inv_mass_[size_t(c.a)] > 0.0f && !a_rests && lively(a)) b.still = 0.0f;
    }

    const auto mass_of = [this](int32_t i) { return i >= 0 && now_[size_t(i)].still < kSleep ? inv_mass_[size_t(i)] : 0.0f; };
    const auto turned_by = [this](int32_t i, Vec3f torque) -> Vec3f {
        const size_t k = size_t(i);
        if (now_[k].still >= kSleep) return {};
        const Vec3f t = back_rotated(now_[k].rot, torque);
        return rotated(now_[k].rot, {t.x * inv_inertia_[k].x, t.y * inv_inertia_[k].y, t.z * inv_inertia_[k].z});
    };
    const auto weight = [&](int32_t a, Vec3f ra, int32_t b, Vec3f rb, Vec3f dir) {
        float k = mass_of(a) + mass_of(b);
        if (a >= 0) k += dot(cross(turned_by(a, cross(ra, dir)), ra), dir);
        if (b >= 0) k += dot(cross(turned_by(b, cross(rb, dir)), rb), dir);
        return k;
    };
    const auto apply = [&](int32_t a, Vec3f ra, int32_t b, Vec3f rb, Vec3f impulse) {
        if (a >= 0) {
            State& s = now_[size_t(a)];
            s.vel  = s.vel + impulse * mass_of(a);
            s.spin = s.spin + turned_by(a, cross(ra, impulse));
        }
        if (b >= 0) {
            State& s = now_[size_t(b)];
            s.vel  = s.vel - impulse * mass_of(b);
            s.spin = s.spin - turned_by(b, cross(rb, impulse));
        }
    };
    const auto relative = [this](int32_t a, Vec3f ra, int32_t b, Vec3f rb) {
        Vec3f v;
        if (a >= 0) v = v + now_[size_t(a)].vel + cross(now_[size_t(a)].spin, ra);
        if (b >= 0) v = v - now_[size_t(b)].vel - cross(now_[size_t(b)].spin, rb);
        return v;
    };

    std::fill(touched_.begin(), touched_.end(), uint8_t(0));
    for (Contact& c : contacts_) {
        touched_[size_t(c.a)] = 1;
        if (c.b >= 0) touched_[size_t(c.b)] = 1;
        c.ra = c.point - now_[size_t(c.a)].pos;
        if (c.b >= 0) c.rb = c.point - now_[size_t(c.b)].pos;
        const Vec3f v  = relative(c.a, c.ra, c.b, c.rb);
        const float vn = dot(v, c.normal);
        Vec3f t = v - c.normal * vn;
        if (const float l = length(t); l > 1e-4f * unit) t = t * (1.0f / l);
        else {
            t = std::fabs(c.normal.z) > 0.9f ? Vec3f{1, 0, 0} : cross(c.normal, {0, 0, 1});
            t = t * (1.0f / std::max(length(t), 1e-9f));
        }
        c.side[0] = t;
        c.side[1] = cross(c.normal, t);
        const auto share = [](float k) { return k > 0.0f ? 1.0f / k : 0.0f; };
        c.mass_n = share(weight(c.a, c.ra, c.b, c.rb, c.normal));
        for (int k = 0; k < 2; ++k) c.mass_s[k] = share(weight(c.a, c.ra, c.b, c.rb, c.side[k]));
        c.target = vn < -0.5f * unit ? -c.bounce * vn : 0.0f;      // what arrives slowly stays down
    }

    // What held it in the step before is a good first guess for this one.
    const auto pair_of = [](const Contact& c) { return uint32_t(c.a) << 16 | uint32_t(c.b + 1); };
    for (Contact& c : contacts_) {
        const uint32_t pair = pair_of(c);
        const float    near = 0.08f * unit;
        Held* best = nullptr;
        float best2 = near * near;
        for (auto it = std::lower_bound(held_.begin(), held_.end(), pair, [](const Held& o, uint32_t p) { return o.pair < p; }); it != held_.end() && it->pair == pair; ++it) {
            const Vec3f v = it->ra - c.ra;
            if (it->push > 0.0f && dot(v, v) < best2) { best2 = dot(v, v); best = &*it; }
        }
        if (!best) continue;
        c.push = best->push;
        for (int k = 0; k < 2; ++k) c.rub[k] = dot(best->rub, c.side[k]);
        best->push = 0.0f;      // for one only
        apply(c.a, c.ra, c.b, c.rb, c.normal * c.push + c.side[0] * c.rub[0] + c.side[1] * c.rub[1]);
    }

    struct Pull { Vec3f dir; float mass = 0.0f, bias = 0.0f, soft = 0.0f, sum = 0.0f; };
    Pull few[32];
    std::vector<Pull> many;
    Pull* pulls = few;
    if (def_.springs.size() > 32u) { many.resize(def_.springs.size()); pulls = many.data(); }
    for (size_t i = 0; i < def_.springs.size(); ++i) {
        const SpringDef& s = def_.springs[i];
        const Vec3f other = s.b >= 0 ? now_[size_t(s.b)].pos : s.point;
        const Vec3f d = now_[size_t(s.a)].pos - other;
        const float dist = length(d);
        pulls[i] = {};
        // A spring that pulls keeps both awake.
        if (std::fabs(dist - lengths_[i]) > 0.02f * unit) {
            now_[size_t(s.a)].still = 0.0f;
            if (s.b >= 0) now_[size_t(s.b)].still = 0.0f;
        }
        const float k_inv = mass_of(s.a) + mass_of(s.b);
        if (dist < 1e-6f * unit || k_inv <= 0.0f) continue;
        pulls[i].dir = d * (1.0f / dist);
        const float off = dist - lengths_[i];
        if (s.freq > 0.0f) {
            const float m = 1.0f / k_inv, w = 6.2831853f * std::min(s.freq, 30.0f);
            const float stiff = m * w * w, damp = 2.0f * m * std::max(s.damping, 0.0f) * w;
            const float soft = 1.0f / (h * (damp + h * stiff));
            pulls[i].soft = soft;
            pulls[i].bias = off * h * stiff * soft;
            pulls[i].mass = 1.0f / (k_inv + soft);
        } else {
            pulls[i].bias = off * 0.2f / h;
            pulls[i].mass = 1.0f / k_inv;
        }
    }

    for (int round = 0; round < kRounds; ++round) {
        for (size_t i = 0; i < def_.springs.size(); ++i) {
            Pull& p = pulls[i];
            if (p.mass == 0.0f) continue;
            const SpringDef& s = def_.springs[i];
            const float v = dot(relative(s.a, {}, s.b, {}), p.dir);
            const float j = -p.mass * (v + p.bias + p.soft * p.sum);
            p.sum += j;
            apply(s.a, {}, s.b, {}, p.dir * j);
        }
        for (Contact& c : contacts_) {
            for (int k = 0; k < 2; ++k) {
                const float limit = c.friction * c.push;
                const float j = -c.mass_s[k] * dot(relative(c.a, c.ra, c.b, c.rb), c.side[k]);
                const float sum = std::clamp(c.rub[k] + j, -limit, limit);
                apply(c.a, c.ra, c.b, c.rb, c.side[k] * (sum - c.rub[k]));
                c.rub[k] = sum;
            }
            const float vn = dot(relative(c.a, c.ra, c.b, c.rb), c.normal);
            const float sum = std::max(c.push + c.mass_n * (c.target - vn), 0.0f);
            apply(c.a, c.ra, c.b, c.rb, c.normal * (sum - c.push));
            c.push = sum;
        }
    }

    held_.clear();
    for (const Contact& c : contacts_) if (c.push > 0.0f) held_.push_back({pair_of(c), c.ra, c.side[0] * c.rub[0] + c.side[1] * c.rub[1], c.push});
    std::stable_sort(held_.begin(), held_.end(), [](const Held& a, const Held& b) { return a.pair < b.pair; });

    // What overlaps is moved apart, and not pushed: a push would stay in its speed.
    for (const Contact& c : contacts_) {
        const float ma = mass_of(c.a), mb = mass_of(c.b), deep = c.depth - 0.005f * unit;
        if (deep <= 0.0f || ma + mb <= 0.0f) continue;
        const Vec3f out = c.normal * (0.2f * deep / (ma + mb));
        now_[size_t(c.a)].pos = now_[size_t(c.a)].pos + out * ma;
        if (c.b >= 0) now_[size_t(c.b)].pos = now_[size_t(c.b)].pos - out * mb;
    }

    for (size_t i = 0; i < n; ++i) {
        State& s = now_[i];
        if (inv_mass_[i] == 0.0f || s.still >= kSleep) continue;
        const float top = 500.0f * unit;
        if (const float l = length(s.vel); !(l <= top)) s.vel = std::isfinite(l) ? s.vel * (top / l) : Vec3f{};
        if (const float l = length(s.spin); !(l <= 200.0f)) s.spin = std::isfinite(l) ? s.spin * (200.0f / l) : Vec3f{};
        s.pos = s.pos + s.vel * h;
        const Quat w{s.spin.x * 0.5f * h, s.spin.y * 0.5f * h, s.spin.z * 0.5f * h, 0.0f};
        const Quat d = mul(w, s.rot);
        s.rot = normalized({s.rot.x + d.x, s.rot.y + d.y, s.rot.z + d.z, s.rot.w + d.w});
        const float turning = length(s.spin) * reach_[i];
        if (touched_[i] && length(s.vel) < 0.06f * unit && turning < 0.10f * unit) s.still += h;
        else s.still = 0.0f;
        if (s.still >= kSleep) s.vel = s.spin = {};
    }
}

std::shared_ptr<Simulation> SimCache::get(const SimDef& def, float time_sec) {
    Entry* found = nullptr;
    for (Entry& e : entries_) if (e.sim->def() == def) found = &e;
    if (!found) {
        if (entries_.size() >= 16u) {
            entries_.erase(std::min_element(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.used < b.used; }));
        }
        entries_.push_back({std::make_shared<Simulation>(def), 0});
        found = &entries_.back();
    }
    found->used = ++clock_;
    found->sim->prepare(time_sec);
    return found->sim;
}

} // namespace masl
