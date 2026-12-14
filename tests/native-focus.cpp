// tests/test-native-focus.py builds this with synthetic socket calls, or
// drives the real implementation against isolated AF_UNIX fixtures.
#include "platform.h"

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace std::string_literals;

namespace {
constexpr auto runtime = "/proc/self/cwd/runtime";
int utilities = 0;
std::string fallback;

void require(bool good, int line) {
    if (!good) {
        std::fprintf(stderr, "Focus test failed at line %d\n", line);
        std::exit(1);
    }
}
#define CHECK(value) require((value), __LINE__)
}

namespace tvremote {
std::string utility(std::initializer_list<const char *> args) {
    const std::vector<std::string> cmd(args.begin(), args.end());
    ++utilities;
    CHECK(cmd.size() == 3 && cmd[0] == "omarchy-shell");
    if (cmd[1] == "lock" && cmd[2] == "isLocked") return "false";
    if (cmd[1] == "shell" && cmd[2] == "makaseOpen") return "no";
    CHECK(cmd[1] == "lock" && cmd[2] == "status");
    return fallback;
}
}

#ifdef TVREMOTE_MOCK_IO
namespace {
const auto display = runtime + "/wayland-0"s;
const auto modern = runtime + "/omarchy-shell-display-wayland-0.sock"s;
const auto legacy = runtime + "/omarchy-shell-ef8befff1aa75053.sock"s;
const auto iface = "zwlr_foreign_toplevel_manager_v1"s;
const auto secure = R"({"locked":true,"secure":true,"sessionLocked":true,"authenticating":false,"realScreens":1,"state":"locked"})"s;

std::string words(std::initializer_list<uint32_t> data) {
    return {reinterpret_cast<const char *>(data.begin()), data.size() * sizeof(uint32_t)};
}
std::string stringArg(std::string text) {
    text.push_back('\0');
    const auto bytes = static_cast<uint32_t>(text.size());
    text.resize((bytes+3)&~3u);
    return words({bytes}) + text;
}
std::string frame(uint32_t id, uint32_t op, const std::string &data) {
    return words({id, (static_cast<uint32_t>(data.size()+8) << 16) | op}) + data;
}
std::string window(uint32_t id, const std::string &app, bool active = true) {
    return frame(4,0,words({id})) + frame(id,0,stringArg("Fixture")) +
           frame(id,1,stringArg(app)) + frame(id,4,active ? words({8,1,2}) : words({0})) +
           frame(id,5,{});
}

std::string ok(const std::string &value) { return "OK\x1f"s + value + '\x1e'; }
const auto sync3 = frame(3,0,words({0}));
const auto sync5 = frame(5,0,words({0}));
const auto global = frame(2,0,words({7})+stringArg(iface)+words({3}));
const auto registry = frame(1,1,words({2})) + frame(1,0,words({3}));
const auto bindRequest = frame(2,0,words({7})+stringArg(iface)+words({1,4})) + frame(1,0,words({5}));

struct Fixture {
    bool hasModern = true, hasLegacy = true, wrongUid = false, switchPid = false;
    bool refuse = false, stalled = false, untrustedRuntime = false;
    std::string invalidOwner, invalidFile;
    std::string lock = ok("false"), panel = ok("no"), status = ok(secure);
    std::string registryReply = global + sync3;
    std::string windows = window(255, "StReAmHuB") + sync5;
    std::string address, request, response;
    size_t fragment = 8192;
    std::vector<std::string> visits;
} fixture;

void reset() {
    fixture = {};
    utilities = 0;
    fallback = secure;
}
std::string app() { return tvremote::unlockedApp(runtime); }
bool pin() { return tvremote::pinSession(runtime); }
} // namespace

extern "C" int __wrap_lstat(const char *path, struct stat *result) {
    const std::string name(path);
    CHECK(name == modern || name == legacy || name == display || name == runtime);
    if ((name == modern && !fixture.hasModern) || (name == legacy && !fixture.hasLegacy)) {
        errno = ENOENT;
        return -1;
    }
    *result = {};
    result->st_uid = getuid() + (fixture.invalidOwner == name);
    result->st_mode = name == fixture.invalidFile ? S_IFLNK :
                      name == runtime ? S_IFDIR | (fixture.untrustedRuntime ? 0755 : 0700) : S_IFSOCK;
    return 0;
}
extern "C" int __wrap_socket(int domain, int type, int protocol) {
    CHECK(domain == AF_UNIX && protocol == 0 && (type & SOCK_CLOEXEC) && (type & SOCK_NONBLOCK));
    return dup(STDERR_FILENO); // real close(), synthetic I/O
}
extern "C" int __wrap_connect(int, const sockaddr *addr, socklen_t) {
    CHECK(addr->sa_family == AF_UNIX);
    fixture.address = reinterpret_cast<const sockaddr_un *>(addr)->sun_path;
    CHECK(fixture.address == modern || fixture.address == legacy || fixture.address == display);
    fixture.visits.push_back(fixture.address);
    fixture.request.clear();
    fixture.response.clear();
    if (fixture.refuse) { errno = ECONNREFUSED; return -1; }
    return 0;
}
extern "C" int __wrap_getsockopt(int, int level, int opt, void *value, socklen_t *size) {
    CHECK(level == SOL_SOCKET && opt == SO_PEERCRED && *size == sizeof(ucred));
    auto *peer = static_cast<ucred *>(value);
    peer->uid = getuid() + fixture.wrongUid;
    peer->pid = fixture.switchPid && fixture.visits.size()>1 ? 79 : 78;
    peer->gid = getgid();
    return 0;
}
extern "C" ssize_t __wrap_send(int, const void *bytes, size_t length, int flags) {
    CHECK(flags & MSG_NOSIGNAL);
    const auto part = std::min(length, fixture.fragment);
    fixture.request.append(static_cast<const char *>(bytes), part);
    if (part < length) return part;
    auto &request = fixture.request;
    if (fixture.address == display) {
        CHECK(request == registry || request == bindRequest);
        fixture.response = request == registry ? fixture.registryReply : fixture.windows;
    } else if (request == "lock\x1fisLocked\x1e") {
        fixture.response = fixture.lock;
    } else if (request == "shell\x1fmakaseOpen\x1e") {
        fixture.response = fixture.panel;
    } else {
        CHECK(request == "lock\x1fstatus\x1e");
        fixture.response = fixture.status;
    }
    request.clear();
    return part;
}
extern "C" ssize_t __wrap_recv(int, void *dest, size_t length, int) {
    if (fixture.stalled) { errno = EAGAIN; return -1; }
    auto &response = fixture.response;
    const size_t part = std::min({length, response.size(), fixture.fragment});
    std::memcpy(dest, response.data(), part);
    response.erase(0, part);
    return part;
}
extern "C" int __wrap_poll(pollfd *fds, nfds_t n, int timeout) {
    CHECK(n == 1 && fds->events == POLLIN && timeout >= 1 && timeout <= 150);
    return 0;
}

static void shellChecks() {
    reset();
    fixture.fragment = 1;
    CHECK(app() == "streamhub");
    CHECK(fixture.visits == std::vector<std::string>({modern,modern,display}));
    fixture.lock = ok("true");
    CHECK(app().empty() && fixture.visits.size() == 4);
    fixture.lock = ok("false");
    fixture.panel = ok("yes");
    CHECK(app() == "org.omarchy.makase");
    fixture.panel = "SKIP\x1e";
    CHECK(app() == "streamhub");
    fixture.panel = ok("unexpected");
    CHECK(app().empty());
    reset();
    fixture.hasModern = false;
    CHECK(app() == "streamhub");
    CHECK(fixture.visits == std::vector<std::string>({legacy,legacy,display}));
    fixture.hasLegacy = false;
    CHECK(app() == "streamhub" && pin() && utilities == 3);
    reset();
    for (const auto &bad : {""s, "SKIP\x1e"s, ok("false")+ok("true"), ok("false\n"),
                            ok("false\0"s), ok("false")+"x", "OK\x1f"s+"false", ok(std::string(4096,'x'))}) {
        fixture.lock = bad;
        CHECK(app().empty() && utilities == 0);
    }
    reset();
    fixture.untrustedRuntime = true;
    CHECK(app().empty() && !pin());
    for (const auto &bad : {modern, display, std::string(runtime)}) {
        reset();
        fixture.invalidOwner = bad;
        CHECK(app().empty() && !pin());
        reset();
        fixture.invalidFile = bad;
        CHECK(app().empty() && !pin());
    }
    reset(); fixture.wrongUid = true; CHECK(app().empty() && !pin());
    reset(); fixture.switchPid = true; CHECK(app().empty());
    reset(); fixture.refuse = true; CHECK(app().empty() && !pin() && utilities == 0);
    reset(); fixture.stalled = true; CHECK(app().empty() && !pin() && utilities == 0);
    reset();
    setenv("WAYLAND_DISPLAY", "wayland-1", 1);
    CHECK(app().empty() && !pin());
    setenv("WAYLAND_DISPLAY", "wayland-0", 1);
    CHECK(tvremote::unlockedApp("/other").empty());
}

static void windowChecks() {
    reset();
    fixture.windows = window(91, "streamhub", false) + window(92, "Org.Omarchy.Streamhub-IPLAYER") + sync5;
    CHECK(app() == "org.omarchy.streamhub-iplayer");
    fixture.windows = window(91, "org.omarchy.streamhub-custom-fixture-7") + sync5;
    CHECK(app() == "org.omarchy.streamhub-custom-fixture-7");
    for (const auto *id : {"Org.omarchy.streamhub-custom-fixture-7", "org.omarchy.streamhub-Custom-fixture",
                           "org.omarchy.streamhub-custom-fiXture-7"}) {
        fixture.windows = window(91, id) + sync5;
        CHECK(app().empty());
    }
    fixture.windows = window(91, "streamhub") + window(92, "firefox") + sync5;
    CHECK(app().empty());
    fixture.windows = window(91, "streamhub") + frame(91,6,{}) + window(92, "firefox") + sync5;
    CHECK(app() == "firefox");
    fixture.windows = window(91, "streamhub") + frame(91,4,words({4,1})) + sync5;
    CHECK(app().empty());
    for (const auto &id : {""s, "streamhub\0more"s, std::string(256,'a'), "not\xff"s}) {
        fixture.windows = window(91, id) + sync5;
        CHECK(app().empty());
    }
    const auto active = window(91, "streamhub");
    fixture.windows = frame(1,1,words({3})) + active + sync5;
    CHECK(app() == "streamhub");
    for (const auto &bad : {sync5, active, active + frame(91,4,words({8,2})) + sync5,
                            active + frame(91,1,words({0xffffffff})) + sync5,
                            active + frame(1,0,{}) + sync5, active + words({91, (9u<<16)}) + sync5,
                            active + frame(99,4,words({4,2})) + sync5,
                            active + frame(91,5,words({2})) + sync5,
                            active + frame(2,1,words({7})) + global + sync5,
                            active + frame(2,1,words({7})) + sync5, active + active + sync5}) {
        fixture.windows = bad;
        CHECK(app().empty());
    }
    fixture.windows = active;
    for (int i = 0; i < 1024; ++i) fixture.windows += frame(91,5,{});
    fixture.windows += sync5;
    CHECK(app().empty());
    reset();
    for (const auto &bad : {sync3, global + global + sync3, words({2,0}), global}) {
        fixture.registryReply = bad;
        CHECK(app().empty());
    }
}

static void pinChecks() {
    reset();
    CHECK(pin());
    fixture.status = ok(R"({"other":{"message":"a: \"b\"", "v":1},)"s + secure.substr(1));
    CHECK(pin());
    for (const auto &bad : {""s, "{}"s, "SKIP\x1e"s, ok("[]"), ok(secure + "{}"), ok(secure + "\0"s),
                            ok(R"({"locked":false,)"s + secure.substr(1)),
                            ok(R"({"l\u006fcked":false,)"s + secure.substr(1)),
                            ok(R"({"locked\u0000other":true,)"s + secure.substr(secure.find(',')+1))}) {
        fixture.status = bad;
        CHECK(!pin());
    }
    for (const auto &key : {"locked", "secure", "sessionLocked", "authenticating", "realScreens"}) {
        auto bad = secure;
        const size_t pos = bad.find(':' , bad.find(key)) + 1;
        const size_t length = bad.find(',',pos) - pos;
        const std::string wrong = key == "realScreens"s ? "2" : key == "authenticating"s ? "true" : "false";
        fixture.status = ok(std::string(bad).replace(pos, length, wrong));
        CHECK(!pin());
        fixture.status = ok(std::string(bad).replace(pos, length, key == "realScreens"s ? "true" : "1"));
        CHECK(!pin());
    }
}

int main() {
    setenv("XDG_RUNTIME_DIR", runtime, 1);
    setenv("OMARCHY_PATH", "/usr/share/omarchy", 1);
    setenv("WAYLAND_DISPLAY", "wayland-0", 1);
    shellChecks();
    windowChecks();
    pinChecks();
    std::puts("PASS native foreground, lock, panel and PIN fixtures");
}
#else
// Invoked only by test-native-focus.py from a private temporary directory.
int main(int argc, char **argv) {
    CHECK(argc == 3);
    const std::string kind = argv[1], expected = argv[2];
    if (kind == "app") CHECK(tvremote::unlockedApp(runtime) == expected);
    else if (kind == "pin") CHECK(tvremote::pinSession(runtime) == (expected == "yes"));
    else CHECK(false);
    CHECK(utilities == 0);
}
#endif
