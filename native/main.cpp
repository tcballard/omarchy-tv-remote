#include "receiver.h"
#include "account.h"

#include <fcntl.h>
#include <pwd.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <thread>

namespace {

bool deviceTreeHas(const char *path, const char *expected) {
    std::ifstream input(path, std::ios::binary);
    std::string word;
    while (std::getline(input, word, '\0')) if (word == expected) return true;
    return false;
}

bool correctTV() {
    utsname kernel{};
    return uname(&kernel) == 0 && std::strcmp(kernel.machine, "aarch64") == 0 &&
           deviceTreeHas("/proc/device-tree/compatible", "apple,j42d") &&
           deviceTreeHas("/proc/device-tree/model", "Apple TV HD");
}

bool option(const char *name, const char *value) {
    const char *token = std::getenv(name);
    return token && !std::strcmp(token, value);
}

} // namespace

int main(int argc, char **) {
    // No options or fixture mode in the installed forced command. The SSH
    // command can select a protocol version, never an executable, key or path.
    if (argc != 1 || !correctTV() || !getuid() || geteuid() != getuid()) return 1;
    const passwd *account = getpwuid(getuid());
    if (!account || !account->pw_dir || account->pw_dir[0] != '/' ||
        !account->pw_name || !tvremote::validAccount(account->pw_name)) return 1;
    const std::string home = account->pw_dir, user = account->pw_name;
    const auto dir = "/run/user/" + std::to_string(getuid());
    const bool extended = option("SSH_ORIGINAL_COMMAND", "tv-remote-v2") ||
                          option("OMARCHY_TV_REMOTE_PROTOCOL", "2");
    struct stat runtime{};
    if (lstat(dir.c_str(), &runtime) || !S_ISDIR(runtime.st_mode) ||
        runtime.st_uid != getuid() || (runtime.st_mode & 0077)) return 1;
    umask(0077);
    rlimit limit{0,0};
    if (setrlimit(RLIMIT_CORE, &limit) || clearenv() ||
        setenv("HOME", home.c_str(), 1) || setenv("USER", user.c_str(), 1) ||
        setenv("PATH", "/usr/share/omarchy/bin:/usr/bin:/bin", 1) ||
        setenv("OMARCHY_PATH", "/usr/share/omarchy", 1) || setenv("LC_ALL", "C.UTF-8", 1) ||
        setenv("WAYLAND_DISPLAY", "wayland-0", 1) || setenv("XDG_RUNTIME_DIR", dir.c_str(), 1) ||
        setenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + dir + "/bus").c_str(), 1)) return 1;
    std::signal(SIGPIPE, SIG_IGN);
    int input = open("/dev/uinput", O_WRONLY | O_CLOEXEC | O_NONBLOCK);
    if (input < 0 || !tvremote::setupKeyboard(input)) return 1;
    // libinput must discover the keyboard before the remote accepts the first
    // gesture. Keep the original grace period until measured on labwc/j42d.
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    int status = tvremote::serve(input, dir, home + "/.local/state/omarchy/current/theme/colors.toml", extended);
    close(input);
    return status;
}
