#include "DiscordPresence.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

#ifdef _WIN32
#  include <windows.h>
#else
#  include <cerrno>
#  include <poll.h>
#  include <sys/socket.h>
#  include <sys/un.h>
#  include <unistd.h>
#endif

namespace melovio::app {

namespace {
using namespace std::chrono_literals;

enum Op : std::uint32_t { Handshake = 0u, Frame = 1u, Close = 2u, Ping = 3u, Pong = 4u };

/// The local connection to the Discord app: a pipe on Windows, a socket elsewhere.
class Link {
public:
    ~Link() { close(); }

    bool open() {
        for (int i = 0; i < 10; ++i) {
#ifdef _WIN32
            const std::wstring name = L"\\\\?\\pipe\\discord-ipc-" + std::to_wstring(i);
            pipe_ = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe_ != INVALID_HANDLE_VALUE) return true;
#else
            static constexpr std::array<const char*, 5> kFolders = {"", "app/com.discordapp.Discord/", "app/dev.vencord.Vesktop/",
                                                                    ".flatpak/com.discordapp.Discord/xdg-run/", "snap.discord/"};
            std::string base = "/tmp";
            for (const char* v : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"})
                if (const char* dir = std::getenv(v); dir && dir[0]) { base = dir; break; }
            for (const char* folder : kFolders)
                if (openSocket(base + "/" + folder + "discord-ipc-" + std::to_string(i))) return true;
#endif
        }
        return false;
    }

    bool send(Op op, const std::string& json) {
        std::string data(8u, '\0');
        const auto put = [&](std::size_t at, std::uint32_t v) { for (std::size_t i = 0u; i < 4u; ++i) data[at + i] = static_cast<char>(v >> (8u * i) & 255u); };
        put(0u, op);
        put(4u, static_cast<std::uint32_t>(json.size()));
        data += json;
#ifdef _WIN32
        DWORD done = 0;
        return WriteFile(pipe_, data.data(), static_cast<DWORD>(data.size()), &done, nullptr) && done == data.size();
#else
        for (std::size_t at = 0u; at < data.size();) {
            const ssize_t n = ::send(socket_, data.data() + at, data.size() - at, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            at += static_cast<std::size_t>(n);
        }
        return true;
#endif
    }

    /// Takes one message if there is one. False when the connection is gone.
    bool receive(bool& got, std::uint32_t& op, std::string& json) {
        got = false;
        std::array<char, 2048> part{};
        while (waiting() > 0) {
#ifdef _WIN32
            DWORD n = 0;
            if (!ReadFile(pipe_, part.data(), std::min<DWORD>(static_cast<DWORD>(waiting()), static_cast<DWORD>(part.size())), &n, nullptr) || n == 0) return false;
#else
            const ssize_t n = recv(socket_, part.data(), part.size(), 0);
            if (n <= 0) return false;
#endif
            in_.append(part.data(), static_cast<std::size_t>(n));
            if (in_.size() > 1u << 20u) return false;
        }
        if (waiting() < 0) return false;
        if (in_.size() < 8u) return true;
        const auto number = [&](std::size_t at) {
            std::uint32_t v = 0u;
            for (std::size_t i = 0u; i < 4u; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(in_[at + i])) << (8u * i);
            return v;
        };
        const std::uint32_t size = number(4u);
        if (size > 1u << 20u) return false;
        if (in_.size() < 8u + size) return true;
        op = number(0u);
        json = in_.substr(8u, size);
        in_.erase(0u, 8u + size);
        got = true;
        return true;
    }

    void close() {
#ifdef _WIN32
        if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
#else
        if (socket_ >= 0) ::close(socket_);
        socket_ = -1;
#endif
        in_.clear();
    }

private:
    /// How much can be read at once: 0 = nothing yet, less = the other side is gone.
    long waiting() {
#ifdef _WIN32
        DWORD n = 0;
        return PeekNamedPipe(pipe_, nullptr, 0, nullptr, &n, nullptr) ? static_cast<long>(n) : -1;
#else
        pollfd p{socket_, POLLIN, 0};
        const int r = poll(&p, 1, 0);
        if (r < 0) return errno == EINTR ? 0 : -1;
        if (p.revents & POLLIN) return 1;
        return p.revents & (POLLHUP | POLLERR | POLLNVAL) ? -1 : 0;
#endif
    }

#ifdef _WIN32
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
#else
#  ifndef MSG_NOSIGNAL
    static constexpr int MSG_NOSIGNAL = 0;      // macOS has SO_NOSIGPIPE instead
#  endif
    bool openSocket(const std::string& path) {
        sockaddr_un to{};
        to.sun_family = AF_UNIX;
        if (path.size() >= sizeof(to.sun_path)) return false;
        std::memcpy(to.sun_path, path.c_str(), path.size() + 1u);
        socket_ = socket(AF_UNIX, SOCK_STREAM, 0);
        if (socket_ < 0) return false;
#  ifdef SO_NOSIGPIPE
        const int on = 1;
        setsockopt(socket_, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#  endif
        if (connect(socket_, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0) return true;
        close();
        return false;
    }
    int socket_ = -1;
#endif
    std::string in_;
};

/// Discord wants at least two letters and at most 128 bytes, and no half letters.
std::string fitting(std::string s) {
    if (s.size() > 128u) {
        std::size_t n = 125u;
        while (n > 0u && (static_cast<unsigned char>(s[n]) & 0xC0u) == 0x80u) --n;
        s = s.substr(0u, n) + "...";
    }
    while (!s.empty() && s.size() < 2u) s += ' ';
    return s;
}

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (u < 32u) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", u); out += b; }
        else out += c;
    }
    return out + "\"";
}

std::int64_t processId() {
#ifdef _WIN32
    return static_cast<std::int64_t>(GetCurrentProcessId());
#else
    return static_cast<std::int64_t>(getpid());
#endif
}
} // namespace

std::string DiscordPresence::activityJson(const Activity& a, std::int64_t process, int number) {
    std::string s = "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"" + std::to_string(number) + "\",\"args\":{\"pid\":" + std::to_string(process);
    if (!a.details.empty()) {
        s += ",\"activity\":{\"details\":" + quoted(fitting(a.details));
        if (!a.state.empty()) s += ",\"state\":" + quoted(fitting(a.state));
        if (a.since > 0) s += ",\"timestamps\":{\"start\":" + std::to_string(a.since) + "}";
        s += ",\"assets\":{\"large_image\":\"melovio\",\"large_text\":\"Melovio Studio\"}}";
    }
    return s + "}}";        // without an activity, Discord takes the line away
}

void DiscordPresence::show(const Activity& activity) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (thread_.joinable() && activity == wanted_) return;
        wanted_ = activity;
        changed_ = true;
    }
    if (thread_.joinable()) { cv_.notify_all(); return; }
    stop_ = false;
    status_ = Status::Searching;
    thread_ = std::thread(&DiscordPresence::run, this);
}

void DiscordPresence::stop() {
    if (!thread_.joinable()) return;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        stop_ = true;
    }
    cv_.notify_all();
    thread_.join();
    status_ = Status::Off;
}

void DiscordPresence::run() {
    int number = 0;
    std::unique_lock<std::mutex> lk(mtx_);
    while (!stop_) {
        lk.unlock();
        Link link;
        bool alive = link.open() && link.send(Handshake, std::string("{\"v\":1,\"client_id\":\"") + kApplicationId + "\"}");
        bool ready = false;
        auto last = std::chrono::steady_clock::now() - 1h;
        lk.lock();
        while (alive && !stop_) {
            lk.unlock();
            bool got = false;
            std::uint32_t op = 0u;
            std::string json;
            alive = link.receive(got, op, json);
            if (alive && got) {
                if (op == Close) alive = false;
                else if (op == Ping) alive = link.send(Pong, json);
                else if (json.find("\"READY\"") != std::string::npos) { ready = true; status_ = Status::Connected; }
            }
            lk.lock();
            // Discord takes five changes in twenty seconds.
            if (alive && ready && changed_ && std::chrono::steady_clock::now() - last >= 4s) {
                const Activity now = wanted_;
                changed_ = false;
                lk.unlock();
                alive = link.send(Frame, activityJson(now, processId(), ++number));
                last = std::chrono::steady_clock::now();
                lk.lock();
            }
            if (!got) cv_.wait_for(lk, 250ms, [this] { return stop_; });
        }
        if (stop_ && alive && ready) link.send(Frame, activityJson({}, processId(), ++number));
        status_ = stop_ ? Status::Off : Status::Searching;
        changed_ = true;        // a Discord that starts later gets it all
        cv_.wait_for(lk, 15s, [this] { return stop_; });
    }
}

} // namespace melovio::app
