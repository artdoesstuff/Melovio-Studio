#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace melovio::app {

/// What Studio remembers between two starts, as a text file with one `name = value` per line.
class Settings {
public:
    /// An empty path keeps everything in memory.
    explicit Settings(std::filesystem::path file = {});

    std::string text(const std::string& name, const std::string& otherwise = "") const;
    float number(const std::string& name, float otherwise) const;
    bool flag(const std::string& name, bool otherwise) const;
    void set(const std::string& name, const std::string& value);
    void set(const std::string& name, float value);
    void set(const std::string& name, bool value);

    /// Projects, the last one first.
    const std::vector<std::string>& recent() const noexcept { return recent_; }
    void opened(const std::string& project);
    void forget(const std::string& project);

    /// Writes the file if something has changed. Call it now and then, and at the end.
    void save();
    std::filesystem::path folder() const { return file_.parent_path(); }

private:
    static constexpr std::size_t kRecent = 12u;
    std::filesystem::path file_;
    std::map<std::string, std::string> values_;
    std::vector<std::string> recent_;
    bool changed_ = false;
};

} // namespace melovio::app
