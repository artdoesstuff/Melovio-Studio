#pragma once

#include "../state/ProjectState.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>

namespace melovio::dsp {

inline std::shared_ptr<melovio::state::AudioAsset> cloneAsset(
    const melovio::state::AudioAsset& src, std::uint64_t new_id) {
    auto out = std::make_shared<melovio::state::AudioAsset>(src);
    out->id = new_id;
    return out;
}

inline std::size_t snapToZeroCrossing(const std::vector<float>& ch,
                                      std::size_t pos,
                                      std::size_t search_radius = 256u) noexcept {
    if (ch.size() < 2u) return 0u;
    pos = std::min(pos, ch.size() - 1u);
    const std::size_t lo = (pos > search_radius) ? (pos - search_radius) : 1u;
    const std::size_t hi = std::min(ch.size() - 1u, pos + search_radius);
    std::size_t best = pos;
    std::size_t best_dist = search_radius + 1u;
    for (std::size_t i = lo; i <= hi; ++i) {
        if ((ch[i - 1u] <= 0.0f && ch[i] >= 0.0f) || (ch[i - 1u] >= 0.0f && ch[i] <= 0.0f)) {
            const std::size_t d = (i > pos) ? (i - pos) : (pos - i);
            if (d < best_dist) {
                best_dist = d;
                best = i;
            }
        }
    }
    return best;
}

inline void sampleNormalize(melovio::state::AudioAsset& a,
                            std::size_t s0, std::size_t s1, float target = 0.95f) {
    s1 = std::min(s1, a.numFrames());
    if (s0 >= s1) return;
    float pk = 0.0f;
    for (std::size_t i = s0; i < s1; ++i) {
        pk = std::max(pk, std::fabs(a.left[i]));
        if (i < a.right.size()) pk = std::max(pk, std::fabs(a.right[i]));
    }
    if (pk < 1e-7f) return;
    const float g = target / pk;
    for (std::size_t i = s0; i < s1; ++i) {
        a.left[i] *= g;
        if (i < a.right.size()) a.right[i] *= g;
    }
    a.modified_in_memory = true;
}

inline void sampleApplyGainDb(melovio::state::AudioAsset& a,
                              std::size_t s0, std::size_t s1, float db) {
    s1 = std::min(s1, a.numFrames());
    if (s0 >= s1) return;
    const float g = std::pow(10.0f, db / 20.0f);
    for (std::size_t i = s0; i < s1; ++i) {
        a.left[i] *= g;
        if (i < a.right.size()) a.right[i] *= g;
    }
    a.modified_in_memory = true;
}

inline void sampleReverse(melovio::state::AudioAsset& a, std::size_t s0, std::size_t s1) {
    s1 = std::min(s1, a.numFrames());
    if (s0 >= s1) return;
    std::reverse(a.left.begin() + static_cast<std::ptrdiff_t>(s0),
                 a.left.begin() + static_cast<std::ptrdiff_t>(s1));
    if (a.right.size() >= s1) {
        std::reverse(a.right.begin() + static_cast<std::ptrdiff_t>(s0),
                     a.right.begin() + static_cast<std::ptrdiff_t>(s1));
    }
    a.modified_in_memory = true;
}

inline void sampleInvertPhase(melovio::state::AudioAsset& a, std::size_t s0, std::size_t s1) {
    s1 = std::min(s1, a.numFrames());
    if (s0 >= s1) return;
    for (std::size_t i = s0; i < s1; ++i) {
        a.left[i] = -a.left[i];
        if (i < a.right.size()) a.right[i] = -a.right[i];
    }
    a.modified_in_memory = true;
}

inline void sampleFade(melovio::state::AudioAsset& a, std::size_t s0, std::size_t s1, bool fade_in) {
    s1 = std::min(s1, a.numFrames());
    if (s0 >= s1) return;
    const float len = static_cast<float>(s1 - s0);
    for (std::size_t i = s0; i < s1; ++i) {
        const float t = static_cast<float>(i - s0) / len;
        const float g = fade_in ? t : (1.0f - t);
        a.left[i] *= g;
        if (i < a.right.size()) a.right[i] *= g;
    }
    a.modified_in_memory = true;
}

inline void sampleRemoveDcOffset(melovio::state::AudioAsset& a, std::size_t s0, std::size_t s1) {
    s1 = std::min(s1, a.numFrames());
    if (s0 >= s1) return;
    double mean_l = 0.0, mean_r = 0.0;
    const double n = static_cast<double>(s1 - s0);
    for (std::size_t i = s0; i < s1; ++i) {
        mean_l += a.left[i];
        if (i < a.right.size()) mean_r += a.right[i];
    }
    mean_l /= n;
    mean_r /= n;
    for (std::size_t i = s0; i < s1; ++i) {
        a.left[i] -= static_cast<float>(mean_l);
        if (i < a.right.size()) a.right[i] -= static_cast<float>(mean_r);
    }
    a.modified_in_memory = true;
}

inline void sampleSilence(melovio::state::AudioAsset& a, std::size_t s0, std::size_t s1) {
    s1 = std::min(s1, a.numFrames());
    if (s0 >= s1) return;
    for (std::size_t i = s0; i < s1; ++i) {
        a.left[i] = 0.0f;
        if (i < a.right.size()) a.right[i] = 0.0f;
    }
    a.modified_in_memory = true;
}

inline void sampleTrimToRegion(melovio::state::AudioAsset& a, std::size_t s0, std::size_t s1) {
    s1 = std::min(s1, a.numFrames());
    if (s0 >= s1) return;
    a.left = std::vector<float>(a.left.begin() + static_cast<std::ptrdiff_t>(s0),
                                a.left.begin() + static_cast<std::ptrdiff_t>(s1));
    if (a.right.size() >= s1) {
        a.right = std::vector<float>(a.right.begin() + static_cast<std::ptrdiff_t>(s0),
                                     a.right.begin() + static_cast<std::ptrdiff_t>(s1));
    }
    a.modified_in_memory = true;
}

} // namespace melovio::dsp
