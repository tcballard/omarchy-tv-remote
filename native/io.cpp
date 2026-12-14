#include "receiver.h"

#include <glib.h>
#include <linux/input.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <vector>

namespace tvremote {
namespace {

using Clock = std::chrono::steady_clock;

struct Pipe {
    int fds[2]{-1, -1};
    ~Pipe() {
        for (int fd : fds) if (fd >= 0) close(fd);
    }
    bool open() { return pipe2(fds, O_CLOEXEC) == 0; }
    void drop(int end) { close(fds[end]); fds[end] = -1; }
};

// Fixed argument vectors only. Never put a draft, clipboard contents or
// remote input in the process arguments, environment or diagnostics.
bool helper(std::initializer_list<const char *> command, const std::string &input,
            int timeoutMs, std::string *result) {
    Pipe in, out;
    if (!in.open() || !out.open() || input.size() > 768) return false;
    // This is smaller than PIPE_BUF and no child exists until the write completes.
    if (!input.empty() && write(in.fds[1], input.data(), input.size()) != ssize_t(input.size()))
        return false;
    in.drop(1);
    std::vector<char *> args;
    for (const char *arg : command) args.push_back(const_cast<char *>(arg));
    args.push_back(nullptr);
    posix_spawn_file_actions_t files;
    if (posix_spawn_file_actions_init(&files)) return false;
    pid_t child = -1;
    const bool spawned =
        !posix_spawn_file_actions_adddup2(&files, in.fds[0], STDIN_FILENO) &&
        !posix_spawn_file_actions_adddup2(&files, out.fds[1], STDOUT_FILENO) &&
        !posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0) &&
        !posix_spawnp(&child, args[0], &files, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&files);
    if (!spawned) return false;
    in.drop(0);
    out.drop(1);
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    size_t total = 0;
    for (;;) {
        const auto ms = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (ms <= 0) break;
        if (out.fds[0] < 0) {
            int status = 0;
            const auto rc = waitpid(child, &status, WNOHANG);
            if (rc == child) return WIFEXITED(status) && WEXITSTATUS(status) == 0;
            if (rc < 0 && errno != EINTR) return false;
            poll(nullptr, 0, 1);
            continue;
        }
        pollfd descriptor{out.fds[0], POLLIN, 0};
        int rc = poll(&descriptor, 1, int(ms));
        if (rc < 0 && errno == EINTR) continue;
        if (rc <= 0) break;
        char block[512];
        const auto n = read(out.fds[0], block, sizeof block);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || (total += size_t(n)) > 4096) break;
        if (!n) out.drop(0);
        else if (result) result->append(block, size_t(n));
    }
    kill(child, SIGKILL);
    while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
    return false;
}

std::string_view trim(std::string_view s) {
    auto begin = s.find_first_not_of(" \r\n\t");
    if (begin == s.npos) return {};
    return s.substr(begin, s.find_last_not_of(" \r\n\t") - begin + 1);
}

} // namespace

std::string utility(std::initializer_list<const char *> argv) {
    std::string output;
    if (!helper(argv, {}, 550, &output)) return {};
    return std::string(trim(output));
}

bool sendText(const std::string &text, bool submit, bool pin) {
    if (pin) return helper({"/usr/bin/wtype", "-"}, text, 2000, nullptr);
    if (submit) return helper({"/usr/bin/wtype", "-", "-k", "Return", "-s", "100"}, text, 3000, nullptr);
    return helper({"/usr/bin/wtype", "-", "-s", "100"}, text, 3000, nullptr);
}

bool press(int fd, int first, int second) {
    input_event events[6]{};
    size_t used = 0;
    const auto key = [&](int code, int value) {
        auto &event = events[used++];
        event.type = EV_KEY;
        event.code = static_cast<unsigned short>(code);
        event.value = value;
    };
    key(first, 1);
    if (second) key(second, 1);
    ++used; // EV_SYN / SYN_REPORT
    if (second) key(second, 0);
    key(first, 0);
    ++used;
    const auto bytes = used * sizeof events[0];
    // One complete press. Do not resubmit input after a partial write.
    return write(fd, events, bytes) == ssize_t(bytes);
}

std::optional<std::string> decodeText(std::string_view src) {
    if (src.empty() || src.size() > 2304) return {};
    std::string decoded;
    for (size_t i = 0; i < src.size(); ++i) {
        unsigned char ch = src[i];
        if (ch == '%') {
            if (i + 2 >= src.size()) return {};
            int hi = g_ascii_xdigit_value(src[i + 1]), lo = g_ascii_xdigit_value(src[i + 2]);
            if (hi < 0 || lo < 0) return {};
            ch = static_cast<unsigned char>(hi * 16 + lo);
            i += 2;
        } else if (!g_ascii_isalnum(ch) && std::string_view("_.!~*'()-").find(char(ch)) == src.npos) {
            return {};
        }
        if (!ch || decoded.size() >= 768) return {};
        decoded += static_cast<char>(ch);
    }
    if (!g_utf8_validate(decoded.data(), decoded.size(), nullptr)) return {};
    int units = 0;
    for (auto p = decoded.c_str(); *p; p = g_utf8_next_char(p)) {
        const auto ch = g_utf8_get_char(p);
        units += ch > 0xffff ? 2 : 1;
        if (units > 192 || g_unichar_iscntrl(ch) || ch == 0x2028 || ch == 0x2029) return {};
    }
    return decoded;
}

// Omarchy stores these three top-level colors as quoted hexadecimal strings.
// Do not forward a partial palette or any other part of the theme.
std::string theme(const std::string &path) {
    int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return {};
    struct stat st{};
    bool valid = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= 65536;
    std::string bytes(valid ? size_t(st.st_size) : 0, '\0');
    valid = valid && read(fd, bytes.data(), bytes.size()) == ssize_t(bytes.size());
    close(fd);
    if (!valid || bytes.find('\0') != bytes.npos) return {};
    constexpr std::string_view names[]{"background", "accent", "foreground"};
    std::array<std::string_view, 3> colors{};
    std::string_view data(bytes);
    while (!data.empty()) {
        auto n = data.find('\n');
        auto line = trim(data.substr(0, n));
        data.remove_prefix(n == data.npos ? data.size() : n + 1);
        if (line.empty() || line.front() == '#') continue;
        if (line.front() == '[') break;
        auto eq = line.find('=');
        if (eq == line.npos) continue;
        auto field = trim(line.substr(0, eq));
        auto value = trim(line.substr(eq + 1));
        for (size_t i = 0; i < colors.size(); ++i) {
            if (names[i] != field) continue;
            if (!colors[i].empty() || value.size() < 9 || (value.front() != '"' && value.front() != '\'') ||
                value[1] != '#' || value[8] != value[0]) return {};
            for (char ch : value.substr(2, 6)) if (!g_ascii_isxdigit(ch)) return {};
            auto comment = trim(value.substr(9));
            if (!comment.empty() && comment.front() != '#') return {};
            colors[i] = value.substr(1, 7);
        }
    }
    std::string result = "Theme";
    for (auto color : colors) {
        if (color.empty()) return {};
        result.append(" ").append(color);
    }
    return result;
}

} // namespace tvremote
