#pragma once

#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace melovio::engine {

enum class LyricSplitMode {
    KanaMora = 0, ///< Splits Japanese kana into singing morae (attaching small ゃゅょぁぃぅぇぉっー) and romaji into CV/n morae
    Words         ///< Splits strictly on whitespace / newlines
};

namespace detail {

inline std::uint32_t decodeUtf8(const std::string& s, std::size_t& i) {
    const auto b0 = static_cast<unsigned char>(s[i]);
    if (b0 < 0x80u) { ++i; return b0; }
    if ((b0 & 0xE0u) == 0xC0u && i + 1u < s.size()) {
        std::uint32_t cp = (b0 & 0x1Fu) << 6;
        cp |= (static_cast<unsigned char>(s[i + 1u]) & 0x3Fu);
        i += 2u;
        return cp;
    }
    if ((b0 & 0xF0u) == 0xE0u && i + 2u < s.size()) {
        std::uint32_t cp = (b0 & 0x0Fu) << 12;
        cp |= (static_cast<unsigned char>(s[i + 1u]) & 0x3Fu) << 6;
        cp |= (static_cast<unsigned char>(s[i + 2u]) & 0x3Fu);
        i += 3u;
        return cp;
    }
    if ((b0 & 0xF8u) == 0xF0u && i + 3u < s.size()) {
        std::uint32_t cp = (b0 & 0x07u) << 18;
        cp |= (static_cast<unsigned char>(s[i + 1u]) & 0x3Fu) << 12;
        cp |= (static_cast<unsigned char>(s[i + 2u]) & 0x3Fu) << 6;
        cp |= (static_cast<unsigned char>(s[i + 3u]) & 0x3Fu);
        i += 4u;
        return cp;
    }
    ++i;
    return b0;
}

inline bool isCombiningKana(std::uint32_t cp) noexcept {
    // Small Hiragana: ぁぃぅぇぉ ゃゅょ ゎ っ
    // Small Katakana: ァィゥェォ ャュョ ヮ ッ ヶ ヵ
    // Prolonged sound mark: ー (U+30FC)
    switch (cp) {
        case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049:
        case 0x3063: case 0x3083: case 0x3085: case 0x3087: case 0x308E:
        case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9:
        case 0x30C3: case 0x30E3: case 0x30E5: case 0x30E7: case 0x30EE:
        case 0x30F5: case 0x30F6: case 0x30FC:
            return true;
        default:
            return false;
    }
}

inline bool isPunctuationSkip(std::uint32_t cp) noexcept {
    switch (cp) {
        case ',': case '.': case '!': case '?': case ';': case ':':
        case 0x3000: // full-width space
        case 0x3001: // 、
        case 0x3002: // 。
        case 0xFF01: // ！
        case 0xFF1F: // ？
        case 0x300C: case 0x300D: // 「」
            return true;
        default:
            return false;
    }
}

inline bool isAsciiVowel(char c) noexcept {
    const char l = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return l == 'a' || l == 'i' || l == 'u' || l == 'e' || l == 'o';
}

inline void splitRomajiWordToMorae(const std::string& w, std::vector<std::string>& out) {
    std::size_t i = 0u;
    const std::size_t n = w.size();
    while (i < n) {
        const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(w[i])));
        if (!std::isalpha(static_cast<unsigned char>(c))) { ++i; continue; }

        if (isAsciiVowel(c)) {
            out.push_back(w.substr(i, 1u));
            ++i;
            continue;
        }
        // Syllabic 'n' before consonant or end of word (not before vowel or 'y')
        if (c == 'n') {
            if (i + 1u >= n) {
                out.push_back(w.substr(i, 1u));
                ++i;
                continue;
            }
            const char nx = static_cast<char>(std::tolower(static_cast<unsigned char>(w[i + 1u])));
            if (!isAsciiVowel(nx) && nx != 'y') {
                out.push_back(w.substr(i, 1u));
                ++i;
                if (nx == '\'') ++i;
                continue;
            }
        }
        // Collect consonant cluster + following vowel
        const std::size_t start = i;
        while (i < n && std::isalpha(static_cast<unsigned char>(w[i])) && !isAsciiVowel(w[i])) {
            ++i;
            if (i - start >= 3u) break;
        }
        if (i < n && isAsciiVowel(w[i])) {
            ++i;
        }
        out.push_back(w.substr(start, i - start));
    }
}

} // namespace detail

/// Tokenizes a lyric string (from file or user input) into note-ready lyric tokens.
inline std::vector<std::string> tokenizeLyrics(const std::string& text, LyricSplitMode mode) {
    std::vector<std::string> tokens;
    if (text.empty()) return tokens;

    if (mode == LyricSplitMode::Words) {
        std::string cur;
        std::size_t i = 0u;
        while (i < text.size()) {
            const std::size_t prev = i;
            const std::uint32_t cp = detail::decodeUtf8(text, i);
            const bool is_ws = (cp <= 0x20u || cp == 0x3000u);
            if (is_ws) {
                if (!cur.empty()) {
                    tokens.push_back(std::move(cur));
                    cur.clear();
                }
            } else {
                cur.append(text, prev, i - prev);
            }
        }
        if (!cur.empty()) tokens.push_back(std::move(cur));
        return tokens;
    }

    // Kana / Mora mode
    std::size_t i = 0u;
    while (i < text.size()) {
        const std::size_t prev = i;
        const std::uint32_t cp = detail::decodeUtf8(text, i);

        // Skip whitespace and punctuation
        if (cp <= 0x20u || detail::isPunctuationSkip(cp)) continue;

        // Preserve <tag> vocal expressions (e.g. <laugh>, <sigh>, <breath>)
        if (cp == '<') {
            const std::size_t close = text.find('>', prev);
            if (close != std::string::npos && close - prev <= 24u) {
                tokens.push_back(text.substr(prev, close - prev + 1u));
                i = close + 1u;
                continue;
            }
        }

        // ASCII letters -> gather word and split into romaji morae
        if (cp < 0x80u && std::isalpha(static_cast<unsigned char>(cp))) {
            std::size_t wend = i;
            while (wend < text.size()) {
                const unsigned char ch = static_cast<unsigned char>(text[wend]);
                if (std::isalpha(ch) || ch == '\'') ++wend;
                else break;
            }
            detail::splitRomajiWordToMorae(text.substr(prev, wend - prev), tokens);
            i = wend;
            continue;
        }

        // Combining small kana or prolonged sound mark attaches to previous token
        if (detail::isCombiningKana(cp) && !tokens.empty()) {
            tokens.back().append(text, prev, i - prev);
            continue;
        }

        // Regular kana / kanji / UTF-8 character
        tokens.push_back(text.substr(prev, i - prev));
    }

    return tokens;
}

} // namespace melovio::engine
