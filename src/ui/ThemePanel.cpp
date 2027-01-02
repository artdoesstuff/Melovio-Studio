#include "ThemePanel.hpp"

#include "Widgets.hpp"

#include "../app/Theme.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <fstream>

namespace melovio::ui {

namespace fs = std::filesystem;
using melovio::theme::Theme;
using melovio::theme::Token;

namespace {
const melovio::app::FileFilters kThemeFiles{{"Melovio Theme", "mtheme;mstyle"}};
const melovio::app::FileFilters kPackage{{"Melovio Theme", "mtheme"}};
constexpr std::size_t kMostText = 1u << 20u;

std::string utf8(const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }
fs::path pathOf(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lowerEnding(const fs::path& p) {
    std::string e = utf8(p.extension());
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

/// A name that every system allows for a file.
std::string fileSafe(const std::string& name) {
    std::string out;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        out += u < 32u || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos ? '-' : c;
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    while (!out.empty() && (out.front() == '.' || out.front() == ' ')) out.erase(out.begin());
    return out.empty() ? "My theme" : out.substr(0u, 80u);
}
} // namespace

ThemePanel::ThemePanel(melovio::app::Studio& studio, melovio::app::Settings& settings, fs::path folder)
    : studio_(studio), settings_(settings), folder_(std::move(folder)) {
    rescan();
}

void ThemePanel::rescan() {
    choices_.clear();
    for (const auto& t : melovio::theme::builtIn()) choices_.push_back({t.name, "built-in:" + t.name});
    std::error_code ec;
    std::vector<Choice> found;
    for (fs::recursive_directory_iterator it(folder_, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (it.depth() >= 2) it.disable_recursion_pending();
        const std::string ending = lowerEnding(it->path());
        if ((ending == ".mtheme" || ending == ".mstyle") && found.size() < 200u) found.push_back({utf8(it->path().stem()), "file:" + utf8(it->path())});
    }
    std::sort(found.begin(), found.end(), [](const Choice& a, const Choice& b) { return a.name < b.name; });
    choices_.insert(choices_.end(), found.begin(), found.end());
}

bool ThemePanel::use(std::shared_ptr<const Theme> theme, const std::string& key) {
    theme_ = std::move(theme);
    melovio::app::useTheme(theme_);
    key_ = key;
    settings_.set("theme", key);
    error_.clear();
    error_line_ = 0;
    return true;
}

void ThemePanel::choose(const Choice& c) {
    if (write_at_ >= 0.0) { write_at_ = 0.0; poll(); }
    if (c.key.rfind("built-in:", 0) == 0) {
        for (const auto& t : melovio::theme::builtIn()) {
            if (t.name != c.key.substr(9u)) continue;
            file_.clear();
            editable_ = false;
            text_ = t.source;
            editor_.resetViewState();
            use(std::make_shared<Theme>(t), c.key);
        }
        return;
    }
    const fs::path path = pathOf(c.key.substr(std::min<std::size_t>(5u, c.key.size())));
    auto r = melovio::theme::load(path);
    const bool editable = lowerEnding(path) == ".mstyle";
    if (!r.ok && !editable) {
        studio_.complain("The theme " + utf8(path.filename()) + " can't be used: " + r.error);
        return;
    }
    // A text with a mistake opens in the editor; the look stays as it is until the mistake is gone.
    file_ = path;
    editable_ = editable;
    std::error_code ec;
    seen_ = fs::last_write_time(file_, ec);
    text_ = r.theme.source;
    if (editable) {
        std::ifstream in(path, std::ios::binary);
        text_.assign(std::istreambuf_iterator<char>(in), {});
        if (text_.size() > kMostText) text_.clear();
    }
    if (c.key == key_) editor_.reload();
    else editor_.resetViewState();
    if (r.ok) use(std::make_shared<Theme>(std::move(r.theme)), c.key);
    else {
        key_ = c.key;
        error_ = r.error;
        error_line_ = r.line;
        studio_.complain(utf8(path.filename()) + ": " + r.error);
    }
}

void ThemePanel::start(bool safe) {
    const std::string key = settings_.text("theme");
    if (safe || key.empty()) {
        choose(choices_.front());
        if (!key.empty()) settings_.set("theme", key);
        return;
    }
    choose(choices_.front());
    choose({"", key});
    if (key.rfind("file:", 0) == 0 && key_ != key) settings_.set("theme", key);      // the file may be back next time
}

void ThemePanel::reset() {
    choose(choices_.front());
    studio_.say("Back to Studio's own look.");
}

void ThemePanel::openFile(const fs::path& path) {
    const std::string ending = lowerEnding(path);
    if (ending == ".mstyle") { choose({"", "file:" + utf8(path)}); rescan(); return; }
    const auto r = melovio::theme::load(path);
    if (!r.ok) { studio_.complain("The theme " + utf8(path.filename()) + " can't be used: " + r.error); return; }
    std::error_code ec;
    fs::create_directories(folder_, ec);
    const fs::path kept = folder_ / pathOf(fileSafe(r.theme.name) + ".mtheme");
    if (!fs::equivalent(path, kept, ec)) {
        ec.clear();
        fs::copy_file(path, kept, fs::copy_options::overwrite_existing, ec);
    } else ec.clear();
    rescan();
    choose({r.theme.name, "file:" + utf8(ec ? path : kept)});
    studio_.say("Theme: " + r.theme.name + (r.theme.author.empty() ? "" : " by " + r.theme.author));
}

bool ThemePanel::reload(bool tell) {
    auto r = melovio::theme::load(file_);
    if (!r.ok) {
        error_ = r.error;
        error_line_ = r.line;
        if (tell) studio_.complain(utf8(file_.filename()) + ": " + r.error);
        return false;
    }
    return use(std::make_shared<Theme>(std::move(r.theme)), key_);
}

void ThemePanel::poll() {
    if (file_.empty() || !editable_) return;
    const double now = ImGui::GetTime();
    std::error_code ec;
    if (write_at_ >= 0.0 && now >= write_at_) {
        write_at_ = -1.0;
        const fs::path part = pathOf(utf8(file_) + ".part");
        bool written = false;
        {
            std::ofstream out(part, std::ios::binary);
            written = static_cast<bool>(out << text_) && static_cast<bool>(out.flush());
        }
        if (written) fs::rename(part, file_, ec);
        if (!written || ec) studio_.complain("Could not write " + utf8(file_));
        else reload(false);
        seen_ = fs::last_write_time(file_, ec);
    }
    if (now < next_look_ || write_at_ >= 0.0) return;
    next_look_ = now + 0.5;
    const auto time = fs::last_write_time(file_, ec);
    if (ec || time == seen_) return;
    seen_ = time;       // changed by another program
    std::ifstream in(file_, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    if (text.size() <= kMostText) text_ = std::move(text);
    editor_.reload();
    reload(!open_);
}

void ThemePanel::startNew(const std::string& name, bool copy) {
    std::error_code ec;
    const std::string safe = fileSafe(name);
    fs::path place = folder_ / pathOf(safe);
    for (int i = 2; fs::exists(place, ec) && i < 1000; ++i) place = folder_ / pathOf(safe + " " + std::to_string(i));
    std::string error;
    fs::path file;
    if (copy && theme_) {
        Theme t = *theme_;
        t.source = melovio::theme::setName(std::move(t.source), name);
        t.name = safe;
        file = melovio::theme::unpack(t, place, error);
    } else {
        fs::create_directories(place, ec);
        file = place / pathOf(safe + ".mstyle");
        std::ofstream out(file, std::ios::binary);
        if (!(out << melovio::theme::starterSource(name)) || !out.flush()) error = "the folder can't be written";
    }
    if (!error.empty()) { studio_.complain("Could not make the theme: " + error); return; }
    rescan();
    choose({name, "file:" + utf8(file)});
    open_ = true;
}

void ThemePanel::exportTheme() {
    if (!theme_) return;
    studio_.dialogs.save(kPackage, [this](const std::string& path) {
        std::string error;
        if (melovio::theme::pack(*theme_, pathOf(path), error)) studio_.say("Wrote " + utf8(pathOf(path).filename()) + ". Others open it with File > Open or by dropping it on the window.");
        else studio_.complain("Could not write the theme: " + error);
    }, theme_->name);
}

void ThemePanel::renderMenu() {
    if (ImGui::IsWindowAppearing()) rescan();
    bool files = false;
    int id = 0;
    for (const auto& c : choices_) {
        if (!files && c.key.rfind("file:", 0) == 0) { ImGui::Separator(); files = true; }
        ImGui::PushID(id++);
        if (ImGui::MenuItem(c.name.c_str(), nullptr, c.key == key_)) { choose(c); ImGui::PopID(); break; }
        ImGui::PopID();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Open a theme...")) studio_.dialogs.open(kThemeFiles, [this](const std::string& p) { openFile(pathOf(p)); });
    if (ImGui::MenuItem("Theme editor...")) openEditor();
}

void ThemePanel::renderPicker() {
    if (ImGui::IsWindowAppearing()) rescan();
    std::string shown = theme_ ? theme_->name : "";
    if (ImGui::BeginCombo("Theme", shown.c_str())) {
        int id = 0;
        for (const auto& c : choices_) {
            ImGui::PushID(id++);
            if (ImGui::Selectable(c.name.c_str(), c.key == key_)) { choose(c); ImGui::PopID(); break; }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::Button("Open a theme...")) studio_.dialogs.open(kThemeFiles, [this](const std::string& p) { openFile(pathOf(p)); });
    ImGui::SameLine();
    if (ImGui::Button("Theme editor...")) openEditor();
}

void ThemePanel::openEditor() {
    open_ = true;
    rescan();
}

void ThemePanel::renderColors() {
    ImGui::SetNextItemWidth(-1.0f);
    inputText("##colorsearch", color_search_, "Find a color");
    ImGui::BeginChild("##colors");
    for (std::size_t i = 0u; i < melovio::theme::kTokens; ++i) {
        const auto t = static_cast<Token>(i);
        const std::string name = melovio::theme::tokenName(t), help = melovio::theme::tokenHelp(t);
        if (!color_search_.empty() && !containsNoCase(name, color_search_) && !containsNoCase(help, color_search_)) continue;
        ImVec4 c = melovio::app::themeColor(t);
        ImGui::PushID(static_cast<int>(i));
        const bool changed = ImGui::ColorEdit4("##c", &c.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_AlphaBar);
        ImGui::SameLine();
        ImGui::TextUnformatted(name.c_str());
        hint(help.c_str());
        if (changed) {
            text_ = melovio::theme::setColor(std::move(text_), t, {c.x, c.y, c.z, c.w});
            editor_.reload();
            // Seen at once; the file follows when the mouse is released.
            if (auto r = melovio::theme::parse(text_); r.ok && theme_) {
                r.theme.assets = theme_->assets;
                use(std::make_shared<Theme>(std::move(r.theme)), key_);
            }
            write_at_ = ImGui::GetTime() + 0.4;
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void ThemePanel::render() {
    if (!open_) return;
    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowSize(ImVec2(em * 58.0f, em * 38.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("Theme editor", &open_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return; }
    // The first Escape leaves the text, the next one closes the window.
    const bool writing = std::exchange(was_writing_, ImGui::GetIO().WantTextInput);
    if (!writing && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) open_ = false;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(theme_ ? theme_->name.c_str() : "");
    if (theme_ && !theme_->author.empty()) { ImGui::SameLine(); ImGui::TextDisabled("by %s", theme_->author.c_str()); }
    ImGui::SameLine(0.0f, em);
    const bool ask_new = ImGui::Button("New theme...");
    flow("Edit a copy...");
    const bool ask_copy = ImGui::Button("Edit a copy...");
    hint("Makes a theme of your own that starts as the one in use, with its fonts and pictures.");
    flow("Open...");
    if (ImGui::Button("Open...")) studio_.dialogs.open(kThemeFiles, [this](const std::string& p) { openFile(pathOf(p)); });
    flow("Show the folder");
    ImGui::BeginDisabled(file_.empty());
    if (ImGui::Button("Show the folder")) {
        // Made of this theme's own path, so nothing else can be opened with it.
        std::string url = "file://";
        const std::string folder = file_.parent_path().is_absolute() ? [&] { const auto g = file_.parent_path().generic_u8string(); return std::string(g.begin(), g.end()); }() : "";
        if (!folder.empty() && folder.front() != '/') url += '/';
        for (const unsigned char c : folder) {
            if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == ':') { url += static_cast<char>(c); continue; }
            char hex[4];
            SDL_snprintf(hex, sizeof(hex), "%%%02X", c);
            url += hex;
        }
        if (!SDL_OpenURL(url.c_str())) studio_.complain("The folder is " + folder);
    }
    ImGui::EndDisabled();
    hint("Put fonts, pictures and shaders here, then name them in the text.");
    flow("Export .mtheme...");
    ImGui::BeginDisabled(!error_.empty() || write_at_ >= 0.0);
    if (primaryButton("Export .mtheme...")) exportTheme();
    ImGui::EndDisabled();
    hint("One file with the theme and its fonts and pictures, to share.");

    const auto askName = [&](const char* title, const char* text, bool copy) {
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        ImGui::TextUnformatted(text);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(em * 20.0f);
        const bool enter = inputText("##name", new_name_, "Name", ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::BeginDisabled(new_name_.empty());
        const bool go = primaryButton("Create") || (enter && !new_name_.empty());
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        if (go) { startNew(new_name_, copy); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    };
    if (ask_new) { new_name_ = "My theme"; ImGui::OpenPopup("New theme"); }
    if (ask_copy) { new_name_ = "My " + (theme_ ? theme_->name : std::string("theme")); ImGui::OpenPopup("Edit a copy"); }
    askName("New theme", "What is the theme called?", false);
    askName("Edit a copy", "What is your own one called?", true);

    if (!editable_) ImGui::TextDisabled("This theme can't be changed here. \"Edit a copy\" makes one of your own.");
    else if (!error_.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, kBad); ImGui::TextWrapped("%s", error_.c_str()); ImGui::PopStyleColor(); }
    else if (melovio::app::themeShaderError()[0]) { ImGui::PushStyleColor(ImGuiCol_Text, kBad); ImGui::TextWrapped("%s", melovio::app::themeShaderError()); ImGui::PopStyleColor(); }
    else if (theme_ && !theme_->warnings.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, kWarn); ImGui::TextWrapped("%s", theme_->warnings.front().c_str()); ImGui::PopStyleColor(); }
    else ImGui::TextDisabled("Saved as you type. If the window becomes hard to read, Ctrl+Shift+F12 brings Studio's own look back.");

    const float side = em * 15.0f;
    if (ImGui::BeginTable("##split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, ImGui::GetContentRegionAvail())) {
        ImGui::TableSetupColumn("text", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("colors", ImGuiTableColumnFlags_WidthFixed, side);
        ImGui::TableNextRow(0, ImGui::GetContentRegionAvail().y);
        ImGui::TableNextColumn();
        static const std::vector<std::string> names = [] {
            std::vector<std::string> out;
            for (std::size_t i = 0u; i < melovio::theme::kTokens; ++i) out.emplace_back(melovio::theme::tokenName(static_cast<Token>(i)));
            return out;
        }();
        // Each theme has a text field of its own, so that undoing in one never brings back the text of another.
        ImGui::PushID(key_.c_str());
        if (editor_.render("##ThemeText", text_, ImGui::GetContentRegionAvail(), CodeLanguage::Theme, error_line_, !editable_, names)) write_at_ = ImGui::GetTime() + 0.35;
        ImGui::PopID();
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(!editable_);
        renderColors();
        ImGui::EndDisabled();
        ImGui::EndTable();
    }
    ImGui::End();
}

} // namespace melovio::ui
