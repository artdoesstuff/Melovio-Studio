#include "Manual.hpp"

#include <algorithm>
#include <cctype>

namespace melovio::manual {

namespace {

std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1u);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1u);
    return s;
}

bool starts(std::string_view s, std::string_view with) noexcept { return s.substr(0u, with.size()) == with; }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return out;
}

/// "| a | `b \| c` |" becomes its cells.
std::vector<std::vector<Span>> cells(std::string_view line) {
    line = trim(line);
    if (!line.empty() && line.front() == '|') line.remove_prefix(1u);
    if (!line.empty() && line.back() == '|') line.remove_suffix(1u);
    std::vector<std::vector<Span>> out;
    std::string cell;
    for (std::size_t i = 0u; i <= line.size(); ++i) {
        if (i == line.size() || line[i] == '|') {
            out.push_back(spans(trim(cell)));
            cell.clear();
        } else if (line[i] == '\\' && i + 1u < line.size() && line[i + 1u] == '|') {
            cell += '|';
            ++i;
        } else cell += line[i];
    }
    return out;
}

void addPlain(std::string& to, const std::vector<Span>& line) {
    for (const auto& s : line) to += s.text;
    to += ' ';
}

} // namespace

std::vector<Span> spans(std::string_view line) {
    std::vector<Span> out;
    std::string plain;
    const auto add = [&](Span::Kind kind, std::string_view text, std::string_view page = {}) {
        if (!plain.empty()) { out.push_back({Span::Kind::Plain, plain, {}}); plain.clear(); }
        out.push_back({kind, std::string(text), std::string(page)});
    };
    for (std::size_t i = 0u; i < line.size();) {
        if (line[i] == '`') {
            if (const auto end = line.find('`', i + 1u); end != std::string_view::npos) {
                add(Span::Kind::Code, line.substr(i + 1u, end - i - 1u));
                i = end + 1u;
                continue;
            }
        } else if (starts(line.substr(i), "**")) {
            if (const auto end = line.find("**", i + 2u); end != std::string_view::npos) {
                add(Span::Kind::Bold, line.substr(i + 2u, end - i - 2u));
                i = end + 2u;
                continue;
            }
        } else if (line[i] == '[') {
            const auto mid = line.find("](", i);
            const auto end = mid == std::string_view::npos ? mid : line.find(')', mid);
            if (end != std::string_view::npos) {
                add(Span::Kind::Link, line.substr(i + 1u, mid - i - 1u), line.substr(mid + 2u, end - mid - 2u));
                i = end + 1u;
                continue;
            }
        }
        plain += line[i++];
    }
    if (!plain.empty()) out.push_back({Span::Kind::Plain, plain, {}});
    return out;
}

Page parse(std::string id, std::string_view text) {
    Page page;
    page.id = std::move(id);
    page.sections.emplace_back();
    std::string paragraph;
    Block table;
    const auto flush = [&] {
        auto& section = page.sections.back();
        if (!paragraph.empty()) {
            Block b;
            b.text = spans(paragraph);
            addPlain(section.plain, b.text);
            section.blocks.push_back(std::move(b));
            paragraph.clear();
        }
        if (!table.rows.empty()) {
            section.blocks.push_back(std::move(table));
            table = {};
        }
    };
    bool head = true;                       // the lines under the title
    while (!text.empty()) {
        const auto end = text.find('\n');
        std::string_view line = text.substr(0u, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1u);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1u);

        if (head) {
            if (starts(line, "# ")) { page.title = trim(line.substr(2u)); continue; }
            if (starts(line, "group:")) { page.group = trim(line.substr(6u)); continue; }
            if (starts(line, "about:")) { page.about = trim(line.substr(6u)); continue; }
            if (starts(line, "file:")) { page.file = trim(line.substr(5u)); continue; }
            head = false;
        }
        if (starts(line, "```")) {
            flush();
            Block b;
            b.kind = Block::Kind::Code;
            const auto info = trim(line.substr(3u));
            const auto space = info.find(' ');
            b.lang = info.substr(0u, space);
            if (space != std::string_view::npos) b.mode = trim(info.substr(space));
            while (!text.empty()) {
                const auto stop = text.find('\n');
                std::string_view code = text.substr(0u, stop);
                text.remove_prefix(stop == std::string_view::npos ? text.size() : stop + 1u);
                if (!code.empty() && code.back() == '\r') code.remove_suffix(1u);
                if (starts(code, "```")) break;
                (b.code += code) += '\n';
            }
            if (!b.code.empty()) b.code.pop_back();
            auto& section = page.sections.back();
            (section.plain += b.code) += ' ';
            section.blocks.push_back(std::move(b));
            continue;
        }
        const auto bare = trim(line);
        if (bare.empty() || starts(bare, "<!--")) { flush(); continue; }
        if (starts(line, "## ") || starts(line, "### ")) {
            flush();
            page.sections.push_back({std::string(trim(line.substr(line.find(' ')))), {}, {}});
            continue;
        }
        if (bare.front() == '|') {
            if (table.rows.empty()) flush();
            if (bare.find_first_not_of("|-: ") == std::string_view::npos && !table.rows.empty() && table.rows.size() == 1u) continue;
            table.kind = Block::Kind::Table;
            table.rows.push_back(cells(bare));
            for (const auto& c : table.rows.back()) addPlain(page.sections.back().plain, c);
            continue;
        }
        const bool bullet = starts(bare, "- ");
        std::size_t digits = 0u;
        while (digits < bare.size() && std::isdigit(static_cast<unsigned char>(bare[digits]))) ++digits;
        const bool number = digits > 0u && digits < 3u && starts(bare.substr(digits), ". ");
        if (bullet || number) {
            flush();
            Block b;
            b.kind = bullet ? Block::Kind::Bullet : Block::Kind::Number;
            if (number) b.number = std::stoi(std::string(bare.substr(0u, digits)));
            b.text = spans(trim(bare.substr(bullet ? 2u : digits + 2u)));
            addPlain(page.sections.back().plain, b.text);
            page.sections.back().blocks.push_back(std::move(b));
            continue;
        }
        if (!paragraph.empty()) paragraph += ' ';
        paragraph += bare;
    }
    flush();
    if (page.sections.front().blocks.empty()) page.sections.erase(page.sections.begin());
    return page;
}

const std::vector<Page>& pages() {
    static const std::vector<Page> all = [] {
        std::vector<Page> v;
        for (std::size_t i = 0u; i < kSourceCount; ++i)
            v.push_back(parse(kSources[i].name, {reinterpret_cast<const char*>(kSources[i].data), kSources[i].size}));
        return v;
    }();
    return all;
}

const Page* find(std::string_view id) noexcept {
    for (const auto& p : pages()) if (p.id == id) return &p;
    return nullptr;
}

std::vector<Hit> search(std::string_view query, std::size_t limit) {
    std::vector<std::string> words;
    std::string word;
    for (const char c : lower(query) + " ") {
        if (c != ' ') { word += c; continue; }
        if (!word.empty()) words.push_back(std::move(word));
        word.clear();
    }
    std::vector<Hit> hits;
    if (words.empty()) return hits;
    const auto begins = [](const std::string& s, std::size_t at) {
        return at == 0u || (!std::isalnum(static_cast<unsigned char>(s[at - 1u])) && s[at - 1u] != '_');
    };
    for (std::size_t p = 0u; p < pages().size(); ++p) {
        const auto& page = pages()[p];
        const std::string title = lower(page.title + " " + page.file);
        for (std::size_t s = 0u; s < page.sections.size(); ++s) {
            const auto& section = page.sections[s];
            const std::string name = lower(section.title), text = lower(section.plain);
            int score = 0;
            std::size_t first = std::string::npos;
            for (const auto& w : words) {
                int best = 0;
                if (const auto at = name.find(w); at != std::string::npos) best = begins(name, at) ? 60 : 30;
                if (const auto at = title.find(w); at != std::string::npos && begins(title, at)) best = std::max(best, 20);
                std::size_t at = text.find(w);
                const std::size_t any = at;
                while (at != std::string::npos && !begins(text, at)) at = text.find(w, at + 1u);
                if (at != std::string::npos) best += 12;
                else if (any != std::string::npos) best += 3;
                if (best == 0) { score = 0; break; }
                score += best;
                if (first == std::string::npos) first = at != std::string::npos ? at : any;
            }
            if (score == 0) continue;
            if (name == lower(trim(query))) score += 40;
            Hit h{p, s, score, {}};
            std::size_t from = first == std::string::npos || first < 30u ? 0u : section.plain.rfind(' ', first - 20u);
            from = from == std::string::npos ? 0u : section.plain.find_first_not_of(' ', from);
            if (from != std::string::npos && !section.plain.empty()) {
                std::size_t to = std::min(section.plain.size(), from + 130u);
                while (to < section.plain.size() && (static_cast<unsigned char>(section.plain[to]) & 0xC0u) == 0x80u) ++to;     // not inside a letter
                for (const char c : section.plain.substr(from, to - from))
                    if (c != '\n' && !(c == ' ' && !h.excerpt.empty() && h.excerpt.back() == ' ')) h.excerpt += c;
                    else if (!h.excerpt.empty() && h.excerpt.back() != ' ') h.excerpt += ' ';
            }
            if (from != std::string::npos && from + 130u < section.plain.size()) {                 // ends after a whole word
                if (const std::size_t space = h.excerpt.rfind(' '); space != std::string::npos && space > 60u) h.excerpt.resize(space);
                h.excerpt += " \xE2\x80\xA6";
            }
            hits.push_back(std::move(h));
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.score > b.score; });
    if (hits.size() > limit) hits.resize(limit);
    return hits;
}

} // namespace melovio::manual
