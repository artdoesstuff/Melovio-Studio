#include "FileDialogs.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string_view>

namespace melovio::app {

FileDialogs::Request* FileDialogs::prepare(FileFilters filters) const {
    auto* r = new Request{answers_, std::move(filters), {}, {}, {}};
    r->filters.emplace_back("All Files", "*");
    for (const auto& f : r->filters) r->sdl.push_back({f.first.c_str(), f.second.c_str()});
    return r;
}

void FileDialogs::open(FileFilters filters, std::function<void(const std::string&)> then) {
    auto* r = prepare(std::move(filters));
    r->then = [this, then = std::move(then)](const std::vector<std::string>& paths) { remember(paths.front()); then(paths.front()); };
    SDL_ShowOpenFileDialog(&onAnswer, r, window_, r->sdl.data(), static_cast<int>(r->sdl.size()), folder_.empty() ? nullptr : folder_.c_str(), false);
}

void FileDialogs::openMany(FileFilters filters, std::function<void(const std::vector<std::string>&)> then) {
    auto* r = prepare(std::move(filters));
    r->then = [this, then = std::move(then)](const std::vector<std::string>& paths) { remember(paths.front()); then(paths); };
    SDL_ShowOpenFileDialog(&onAnswer, r, window_, r->sdl.data(), static_cast<int>(r->sdl.size()), folder_.empty() ? nullptr : folder_.c_str(), true);
}

void FileDialogs::save(FileFilters filters, std::function<void(const std::string&)> then, std::string name, std::function<void()> cancelled) {
    std::vector<std::string> endings;
    for (const auto& f : filters) {
        for (std::size_t from = 0u; from <= f.second.size();) {
            const auto to = std::min(f.second.find(';', from), f.second.size());
            endings.push_back("." + f.second.substr(from, to - from));
            from = to + 1u;
        }
    }
    auto* r = prepare(std::move(filters));
    r->cancelled = std::move(cancelled);
    r->then = [this, then = std::move(then), endings](const std::vector<std::string>& paths) {
        remember(paths.front());
        std::string ext = std::filesystem::path(paths.front()).extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool known = std::find(endings.begin(), endings.end(), ext) != endings.end();
        then(known ? paths.front() : paths.front() + endings.front());
    };
    std::string start = folder_;
    if (!name.empty()) {
        std::replace_if(name.begin(), name.end(), [](unsigned char c) { return c < 32u || std::string_view("/\\:*?\"<>|").find(static_cast<char>(c)) != std::string_view::npos; }, '_');
        if (std::filesystem::path(name).extension().empty()) name += endings.front();
        if (start.empty()) if (const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS)) start = documents;
        if (!start.empty() && start.back() != '/' && start.back() != '\\') start += '/';
        start += name;
    }
    SDL_ShowSaveFileDialog(&onAnswer, r, window_, r->sdl.data(), static_cast<int>(r->sdl.size()), start.empty() ? nullptr : start.c_str());
}

void FileDialogs::remember(const std::string& file) {
    const auto at = file.find_last_of("/\\");       // as text: a name may hold letters that a path of Windows can't be made from
    if (at != std::string::npos && at > 0u) folder_ = file.substr(0u, at + 1u);
}

void FileDialogs::poll() {
    std::vector<std::function<void()>> ready;
    {
        std::lock_guard<std::mutex> lk(answers_->mtx);
        ready.swap(answers_->ready);
    }
    for (auto& f : ready) f();
}

void SDLCALL FileDialogs::onAnswer(void* userdata, const char* const* files, int) {
    const std::unique_ptr<Request> r(static_cast<Request*>(userdata));
    std::vector<std::string> paths;
    for (int i = 0; files && files[i]; ++i) if (files[i][0]) paths.emplace_back(files[i]);      // some dialogs give an empty name when they are closed with Escape
    std::lock_guard<std::mutex> lk(r->answers->mtx);
    if (!paths.empty()) r->answers->ready.push_back([then = r->then, paths] { then(paths); });
    else if (r->cancelled) r->answers->ready.push_back(r->cancelled);
}

} // namespace melovio::app
