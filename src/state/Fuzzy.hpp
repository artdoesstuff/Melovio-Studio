#pragma once

#include <cctype>
#include <cstddef>
#include <string_view>

namespace melovio::state {

/// How well `query` fits `text`: 0 if its letters aren't all there in this order, else higher for letters that stand together
/// and for the beginnings of words. Spaces in the query are left out, so "ex mi" finds "Export MIDI".
inline int fuzzyScore(std::string_view query, std::string_view text) noexcept {
    const auto low = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || static_cast<unsigned char>(c) > 127u; };
    const auto from = [&](std::size_t start) {
        int score = 1, run = 0;
        std::size_t t = start;
        for (const char q : query) {
            if (q == ' ') { run = 0; continue; }
            // The beginning of a word is better than the next best letter.
            std::size_t at = std::string_view::npos;
            if (t < text.size() && run > 0 && low(text[t]) == low(q)) at = t;
            for (std::size_t i = t; at == std::string_view::npos && i < text.size(); ++i)
                if (low(text[i]) == low(q) && (i == 0u || !word(text[i - 1u]))) at = i;
            for (std::size_t i = t; at == std::string_view::npos && i < text.size(); ++i)
                if (low(text[i]) == low(q)) at = i;
            if (at == std::string_view::npos) return 0;
            const bool begins = at == 0u || !word(text[at - 1u]);
            run = at == t && t != start ? run + 1 : begins ? 1 : 0;
            score += 1 + (begins ? 8 : 0) + (at == 0u ? 6 : 0) + run * 5 - (at - t > 8u ? 2 : 0);
            t = at + 1u;
        }
        return score < 1 ? 1 : score;
    };
    int best = from(0u);
    if (best == 0) return 0;
    // The same letters may stand better further on.
    for (std::size_t i = 1u; i < text.size(); ++i)
        if (!query.empty() && low(text[i]) == low(query.front()) && !word(text[i - 1u]))
            if (const int s = from(i) - 1; s > best) best = s;
    return best * 16 - static_cast<int>(text.size() > 240u ? 15u : text.size() / 16u);
}

} // namespace melovio::state
