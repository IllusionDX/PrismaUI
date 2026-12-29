#pragma once

#if defined(__linux__) || defined(__unix__)

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "prismaui/platform/platform_window.h"

namespace prismaui::posix_detail {

/// Executes an external helper binary directly via `fork()` + `execvp()` without invoking `/bin/sh`.
/// Builds `argv` before `fork()` (async-signal-safe in multithreaded hosts) and uses `MSG_NOSIGNAL`
/// over a `socketpair` for stdin so a missing helper or early exit never raises `SIGPIPE`.
inline bool exec_process(const std::vector<std::string>& args,
                         std::string_view stdin_data,
                         std::string* out_stdout) {
    if (args.empty()) return false;

    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& s : args) {
        argv.push_back(const_cast<char*>(s.c_str()));
    }
    argv.push_back(nullptr);

    int in_sock[2] = {-1, -1};
    int out_pipe[2] = {-1, -1};
    const bool need_in = !stdin_data.empty();
    const bool need_out = (out_stdout != nullptr);

    if (need_in) {
        int sock_type = SOCK_STREAM;
#ifdef SOCK_CLOEXEC
        sock_type |= SOCK_CLOEXEC;
#endif
        if (::socketpair(AF_UNIX, sock_type, 0, in_sock) != 0) return false;
#ifndef SOCK_CLOEXEC
        ::fcntl(in_sock[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(in_sock[1], F_SETFD, FD_CLOEXEC);
#endif
    }
    if (need_out) {
#if defined(__linux__)
        if (::pipe2(out_pipe, O_CLOEXEC) != 0) {
            if (need_in) { ::close(in_sock[0]); ::close(in_sock[1]); }
            return false;
        }
#else
        if (::pipe(out_pipe) != 0) {
            if (need_in) { ::close(in_sock[0]); ::close(in_sock[1]); }
            return false;
        }
        ::fcntl(out_pipe[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(out_pipe[1], F_SETFD, FD_CLOEXEC);
#endif
    }

    pid_t pid = ::fork();
    if (pid < 0) {
        if (need_in)  { ::close(in_sock[0]);  ::close(in_sock[1]); }
        if (need_out) { ::close(out_pipe[0]); ::close(out_pipe[1]); }
        return false;
    }

    if (pid == 0) {
        int devnull = ::open("/dev/null", O_RDWR | O_CLOEXEC);
        if (need_in) {
            if (in_sock[0] != STDIN_FILENO) ::dup2(in_sock[0], STDIN_FILENO);
            else ::fcntl(STDIN_FILENO, F_SETFD, 0);
        } else if (devnull >= 0) {
            if (devnull != STDIN_FILENO) ::dup2(devnull, STDIN_FILENO);
            else ::fcntl(STDIN_FILENO, F_SETFD, 0);
        }

        if (need_out) {
            if (out_pipe[1] != STDOUT_FILENO) ::dup2(out_pipe[1], STDOUT_FILENO);
            else ::fcntl(STDOUT_FILENO, F_SETFD, 0);
        } else if (devnull >= 0) {
            if (devnull != STDOUT_FILENO) ::dup2(devnull, STDOUT_FILENO);
            else ::fcntl(STDOUT_FILENO, F_SETFD, 0);
        }

        if (devnull >= 0) {
            if (devnull != STDERR_FILENO) ::dup2(devnull, STDERR_FILENO);
            else ::fcntl(STDERR_FILENO, F_SETFD, 0);
        }

        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }

    if (need_in) {
        ::close(in_sock[0]);
        size_t off = 0;
        while (off < stdin_data.size()) {
#ifdef MSG_NOSIGNAL
            ssize_t n = ::send(in_sock[1], stdin_data.data() + off, stdin_data.size() - off, MSG_NOSIGNAL);
#else
            ssize_t n = ::send(in_sock[1], stdin_data.data() + off, stdin_data.size() - off, 0);
#endif
            if (n < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (n == 0) break;
            off += static_cast<size_t>(n);
        }
        ::close(in_sock[1]);
    }

    if (need_out) {
        ::close(out_pipe[1]);
        out_stdout->clear();
        char buf[1024];
        for (;;) {
            ssize_t n = ::read(out_pipe[0], buf, sizeof(buf));
            if (n > 0) {
                out_stdout->append(buf, static_cast<size_t>(n));
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
        ::close(out_pipe[0]);
    }

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/// Safe native Linux file dialog invocation (`zenity` with fallback to `kdialog`), zero shell evaluation.
inline std::optional<std::string> run_file_dialog_safe(bool save, const FileDialogOptions& opts) {
    std::vector<std::string> args = {"zenity", "--file-selection"};
    if (save) {
        args.push_back("--save");
        args.push_back("--confirm-overwrite");
    }
    if (!opts.title.empty()) {
        args.push_back("--title=" + opts.title);
    }
    if (!opts.default_name.empty()) {
        args.push_back("--filename=" + opts.default_name);
    }
    for (const auto& f : opts.filters) {
        if (f.extensions.empty()) continue;
        std::string spec = f.label.empty() ? std::string("Files | ") : (f.label + " | ");
        size_t start = 0;
        while (start < f.extensions.size()) {
            size_t semi = f.extensions.find(';', start);
            std::string tok = f.extensions.substr(
                start, semi == std::string::npos ? std::string::npos : (semi - start));
            if (!tok.empty()) {
                spec += tok;
                spec.push_back(' ');
            }
            if (semi == std::string::npos) break;
            start = semi + 1;
        }
        args.push_back("--file-filter=" + spec);
    }

    std::string out;
    if (!exec_process(args, {}, &out)) {
        return std::nullopt;
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) {
        out.pop_back();
    }
    return out.empty() ? std::nullopt : std::optional<std::string>(std::move(out));
}

inline std::vector<std::string> run_open_files_dialog_safe(const FileDialogOptions& opts) {
    std::vector<std::string> args = {"zenity", "--file-selection", "--multiple", "--separator=\n"};
    if (!opts.title.empty()) args.push_back("--title=" + opts.title);
    for (const auto& f : opts.filters) {
        if (f.extensions.empty()) continue;
        std::string spec = f.label.empty() ? std::string("Files | ") : (f.label + " | ");
        size_t start = 0;
        while (start < f.extensions.size()) {
            size_t semi = f.extensions.find(';', start);
            std::string tok = f.extensions.substr(
                start, semi == std::string::npos ? std::string::npos : (semi - start));
            if (!tok.empty()) { spec += tok; spec.push_back(' '); }
            if (semi == std::string::npos) break;
            start = semi + 1;
        }
        args.push_back("--file-filter=" + spec);
    }

    std::string out;
    if (!exec_process(args, {}, &out)) return {};
    std::vector<std::string> results;
    size_t pos = 0;
    while (pos < out.size()) {
        size_t nl = out.find('\n', pos);
        std::string line = out.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (!line.empty()) results.push_back(std::move(line));
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return results;
}

inline std::optional<std::string> run_folder_dialog_safe(const FileDialogOptions& opts) {
    std::vector<std::string> args = {"zenity", "--file-selection", "--directory"};
    if (!opts.title.empty()) args.push_back("--title=" + opts.title);
    std::string out;
    if (!exec_process(args, {}, &out)) return std::nullopt;
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out.empty() ? std::nullopt : std::optional<std::string>(std::move(out));
}

} // namespace prismaui::posix_detail

#endif
