#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace melovio::platform {

/// A program that is fed through its standard input. It is started without a shell, so nothing in a file name or a song
/// title can be taken for a command.
class ChildProcess {
public:
    ChildProcess() = default;
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    /// `args[0]` is looked up on PATH. Without `quiet`, what the program prints goes where Studio's own output goes.
    bool start(const std::vector<std::string>& args, std::string& error, bool quiet = false);
    bool write(const void* data, std::size_t size);
    /// Closes its input, waits for its end and returns its exit code, or -1.
    int finish();
    /// Ends it at once.
    void stop();
    /// Tells it to end without waiting, so that a write() in another thread returns. finish() has to follow.
    void stopReading();
    bool running() const noexcept;

    /// Runs a program to its end without input.
    static int run(const std::vector<std::string>& args);

    /// The command line that CreateProcess splits into exactly these arguments again.
    static std::string windowsCommandLine(const std::vector<std::string>& args);

private:
#ifdef _WIN32
    void* process_ = nullptr;
    void* input_ = nullptr;
#else
    int process_ = -1;
    int input_ = -1;
#endif
};

} // namespace melovio::platform
