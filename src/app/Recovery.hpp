#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace melovio::app {

/// Work that has no file of its own yet, kept for the case that Studio or the computer stops. Every running Studio holds a
/// folder of its own; the lock on it goes away with the program, so what lies in a folder without a lock was lost.
class Recovery {
public:
    struct Script {
        std::string title, text;
        bool entry = false;             ///< The script that the stage plays
    };
    struct Work {
        std::vector<Script> scripts;
        std::string graph;              ///< NodeGraphView::snapshot()
        bool empty() const noexcept { return scripts.empty() && graph.empty(); }
    };

    explicit Recovery(const std::filesystem::path& folder);
    ~Recovery();
    Recovery(const Recovery&) = delete;
    Recovery& operator=(const Recovery&) = delete;

    /// Something was left by a Studio that didn't end well.
    bool found() const noexcept { return found_; }
    /// Empty when there is no place to write.
    std::string song() const;
    Work work() const;
    void keep(const Work& work);
    /// It was brought back; its files stay until it is saved.
    void release() noexcept { found_ = false; }
    /// Nothing is unsaved anymore.
    void clear();

private:
    bool lock();
    void unlock();

    std::filesystem::path dir_;
    bool found_ = false;
    bool used_ = true;
#ifdef _WIN32
    void* lock_ = nullptr;
#else
    int lock_ = -1;
#endif
};

} // namespace melovio::app
