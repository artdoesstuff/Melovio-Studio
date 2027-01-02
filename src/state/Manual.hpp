#pragma once

// The documentation: pages of Markdown from docs/manual, which are built into the program. Needs no window.

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace melovio::manual {

struct Source {
    const char* name;               ///< "40-masl.md"
    const unsigned char* data;
    std::size_t size;
};
extern const Source kSources[];
extern const std::size_t kSourceCount;

/// A piece of a line: plain, **bold**, `code` or [a link](40-masl.md).
struct Span {
    enum class Kind { Plain, Bold, Code, Link } kind = Kind::Plain;
    std::string text;
    std::string page;               ///< where a link goes
};
std::vector<Span> spans(std::string_view line);

struct Block {
    enum class Kind { Text, Bullet, Number, Table, Code } kind = Kind::Text;
    std::vector<Span> text;         ///< Text, Bullet and Number
    int number = 0;
    std::vector<std::vector<std::vector<Span>>> rows;   ///< of a table; the first one is its head, which may be empty
    std::string code, lang, mode;   ///< "```masl shot" has the language "masl" and the mode "shot"
};

struct Section {
    std::string title;              ///< empty for what stands before the first one
    std::vector<Block> blocks;
    std::string plain;              ///< all its text, for the search
};

struct Page {
    std::string id;                 ///< "40-masl.md"
    std::string title, group, about, file;
    std::vector<Section> sections;
};

Page parse(std::string id, std::string_view text);

/// All pages, in order.
const std::vector<Page>& pages();
/// By id, or nullptr.
const Page* find(std::string_view id) noexcept;

struct Hit {
    std::size_t page = 0u, section = 0u;
    int score = 0;
    std::string excerpt;
};
/// The sections that hold every word of the query, best first.
std::vector<Hit> search(std::string_view query, std::size_t limit = 60u);

} // namespace melovio::manual
