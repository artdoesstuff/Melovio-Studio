#include "Settings.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace melovio::app {

namespace {
std::string escaped(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out;
}
std::string plain(const std::string& s) {
    std::string out;
    for (std::size_t i = 0u; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1u == s.size()) { out += s[i]; continue; }
        ++i;
        out += s[i] == 'n' ? '\n' : s[i] == 'r' ? '\r' : s[i];
    }
    return out;
}
} // namespace

Settings::Settings(std::filesystem::path file) : file_(std::move(file)) {
    std::ifstream in(file_, std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto at = line.find(" = ");
        if (at == std::string::npos || line.front() == '#') continue;
        const std::string name = line.substr(0u, at), value = plain(line.substr(at + 3u));
        if (name != "recent") values_[name] = value;
        else if (recent_.size() < kRecent) recent_.push_back(value);
    }
}

std::string Settings::text(const std::string& name, const std::string& otherwise) const {
    const auto it = values_.find(name);
    return it == values_.end() ? otherwise : it->second;
}
float Settings::number(const std::string& name, float otherwise) const {
    const std::string s = text(name);
    std::istringstream in(s);
    in.imbue(std::locale::classic());
    float v = 0.0f;
    return in >> v ? v : otherwise;
}
bool Settings::flag(const std::string& name, bool otherwise) const {
    const std::string s = text(name);
    return s.empty() ? otherwise : s == "yes";
}

void Settings::set(const std::string& name, const std::string& value) {
    auto& v = values_[name];
    if (v == value) return;
    v = value;
    changed_ = true;
}
void Settings::set(const std::string& name, float value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << value;
    set(name, out.str());
}
void Settings::set(const std::string& name, bool value) { set(name, std::string(value ? "yes" : "no")); }

void Settings::opened(const std::string& project) {
    if (!recent_.empty() && recent_.front() == project) return;
    std::erase(recent_, project);
    recent_.insert(recent_.begin(), project);
    if (recent_.size() > kRecent) recent_.resize(kRecent);
    changed_ = true;
}
void Settings::forget(const std::string& project) { changed_ = std::erase(recent_, project) > 0u || changed_; }

void Settings::save() {
    if (!changed_ || file_.empty()) return;
    changed_ = false;
    std::error_code ec;
    std::filesystem::create_directories(file_.parent_path(), ec);
    const std::filesystem::path fresh = file_.string() + ".new";
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out << "# What Melovio Studio remembers. Delete this file to start afresh.\n";
        for (const auto& [name, value] : values_) out << name << " = " << escaped(value) << "\n";
        for (const auto& r : recent_) out << "recent = " << escaped(r) << "\n";
        if (!out.flush()) return;
    }
    std::filesystem::rename(fresh, file_, ec);      // never half a file
}

} // namespace melovio::app
