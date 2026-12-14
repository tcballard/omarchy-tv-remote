// Test-only process. Keep the real receiver loop and raw Linux input events.
// A named pipe supplied by the harness is the only supported destination.
// This file is never linked into the TV receiver.
#include "receiver.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv) {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    const char *home = getenv("HOME");
    if (!rt || !home || std::strncmp(rt, "/tmp/", 5) ||
        std::strncmp(home, "/tmp/", 5) || std::strstr(rt, "..") || std::strstr(home, "..")) return 64;
    if (argc == 4 && !std::strcmp(argv[1], "--probe")) {
        const int count = std::atoi(argv[3]);
        if (count < 1 || count > 100) return 64;
        using Clock = std::chrono::steady_clock;
        std::putchar('[');
        for (int i = 0; i <= count; ++i) {
            const auto start = Clock::now();
            if (tvremote::unlockedApp(rt) != argv[2]) return 1;
            const std::chrono::duration<double, std::milli> elapsed = Clock::now() - start;
            if (i) std::printf("%s%.4f", i == 1 ? "" : ",", elapsed.count());
        }
        std::puts("]");
        return 0;
    }
    if (argc != 2) return 64;
    struct stat file{};
    const int fd = std::atoi(argv[1]);
    if (fd < 3 || fstat(fd, &file) || !S_ISFIFO(file.st_mode)) return 64;
    std::signal(SIGPIPE, SIG_IGN);
    const char *protocol = getenv("OMARCHY_TV_REMOTE_PROTOCOL");
    const char *command = getenv("SSH_ORIGINAL_COMMAND");
    const bool extended = (protocol && !std::strcmp(protocol, "2")) ||
                          (command && !std::strcmp(command, "tv-remote-v2"));
    return tvremote::serve(fd, rt, std::string(home) + "/.local/state/omarchy/current/theme/colors.toml", extended);
}
