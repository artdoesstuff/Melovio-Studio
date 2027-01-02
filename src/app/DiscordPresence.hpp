#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace melovio::app {

/// Shows in Discord that Studio is open. It talks to the Discord app on this computer and to nothing else; without one
/// running it does nothing. The application ID is public: it only tells Discord the name and the picture to show.
class DiscordPresence {
public:
    static constexpr const char* kApplicationId = "1588681720696275087";

    struct Activity {
        std::string details;        ///< first line, such as "Writing a score"
        std::string state;          ///< second line, such as the project's name
        std::int64_t since = 0;     ///< seconds since 1970; 0 shows no time
        bool operator==(const Activity&) const = default;
    };
    enum class Status { Off, Searching, Connected };

    DiscordPresence() = default;
    ~DiscordPresence() { stop(); }
    DiscordPresence(const DiscordPresence&) = delete;
    DiscordPresence& operator=(const DiscordPresence&) = delete;

    /// Cheap enough for every frame: only changes are sent, at most one in a few seconds.
    void show(const Activity& activity);
    /// Takes the line away from the profile and ends the connection.
    void stop();
    Status status() const noexcept { return status_.load(std::memory_order_relaxed); }

    static std::string activityJson(const Activity& activity, std::int64_t process, int number);

private:
    void run();

    std::thread thread_;
    std::mutex mtx_;
    std::condition_variable cv_;
    Activity wanted_;
    bool changed_ = false;
    bool stop_ = false;
    std::atomic<Status> status_{Status::Off};
};

} // namespace melovio::app
