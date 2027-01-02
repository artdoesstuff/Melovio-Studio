#include "Recovery.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace melovio::app {
namespace fs = std::filesystem;

namespace {
std::string readAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}
} // namespace

bool Recovery::lock() {
#ifdef _WIN32
    const HANDLE h = CreateFileW((dir_ / "lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    lock_ = h == INVALID_HANDLE_VALUE ? nullptr : h;
    return lock_ != nullptr;
#else
    lock_ = ::open((dir_ / "lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_ >= 0 && ::flock(lock_, LOCK_EX | LOCK_NB) == 0) return true;
    unlock();
    return false;
#endif
}

void Recovery::unlock() {
#ifdef _WIN32
    if (lock_) CloseHandle(lock_);
    lock_ = nullptr;
#else
    if (lock_ >= 0) ::close(lock_);
    lock_ = -1;
#endif
}

Recovery::Recovery(const fs::path& folder) {
    if (folder.empty()) return;
    std::error_code ec;
    fs::path empty;
    // A folder with lost work comes first, else the first one that no other Studio holds.
    for (int i = 1; i <= 16 && !found_; ++i) {
        dir_ = folder / std::to_string(i);
        const bool there = fs::exists(dir_, ec);
        if (!there && !empty.empty()) continue;
        fs::create_directories(dir_, ec);
        if (!lock()) continue;
        found_ = fs::exists(dir_ / "song.mvp", ec) || !work().empty();
        if (found_) return;
        if (empty.empty()) empty = dir_;
        unlock();
    }
    dir_ = empty;
    if (!dir_.empty() && !lock()) dir_.clear();
}

Recovery::~Recovery() { unlock(); }

std::string Recovery::song() const {
    if (dir_.empty()) return {};
    const auto name = (dir_ / "song.mvp").u8string();
    return {name.begin(), name.end()};
}

Recovery::Work Recovery::work() const {
    Work w;
    std::error_code ec;
    if (dir_.empty()) return w;
    for (int i = 0; fs::exists(dir_ / ("script" + std::to_string(i)), ec); ++i) {
        const std::string all = readAll(dir_ / ("script" + std::to_string(i)));
        const auto line = all.find('\n');
        if (line == std::string::npos || line == 0u) continue;
        w.scripts.push_back({all.substr(1u, line - 1u), all.substr(line + 1u), all[0] == '*'});
    }
    w.graph = readAll(dir_ / "graph");
    return w;
}

void Recovery::keep(const Work& w) {
    if (dir_.empty()) return;
    used_ = true;
    std::error_code ec;
    std::size_t i = 0u;
    for (; i < w.scripts.size(); ++i) {
        const auto& s = w.scripts[i];
        std::ofstream(dir_ / ("script" + std::to_string(i)), std::ios::binary) << (s.entry ? '*' : ' ') << s.title << '\n' << s.text;
    }
    while (fs::remove(dir_ / ("script" + std::to_string(i)), ec)) ++i;
    if (w.graph.empty()) fs::remove(dir_ / "graph", ec);
    else std::ofstream(dir_ / "graph", std::ios::binary) << w.graph;
}

void Recovery::clear() {
    found_ = false;
    if (!used_ || dir_.empty()) return;
    std::error_code ec;
    fs::remove(dir_ / "song.mvp", ec);
    keep({});
    used_ = false;
}

} // namespace melovio::app
