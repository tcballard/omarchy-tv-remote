// One SSH connection per visible remote. Only validated frames cross it.
#include "client_protocol.h"
#include "account.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/signalfd.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
using namespace tvremote::link;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Args = std::vector<std::string>;

enum class Entry { Directory, File, Key };

const char *check(const std::string &path, Entry kind, off_t limit = 16384) {
    struct stat info{};
    if (lstat(path.c_str(), &info)) return errno == ENOENT ? "UNPAIRED" : "UNTRUSTED";
    if (info.st_uid != getuid() || (info.st_mode & (kind == Entry::Key ? 0077 : 0022))) return "UNTRUSTED";
    if (kind == Entry::Directory) return S_ISDIR(info.st_mode) ? nullptr : "UNTRUSTED";
    return S_ISREG(info.st_mode) && info.st_nlink == 1 && info.st_size > 0 && info.st_size <= limit ? nullptr : "UNTRUSTED";
}

constexpr auto alias = "omarchy-tv";

bool configText(const std::string &path, std::string &text) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st{};
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_uid != getuid()
        || (st.st_mode & 0022) || st.st_size > 16384) {
        close(fd);
        return false;
    }
    char buffer[16385];
    const auto n = read(fd, buffer, sizeof(buffer));
    close(fd);
    if (n <= 0 || n != st.st_size || n >= static_cast<ssize_t>(sizeof(buffer)) || std::memchr(buffer, 0, n)) return false;
    text.assign(buffer, n);
    return true;
}

const char *destination(const std::string &directory, std::string &host, std::string &user) {
    const auto target = directory + "/host";
    const auto pin = directory + "/known_hosts";
    if (auto error = check(target, Entry::File)) return error;
    if (auto error = check(pin, Entry::File)) return error;
    std::string line;
    if (!configText(target, host) || !configText(pin, line)) return "UNTRUSTED";
    constexpr View spaces = " \t\r\n\v\f";
    host.erase(0, host.find_first_not_of(spaces));
    host.erase(host.find_last_not_of(spaces) + 1);
    in_addr ip{};
    if (inet_pton(AF_INET, host.c_str(), &ip) != 1) return "UNTRUSTED";
    const auto address = ntohl(ip.s_addr);
    if ((address >> 24) != 10 && (address >> 20) != 0xac1 && (address >> 16) != 0xc0a8)
        return "UNTRUSTED";
    if (!line.empty() && line.back() == '\n') line.pop_back();
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find_first_of("\r\n") != std::string::npos) return "UNTRUSTED";
    View fields(line);
    auto field = [&] {
        const auto begin = fields.find_first_not_of(" \t");
        if (begin == View::npos) return View();
        fields.remove_prefix(begin);
        const auto value = fields.substr(0, fields.find_first_of(" \t"));
        fields.remove_prefix(value.size());
        return value;
    };
    if (field() != alias || field() != "ssh-ed25519" || field().empty()) return "UNTRUSTED";
    // Retain the original Orchard account for paired controllers predating
    // the optional user file. Reject any present but invalid account.
    const auto account = directory + "/user";
    struct stat info{};
    if (lstat(account.c_str(), &info) != 0) {
        if (errno != ENOENT) return "UNTRUSTED";
        user = "tablet";
    } else {
        if (!configText(account, user)) return "UNTRUSTED";
        if (!user.empty() && user.back() == '\n') user.pop_back();
        if (!tvremote::validAccount(user)) return "UNTRUSTED";
    }
    return nullptr;
}

const char *arguments(Args &args) {
    const char *base = std::getenv("HOME");
    if (!base || base[0] != '/') return "UNPAIRED";
    const std::string home(base);
    if (home.find_first_of(" \t\r\n\"'\\%$") != std::string::npos) return "UNTRUSTED";
#ifdef TVREMOTE_TEST_TRANSPORT
    // Test builds have no fallback to a real client, even on a missing stub.
    const char *path = std::getenv("PATH");
    if (!path || path != home || home.find(':') != std::string::npos) return "ERROR";
    const auto ssh = home + "/ssh";
#else
    constexpr auto ssh = "/usr/bin/ssh";
#endif
    const auto directory = home + "/.config/omarchy-tv-remote";
    const auto key = directory + "/id_ed25519";
    if (auto error = check(directory, Entry::Directory)) return error;
    // bin/pair takes the exclusive lock while updating the host and login.
    // A reconnect must use a consistent pair or report busy without waiting.
    const int lock = open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (lock < 0) return errno == ENOENT ? "UNPAIRED" : "UNTRUSTED";
    std::string host, user;
    const char *error = "OFFLINE";
    if (flock(lock, LOCK_SH | LOCK_NB) == 0) {
        error = check(key, Entry::Key);
        if (!error) error = destination(directory, host, user);
    }
    close(lock);
    if (error) return error;
    args = {ssh, "-F", "none", "-T", "-4", "-x", "-a", "-oClearAllForwardings=yes",
            "-oBatchMode=yes", "-oPreferredAuthentications=publickey", "-oIdentitiesOnly=yes",
            "-oIdentityAgent=none", std::string("-oHostKeyAlias=") + alias, "-oStrictHostKeyChecking=yes",
            "-oHostKeyAlgorithms=ssh-ed25519", "-oConnectTimeout=5", "-oServerAliveInterval=5",
            "-oGlobalKnownHostsFile=none", "-oUserKnownHostsFile=" + directory + "/known_hosts",
            "-oUpdateHostKeys=no", "-oServerAliveCountMax=2", "-i", key, user + "@" + host, "tv-remote-v2"};
    return nullptr;
}

// Only this child sees the connection arguments. Button and keyboard frames
// go through its anonymous stdin pipe, never command-line arguments.
class Session {
    pid_t child = -1;
    int pipes[3][2]{{-1, -1}, {-1, -1}, {-1, -1}};

    static void drop(int &fd) {
        if (fd >= 0) close(fd);
        fd = -1;
    }

public:
    int &input = pipes[0][1];
    int &output = pipes[1][0];
    int &errors = pipes[2][0];
    int signals = -1;
    Session() = default;
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    bool start(Args &args) {
        for (auto &ends : pipes) if (pipe2(ends, O_CLOEXEC)) return false;
        std::vector<char *> argv;
        for (auto &arg : args) argv.push_back(arg.data());
        argv.push_back(nullptr);
        posix_spawn_file_actions_t actions;
        if (posix_spawn_file_actions_init(&actions)) return false;
        pid_t pid = -1;
        const bool ok = !posix_spawn_file_actions_adddup2(&actions, pipes[0][0], STDIN_FILENO)
            && !posix_spawn_file_actions_adddup2(&actions, pipes[1][1], STDOUT_FILENO)
            && !posix_spawn_file_actions_adddup2(&actions, pipes[2][1], STDERR_FILENO)
            && !posix_spawn_file_actions_addclosefrom_np(&actions, 3)
            && !posix_spawn(&pid, argv[0], &actions, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
        if (!ok) return false;
        child = pid;
        drop(pipes[0][0]);
        drop(pipes[1][1]);
        drop(pipes[2][1]);
        std::signal(SIGPIPE, SIG_IGN);
        sigset_t mask;
        sigemptyset(&mask);
        for (int signal : {SIGTERM, SIGINT, SIGHUP}) sigaddset(&mask, signal);
        if (sigprocmask(SIG_BLOCK, &mask, nullptr)) return false;
        signals = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
        return signals >= 0;
    }

    void closeErrors() { drop(errors); }

    ~Session() {
        for (auto &ends : pipes) for (auto &fd : ends) drop(fd);
        drop(signals);
        if (child <= 0) return;
        const auto deadline = Clock::now() + 500ms;
        while (Clock::now() < deadline) {
            const auto result = waitpid(child, nullptr, WNOHANG);
            if (result == child || (result < 0 && errno != EINTR)) return;
            usleep(5000);
        }
        kill(child, SIGKILL);
        while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
    }
};

// Every validated write fits into an atomic pipe write. A blocked peer
// drops this session rather than building a queue of stale remote actions.
static_assert(maxCommand + 512 <= PIPE_BUF);
bool send(int fd, View bytes) {
    pollfd event{fd, POLLOUT, 0};
    return poll(&event, 1, 250) > 0 && (event.revents & POLLOUT)
        && write(fd, bytes.data(), bytes.size()) == static_cast<ssize_t>(bytes.size());
}

bool untrusted(std::string &recent, View chunk) {
    for (char c : chunk) recent += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 'a' - 'A') : c;
    if (recent.size() > 2048) recent.erase(0, recent.size() - 2048);
    for (auto message : {"host key verification failed", "remote host identification has changed",
                         "permission denied", "load key ", "bad permissions", "no matching host key",
                         "user key is not allowed"}) {
        if (recent.find(message) != std::string::npos) return true;
    }
    return false;
}

const char *relay(Session &ssh, bool uiV2) {
    Protocol protocol{uiV2};
    std::string buttons, updates, diagnostics;
    bool dropping = false;
    const auto deadline = Clock::now() + 9s;
    for (;;) {
        int timeout = -1;
        if (!protocol.ready) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
            if (left.count() <= 0) return "OFFLINE";
            timeout = static_cast<int>(left.count());
        }
        pollfd fds[]{{STDIN_FILENO, POLLIN, 0}, {ssh.output, POLLIN, 0},
                     {ssh.errors, POLLIN, 0}, {ssh.signals, POLLIN, 0}};
        const int count = poll(fds, 4, timeout);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return "OFFLINE";
        if (fds[3].revents) return nullptr;
        char buffer[1024];
        if (fds[2].revents) {
            const auto n = read(ssh.errors, buffer, sizeof(buffer));
            if (n <= 0) ssh.closeErrors();
            else if (untrusted(diagnostics, View(buffer, n))) return "UNTRUSTED";
        }
        if (fds[0].revents && !(fds[1].revents & POLLHUP)) {
            const auto n = read(STDIN_FILENO, buffer, 512);
            if (n == 0) return nullptr;
            if (n < 0) return "OFFLINE";
            View bytes(buffer, n);
            if (!protocol.ready) {
                // Drain everything queued before Ready, including any frame
                // that straddles the handshake boundary.
                dropping = bytes.back() != '\n';
                continue;
            }
            if (dropping) {
                auto end = bytes.find('\n');
                if (end == View::npos) continue;
                bytes.remove_prefix(end + 1);
                dropping = false;
            }
            buttons += bytes;
            size_t complete = 0;
            for (;;) {
                const auto end = buttons.find('\n', complete);
                if (end == std::string::npos) break;
                if (!command(View(buttons).substr(complete, end - complete), protocol.extended))
                    return "ERROR";
                complete = end + 1;
            }
            if (buttons.size() - complete > maxCommand) return "ERROR";
            if (complete && !send(ssh.input, View(buttons).substr(0, complete))) return "OFFLINE";
            buttons.erase(0, complete);
        }
        if (fds[1].revents) {
            const auto n = read(ssh.output, buffer, 512);
            if (n <= 0) return "OFFLINE";
            updates.append(buffer, n);
            size_t complete = 0;
            for (;;) {
                const auto end = updates.find('\n', complete);
                if (end == std::string::npos) break;
                std::string notice;
                if (!protocol.update(View(updates).substr(complete, end - complete), notice)) return "ERROR";
                if (!notice.empty() && !send(STDOUT_FILENO, notice + "\n")) return nullptr;
                complete = end + 1;
            }
            updates.erase(0, complete);
            if (updates.size() > maxUpdate ||
                (!protocol.ready && View("Ready v2").substr(0, updates.size()) != updates))
                return "ERROR";
        }
    }
}

const char *run(bool uiV2) {
    Args args;
    if (const auto status = arguments(args)) return status;
    Session ssh;
    if (setenv("LC_ALL", "C", 1) || !ssh.start(args)) return "ERROR";
    return relay(ssh, uiV2);
}
} // namespace

int main(int argc, char **argv) {
    const rlimit limit{0,0};
    if (setrlimit(RLIMIT_CORE, &limit)) return 1;
#ifdef TVREMOTE_TEST_TRANSPORT
    if (argc == 2 && View(argv[1]) == "--test-transport") {
        return send(STDOUT_FILENO, "TEST CONTROLLER\n") ? 0 : 1;
    }
#endif
    const bool valid = argc == 1 || (argc == 2 && View(argv[1]) == "--ui-v2");
    const auto status = valid ? run(argc == 2) : "ERROR";
    if (!status) return 0;
    send(STDOUT_FILENO, std::string(status) + "\n");
    return 1;
}
