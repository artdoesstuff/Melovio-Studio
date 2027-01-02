#include "ChildProcess.hpp"

#include <algorithm>

#ifdef _WIN32
#  include <windows.h>
#else
#  include <cerrno>
#  include <csignal>
#  include <cstring>
#  include <fcntl.h>
#  include <spawn.h>
#  include <sys/wait.h>
#  include <unistd.h>
extern char** environ;
#endif

namespace melovio::platform {

std::string ChildProcess::windowsCommandLine(const std::vector<std::string>& args) {
    std::string line;
    for (const auto& a : args) {
        if (!line.empty()) line += ' ';
        line += '"';
        std::size_t slashes = 0u;
        for (char c : a) {
            if (c == '\\') { ++slashes; continue; }
            line.append(c == '"' ? slashes * 2u + 1u : slashes, '\\');   // backslashes count only in front of a quote
            slashes = 0u;
            line += c;
        }
        line.append(slashes * 2u, '\\');
        line += '"';
    }
    return line;
}

ChildProcess::~ChildProcess() { stop(); }

int ChildProcess::run(const std::vector<std::string>& args) {
    ChildProcess p;
    std::string error;
    return p.start(args, error, true) ? p.finish() : -1;
}

#ifdef _WIN32

bool ChildProcess::running() const noexcept { return process_ != nullptr; }

bool ChildProcess::start(const std::vector<std::string>& args, std::string& error, bool quiet) {
    stop();
    if (args.empty()) { error = "Nothing to run."; return false; }
    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE read_end = nullptr, write_end = nullptr;
    if (!CreatePipe(&read_end, &write_end, &inherit, 1u << 20)) { error = "Could not make a pipe."; return false; }
    SetHandleInformation(write_end, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);

    const std::string utf8 = windowsCommandLine(args);
    std::wstring line(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), line.data(), static_cast<int>(line.size()));

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = read_end;
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE), err = GetStdHandle(STD_ERROR_HANDLE);
    si.hStdOutput = quiet || !out ? nul : out;
    si.hStdError = quiet || !err ? nul : err;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(read_end);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(write_end);
        error = "Could not start " + args[0] + ".";
        return false;
    }
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    input_ = write_end;
    return true;
}

bool ChildProcess::write(const void* data, std::size_t size) {
    const auto* p = static_cast<const char*>(data);
    while (size > 0u) {
        DWORD done = 0;
        if (!input_ || !WriteFile(static_cast<HANDLE>(input_), p, static_cast<DWORD>(std::min<std::size_t>(size, 1u << 24)), &done, nullptr) || done == 0) return false;
        p += done;
        size -= done;
    }
    return true;
}

int ChildProcess::finish() {
    if (input_) { CloseHandle(static_cast<HANDLE>(input_)); input_ = nullptr; }
    if (!process_) return -1;
    WaitForSingleObject(static_cast<HANDLE>(process_), INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(static_cast<HANDLE>(process_), &code);
    CloseHandle(static_cast<HANDLE>(process_));
    process_ = nullptr;
    return static_cast<int>(code);
}

void ChildProcess::stopReading() {
    if (process_) TerminateProcess(static_cast<HANDLE>(process_), 1);
}

void ChildProcess::stop() {
    stopReading();
    finish();
}

#else

bool ChildProcess::running() const noexcept { return process_ > 0; }

bool ChildProcess::start(const std::vector<std::string>& args, std::string& error, bool quiet) {
    stop();
    if (args.empty()) { error = "Nothing to run."; return false; }
    std::signal(SIGPIPE, SIG_IGN);      // a program that ends early gives an error from write(), not the end of Studio
    int ends[2];
    if (pipe(ends) != 0) { error = "Could not make a pipe."; return false; }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[0], 0);
    if (quiet) {
        posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    }
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = -1;
    const int rc = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[0]);
    if (rc != 0) {
        close(ends[1]);
        error = "Could not start " + args[0] + ": " + std::strerror(rc);
        return false;
    }
    process_ = pid;
    input_ = ends[1];
    return true;
}

bool ChildProcess::write(const void* data, std::size_t size) {
    const auto* p = static_cast<const char*>(data);
    while (size > 0u) {
        const ssize_t n = input_ >= 0 ? ::write(input_, p, size) : -1;
        if (n < 0 && input_ >= 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}

int ChildProcess::finish() {
    if (input_ >= 0) { close(input_); input_ = -1; }
    if (process_ <= 0) return -1;
    int status = 0;
    while (waitpid(process_, &status, 0) < 0 && errno == EINTR) {}
    process_ = -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void ChildProcess::stopReading() {
    if (process_ > 0) kill(process_, SIGKILL);
}

void ChildProcess::stop() {
    stopReading();
    finish();
}

#endif

} // namespace melovio::platform
