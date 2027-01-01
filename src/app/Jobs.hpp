#pragma once

#include <chrono>
#include <exception>
#include <functional>
#include <future>
#include <string>
#include <utility>
#include <vector>

namespace melovio::app {

/// Long work off the interface thread. `work` runs on a thread of its own and must not touch the project; it returns what is
/// to be done with the result, and that part runs in poll(), on the interface thread.
class Jobs {
public:
    using Then = std::function<void()>;

    /// `what` is shown while the work runs, and names it for busy(). Only one job of a name runs at a time.
    bool start(std::string what, std::function<Then()> work, std::function<void(const std::string&)> failed) {
        if (busy(what)) return false;
        running_.push_back({std::move(what), std::async(std::launch::async, [work = std::move(work), failed = std::move(failed)]() -> Then {
            std::string error;
            try {
                return work();
            } catch (const std::exception& e) {
                error = e.what();
            } catch (...) {
                error = "Something went wrong.";
            }
            return [failed, error] { if (failed) failed(error); };
        })});
        return true;
    }

    void poll() {
        std::vector<Then> done;
        for (std::size_t i = 0u; i < running_.size();) {
            if (running_[i].result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { ++i; continue; }
            done.push_back(running_[i].result.get());
            running_.erase(running_.begin() + static_cast<std::ptrdiff_t>(i));
        }
        for (auto& then : done) if (then) then();
    }

    bool busy(const std::string& what) const {
        for (const auto& j : running_) if (j.what == what) return true;
        return false;
    }
    bool idle() const noexcept { return running_.empty(); }
    std::string summary() const {
        std::string s;
        for (const auto& j : running_) s += (s.empty() ? "" : ", ") + j.what;
        return s;
    }

private:
    struct Running {
        std::string what;
        std::future<Then> result;   ///< its destructor waits, so no job outlives the window
    };
    std::vector<Running> running_;
};

} // namespace melovio::app
