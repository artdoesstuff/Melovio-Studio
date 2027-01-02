#include "DslDocs.hpp"

#include "Widgets.hpp"
#include "../app/Theme.hpp"
#include "../state/Manual.hpp"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace melovio::ui {

namespace {

using manual::Block;
using manual::Span;
using Insert = std::function<void(const char*)>;

/// Where a reader is.
struct Reader {
    std::size_t page = 0u;
    int go_to = -1;                 ///< section to scroll to
    int settle = 0;                 ///< frames to go on scrolling there, as boxes get their height a frame later
    bool reveal = true;             ///< scroll the list of pages to this one
    int lang = -1;                  ///< of the last frame
    std::string_view insert;        ///< language of the file that examples can be put into
    std::vector<std::pair<std::size_t, float>> back;
    float scroll = 0.0f;
    float restore = -1.0f;
    std::string shown_query;
    std::vector<manual::Hit> hits;
    bool results = false;           ///< the search is in front of the page
};

std::size_t pageIndex(std::string_view id) {
    const auto& all = manual::pages();
    for (std::size_t i = 0u; i < all.size(); ++i) if (all[i].id == id) return i;
    return 0u;
}

const char* pageFor(DslDocLang lang) {
    switch (lang) {
        case DslDocLang::WauvioScore: return "20-score.md";
        case DslDocLang::Mssl:        return "44-mssl.md";
        case DslDocLang::MsObj3D:     return "45-msobj.md";
        case DslDocLang::MsScene3D:   return "46-msscene.md";
        case DslDocLang::MsVsm:       return "47-nodes.md";
        case DslDocLang::Theme:       return "50-themes.md";
        case DslDocLang::Masl:
        default:                      return "40-masl.md";
    }
}

/// What the examples of this language are marked with in the pages.
std::string_view fence(DslDocLang lang) {
    switch (lang) {
        case DslDocLang::WauvioScore: return "wscore";
        case DslDocLang::Mssl:        return "mssl";
        case DslDocLang::MsObj3D:     return "msobj";
        case DslDocLang::MsScene3D:   return "msscene";
        case DslDocLang::Theme:       return "mstyle";
        case DslDocLang::MsVsm:       return "";
        case DslDocLang::Masl:
        default:                      return "masl";
    }
}

void visit(Reader& r, std::size_t page, int section = -1) {
    if (page != r.page || r.results) {
        r.back.emplace_back(r.page, r.scroll);
        if (r.back.size() > 50u) r.back.erase(r.back.begin());
    }
    r.page = page;
    r.go_to = std::max(section, 0);
    r.settle = 3;
    r.reveal = true;
    r.results = false;
}

/// Where the next word of a string ends. Japanese and emoji have no spaces, so they may break after every letter.
std::size_t wordEnd(std::string_view s, std::size_t at) {
    if (s[at] == ' ') return at + 1u;
    std::size_t i = at;
    while (i < s.size() && s[i] != ' ') {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0xE2u) { ++i; continue; }
        if (i > at) break;
        i += c >= 0xF0u ? 4u : 3u;
        while (i + 2u < s.size() && (s.compare(i, 3u, "\xEF\xB8\x8F") == 0 || s.compare(i, 3u, "\xE2\x80\x8D") == 0 || s.compare(i, 3u, "\xE3\x83\xBC") == 0)) i += 3u;
        break;
    }
    return std::min(i, s.size());
}

/// Text with **bold**, `code` and links in it, which breaks into lines at `width`.
void richText(const std::vector<Span>& spans, float width, Reader& r) {
    if (spans.empty()) { ImGui::Dummy(ImVec2(1.0f, ImGui::GetTextLineHeight())); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float line = ImGui::GetTextLineHeight() + 4.0f;
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 code = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe);
    const ImU32 link = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentBlue);
    const ImU32 chip = skin32(35, 38, 47, 255);
    ImFont* mono = melovio::app::codeFont();
    float x = 0.0f, y = 0.0f, widest = 0.0f;
    const Span* clicked = nullptr;
    for (const auto& s : spans) {
        const bool is_code = s.kind == Span::Kind::Code, is_link = s.kind == Span::Kind::Link;
        if (is_code) ImGui::PushFont(mono);
        const ImU32 color = is_code ? code : is_link ? link : text;
        for (std::size_t at = 0u; at < s.text.size();) {
            const std::size_t end = is_code && ImGui::CalcTextSize(s.text.c_str()).x < width ? s.text.size() : wordEnd(s.text, at);     // short code stays in one piece
            const char* a = s.text.data() + at;
            const char* b = s.text.data() + end;
            at = end;
            const bool space = b - a == 1 && *a == ' ';
            const float w = ImGui::CalcTextSize(a, b).x + (is_code ? 2.0f : 0.0f);
            if (!space && x > 0.0f && x + w > width) { x = 0.0f; y += line; }
            if (space && x == 0.0f) continue;
            const ImVec2 p(origin.x + x, origin.y + y);
            if (ImGui::IsRectVisible(p, ImVec2(p.x + w, p.y + line))) {
                if (is_code) dl->AddRectFilled(ImVec2(p.x - 1.0f, p.y - 1.0f), ImVec2(p.x + w, p.y + line - 2.0f), chip, 3.0f);
                dl->AddText(p, color, a, b);
                if (s.kind == Span::Kind::Bold) dl->AddText(ImVec2(p.x + 0.6f, p.y), color, a, b);
                if (is_link) {
                    dl->AddLine(ImVec2(p.x, p.y + line - 4.0f), ImVec2(p.x + w, p.y + line - 4.0f), link);
                    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(p, ImVec2(p.x + w, p.y + line))) {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) clicked = &s;
                    }
                }
            }
            x += w;
            widest = std::max(widest, x);
        }
        if (is_code) ImGui::PopFont();
    }
    ImGui::Dummy(ImVec2(widest, y + line));
    if (clicked && manual::find(clicked->page)) visit(r, pageIndex(clicked->page));
}

void codeBlock(const Block& b, const Reader& r, const Insert& on_insert) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, skin4(0.055f, 0.059f, 0.075f, 1.0f));
    ImGui::PushFont(melovio::app::codeFont());
    ImGui::BeginChild("##code", ImVec2(-1.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::TextUnformatted(b.code.c_str(), b.code.c_str() + b.code.size());
    ImGui::EndChild();
    ImGui::PopFont();
    ImGui::PopStyleColor();
    if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(b.code.c_str());
    if (on_insert && b.lang == r.insert) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Insert")) on_insert(b.code.c_str());
        hint("Puts it into the open file, at the cursor.");
    }
}

void table(const Block& b, Reader& r) {
    const int columns = static_cast<int>(b.rows.front().size());
    const bool head = std::any_of(b.rows[0].begin(), b.rows[0].end(), [](const auto& c) { return !c.empty(); });
    if (!ImGui::BeginTable("##table", columns, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_RowBg)) return;
    // As wide as what is in them, within reason.
    for (int c = 0; c < columns; ++c) {
        std::size_t longest = 6u;
        for (const auto& row : b.rows) {
            if (static_cast<std::size_t>(c) >= row.size()) continue;
            std::size_t n = 0u;
            for (const auto& s : row[static_cast<std::size_t>(c)]) n += s.text.size();
            longest = std::max(longest, n);
        }
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch, static_cast<float>(std::clamp<std::size_t>(longest, 12u, 44u)));
    }
    for (std::size_t i = head ? 0u : 1u; i < b.rows.size(); ++i) {
        ImGui::TableNextRow();
        if (i == 0u) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        for (std::size_t c = 0u; c < b.rows[i].size() && c < static_cast<std::size_t>(columns); ++c) {
            ImGui::TableSetColumnIndex(static_cast<int>(c));
            richText(b.rows[i][c], ImGui::GetContentRegionAvail().x, r);
        }
        if (i == 0u) ImGui::PopStyleColor();
    }
    ImGui::EndTable();
}

void showPage(Reader& r, const Insert& on_insert) {
    const auto& page = manual::pages()[r.page];
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.45f);
    ImGui::TextWrapped("%s", page.title.c_str());
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", page.about.c_str());
    ImGui::PopStyleColor();
    const int go_to = r.go_to;
    const float restore = r.restore;
    if (--r.settle <= 0) { r.go_to = -1; r.restore = -1.0f; }
    int id = 0;
    for (std::size_t i = 0u; i < page.sections.size(); ++i) {
        const auto& section = page.sections[i];
        ImGui::Dummy(ImVec2(1.0f, ImGui::GetTextLineHeight() * 0.5f));
        if (go_to > 0 && go_to == static_cast<int>(i)) ImGui::SetScrollHereY(0.0f);
        if (!section.title.empty()) {
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.15f);
            ImGui::PushStyleColor(ImGuiCol_Text, melovio::app::palette::kAccentPrimary);
            ImGui::TextWrapped("%s", section.title.c_str());
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }
        for (const auto& b : section.blocks) {
            ImGui::PushID(id++);
            switch (b.kind) {
                case Block::Kind::Text: richText(b.text, ImGui::GetContentRegionAvail().x, r); break;
                case Block::Kind::Bullet:
                case Block::Kind::Number: {
                    const float indent = ImGui::GetFontSize() * 1.4f;
                    if (b.kind == Block::Kind::Number) ImGui::Text("%d.", b.number);
                    else ImGui::TextUnformatted("\xE2\x80\xA2");
                    ImGui::SameLine(indent + ImGui::GetStyle().WindowPadding.x);
                    richText(b.text, ImGui::GetContentRegionAvail().x, r);
                    break;
                }
                case Block::Kind::Table: table(b, r); break;
                case Block::Kind::Code: codeBlock(b, r, on_insert); break;
            }
            ImGui::PopID();
        }
    }
    // The page before and the page after.
    ImGui::Spacing();
    ImGui::Separator();
    const auto& all = manual::pages();
    if (r.page + 1u < all.size() && ImGui::Button(("Next: " + all[r.page + 1u].title).c_str())) visit(r, r.page + 1u);
    if (restore >= 0.0f) ImGui::SetScrollY(restore);
    else if (go_to == 0) ImGui::SetScrollY(0.0f);
    r.scroll = ImGui::GetScrollY();
}

void showResults(Reader& r, const std::string& query) {
    if (query != r.shown_query) {
        r.shown_query = query;
        r.hits = manual::search(query);
        ImGui::SetScrollY(0.0f);
    }
    if (r.hits.empty()) { ImGui::TextWrapped("Nothing found for \"%s\". Try a single word.", query.c_str()); return; }
    std::size_t page = ~std::size_t{0};
    const auto hits = r.hits;
    for (std::size_t i = 0u; i < hits.size(); ++i) {
        const auto& h = hits[i];
        const auto& p = manual::pages()[h.page];
        const auto& s = p.sections[h.section];
        ImGui::PushID(static_cast<int>(i));
        const std::string name = s.title.empty() ? p.title : s.title;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float wide = ImGui::GetContentRegionAvail().x, pad = 5.0f, row = ImGui::GetTextLineHeight();
        const float about = ImGui::CalcTextSize(h.excerpt.c_str(), nullptr, false, wide - pad * 2.0f).y;
        if (ImGui::Selectable("##hit", false, 0, ImVec2(0.0f, row + about + pad * 2.0f + 2.0f))) { page = h.page; visit(r, h.page, static_cast<int>(h.section)); }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddText(ImVec2(at.x + pad, at.y + pad), ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary), name.c_str());
        const float x = at.x + pad + ImGui::CalcTextSize(name.c_str()).x + 10.0f;
        if (!s.title.empty()) dl->AddText(ImVec2(x, at.y + pad), ImGui::GetColorU32(ImGuiCol_TextDisabled), p.title.c_str());
        dl->AddText(nullptr, 0.0f, ImVec2(at.x + pad, at.y + pad + row + 2.0f), ImGui::GetColorU32(ImGuiCol_Text), h.excerpt.c_str(), nullptr, wide - pad * 2.0f);
        ImGui::PopID();
        if (page != ~std::size_t{0}) break;
    }
}

/// A page in a list.
bool pageRow(std::size_t i, bool chosen) {
    const auto& p = manual::pages()[i];
    const bool pressed = ImGui::Selectable((p.title + "##" + p.id).c_str(), chosen);
    hint(p.about.c_str());
    return pressed;
}

void searchField(Reader& r, std::string& query) {
    if (inputText("##find", query, "Search the documentation")) r.results = query.find_first_not_of(' ') != std::string::npos;
    if (ImGui::IsItemActivated() && query.find_first_not_of(' ') != std::string::npos) r.results = true;
}

void backButton(Reader& r) {
    ImGui::BeginDisabled(r.back.empty());
    if (ImGui::Button("Back") && !r.back.empty()) {
        const auto [page, scroll] = r.back.back();
        r.back.pop_back();
        r.page = page;
        r.restore = scroll;
        r.go_to = -1;
        r.settle = 3;
        r.reveal = true;
        r.results = false;
    }
    ImGui::EndDisabled();
}

void content(Reader& r, std::string& query, const Insert& on_insert) {
    ImGui::BeginChild("##content", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding);
    if (r.results) showResults(r, query);
    else showPage(r, on_insert);
    ImGui::EndChild();
}

/// Everything in one column, for the room beside an editor.
void renderNarrow(const char* id, Reader& r, ImVec2 size, std::string& query, const Insert& on_insert) {
    ImGui::BeginChild(id, size, ImGuiChildFlags_Borders);
    backButton(r);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    const auto& all = manual::pages();
    if (ImGui::BeginCombo("##page", all[r.page].title.c_str(), ImGuiComboFlags_HeightLargest)) {
        const std::string* group = nullptr;
        for (std::size_t i = 0u; i < all.size(); ++i) {
            if (!group || *group != all[i].group) { ImGui::SeparatorText(all[i].group.c_str()); group = &all[i].group; }
            if (pageRow(i, i == r.page)) visit(r, i);
        }
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(-1.0f);
    searchField(r, query);
    content(r, query, on_insert);
    ImGui::EndChild();
}

/// The pages on the left, the page on the right.
void renderWide(const char* id, Reader& r, ImVec2 size, std::string& query, const Insert& on_insert) {
    ImGui::BeginChild(id, size);
    const float em = ImGui::GetFontSize();
    ImGui::BeginChild("##contents", ImVec2(std::clamp(size.x * 0.29f, em * 13.0f, em * 21.0f), 0.0f), ImGuiChildFlags_Borders);
    backButton(r);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    searchField(r, query);
    ImGui::BeginChild("##pages");
    const auto& all = manual::pages();
    const std::string* group = nullptr;
    for (std::size_t i = 0u; i < all.size(); ++i) {
        if (!group || *group != all[i].group) { ImGui::SeparatorText(all[i].group.c_str()); group = &all[i].group; }
        const bool open = i == r.page && !r.results;
        if (pageRow(i, open)) { visit(r, i); r.reveal = false; }
        if (!open) continue;
        if (std::exchange(r.reveal, false)) ImGui::SetScrollHereY(0.2f);
        ImGui::Indent(em);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        for (std::size_t s = 0u; s < all[i].sections.size(); ++s) {
            if (all[i].sections[s].title.empty()) continue;
            if (ImGui::Selectable((all[i].sections[s].title + "##s" + std::to_string(s)).c_str())) { r.go_to = static_cast<int>(s); r.settle = 3; }
        }
        ImGui::PopStyleColor();
        ImGui::Unindent(em);
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::SameLine();
    content(r, query, on_insert);
    ImGui::EndChild();
}

struct Window {
    bool open = false, focus = false;
    Reader reader;
    std::string query;
};
Window& window() {
    static Window w;
    return w;
}

} // namespace

void renderUnifiedDslDocs(const char* id, DslDocLang& active_lang, ImVec2 size, std::string& search_filter, Insert on_insert) {
    static std::unordered_map<ImGuiID, Reader> readers;
    Reader& r = readers[ImGui::GetID(id)];
    if (const int lang = static_cast<int>(active_lang); lang != r.lang) {
        r.lang = lang;
        r.insert = fence(active_lang);
        visit(r, pageIndex(pageFor(active_lang)));
    }
    if (size.x > ImGui::GetFontSize() * 52.0f) renderWide(id, r, size, search_filter, on_insert);
    else renderNarrow(id, r, size, search_filter, on_insert);
}

void renderDslDocs(const char* id, DslDocLang lang, ImVec2 size, std::string& search_filter, Insert on_insert) {
    renderUnifiedDslDocs(id, lang, size, search_filter, std::move(on_insert));
}

void openManual(const char* page) {
    auto& w = window();
    w.open = w.focus = true;
    if (page) visit(w.reader, pageIndex(page));
}

void renderManualWindow() {
    auto& w = window();
    if (!w.open) return;
    const float em = ImGui::GetFontSize();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(std::min(em * 66.0f, vp->WorkSize.x * 0.92f), std::min(em * 46.0f, vp->WorkSize.y * 0.9f)), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(vp->GetWorkCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (std::exchange(w.focus, false)) ImGui::SetNextWindowFocus();
    if (ImGui::Begin("Documentation", &w.open, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        const ImVec2 room = ImGui::GetContentRegionAvail();
        if (room.x > em * 44.0f) renderWide("##manual", w.reader, room, w.query, nullptr);
        else renderNarrow("##manual", w.reader, room, w.query, nullptr);
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape) &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) w.open = false;
    }
    ImGui::End();
}

} // namespace melovio::ui
