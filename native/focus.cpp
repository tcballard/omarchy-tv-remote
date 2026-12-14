#include "platform.h"

#include <json-c/json.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace tvremote {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr size_t maxReply = 4096;

// A fresh, single-purpose connection for every query. The deadline covers
// the whole exchange, even when a peer sends an incomplete byte at a time.
class Connection {
    int fd = -1;
    const Clock::time_point deadline = Clock::now() + 150ms;

    bool ready(short events) const {
        for (;;) {
            const auto wait = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
            if (wait.count() <= 0) return false;
            pollfd pfd{fd, events, 0};
            const int result = poll(&pfd, 1, static_cast<int>(wait.count()));
            if (result < 0 && errno == EINTR) continue;
            return result > 0 && (pfd.revents & (events | POLLHUP)) && Clock::now() < deadline;
        }
    }

public:
    Connection() = default;
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;
    ~Connection() { if (fd >= 0) close(fd); }

    bool open(const std::string &path, ucred *shell = nullptr) {
        sockaddr_un address{};
        if (path.size() >= sizeof address.sun_path) return false;
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
        fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (fd < 0 || connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0)
            return false;
        ucred peer{};
        socklen_t length = sizeof peer;
        if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0 || length != sizeof peer ||
            peer.uid != getuid() || peer.pid <= 0) return false;
        if (shell) {
            if (shell->pid && (peer.pid != shell->pid || peer.gid != shell->gid)) return false;
            *shell = peer;
        }
        return true;
    }

    bool writeAll(std::string_view data) const {
        while (!data.empty() && Clock::now() < deadline) {
            const ssize_t n = send(fd, data.data(), data.size(), MSG_NOSIGNAL);
            if (n > 0) data.remove_prefix(static_cast<size_t>(n));
            else if (n < 0 && errno == EINTR) continue;
            else if (n >= 0 || errno != EAGAIN || !ready(POLLOUT)) return false;
        }
        return data.empty();
    }

    ssize_t readSome(char *data, size_t capacity) const {
        while (Clock::now() < deadline) {
            const ssize_t n = recv(fd, data, capacity, 0);
            if (n >= 0) return n;
            if (errno == EINTR) continue;
            if (errno != EAGAIN || !ready(POLLIN)) break;
        }
        return -1;
    }
};

bool envMatches(const char *key, const std::string &expected) {
    const char *value = std::getenv(key);
    return value && value == expected;
}

enum class Query { Locked, Panel, Status };

struct ShellProbe {
    std::string display;
    std::string address;
    ucred peer{};

    bool init(const std::string &runtime) {
        if (runtime.empty() || runtime.front() != '/' || runtime.find('\0') != std::string::npos ||
            !envMatches("XDG_RUNTIME_DIR", runtime) || !envMatches("WAYLAND_DISPLAY", "wayland-0") ||
            !envMatches("OMARCHY_PATH", "/usr/share/omarchy")) return false;
        struct stat info{};
        if (lstat(runtime.c_str(), &info) || !S_ISDIR(info.st_mode) || info.st_uid != getuid() ||
            (info.st_mode & 0077)) return false;
        display = runtime + "/wayland-0";
        if (lstat(display.c_str(), &info) || !S_ISSOCK(info.st_mode) || info.st_uid != getuid())
            return false;
        // The packaged display address takes precedence. The old name is
        // Qt.md5("/usr/share/omarchy/shell\nwayland-0").slice(0, 16).
        for (const auto *suffix : {"/omarchy-shell-display-wayland-0.sock",
                                   "/omarchy-shell-ef8befff1aa75053.sock"}) {
            const auto path = runtime + suffix;
            if (!lstat(path.c_str(), &info)) {
                if (!S_ISSOCK(info.st_mode) || info.st_uid != getuid()) return false;
                address = path;
                break;
            }
            if (errno != ENOENT) return false;
        }
        return true;
    }

    std::string read(Query query) {
        const char *target = query == Query::Panel ? "shell" : "lock";
        const char *method = query == Query::Panel ? "makaseOpen" :
                             query == Query::Locked ? "isLocked" : "status";
        // Legacy fallback only when neither socket exists. Never switch
        // transports after a failed, ambiguous, or partially answered call.
        if (address.empty()) return utility({"omarchy-shell", target, method});
        Connection conn;
        if (!conn.open(address, &peer) ||
            !conn.writeAll(std::string(target) + '\x1f' + method + '\x1e')) return {};
        std::array<char, maxReply + 1> bytes;
        size_t length = 0;
        for (;;) {
            const auto n = conn.readSome(bytes.data() + length, bytes.size() - length);
            if (n < 0) return {};
            if (!n) break;
            length += static_cast<size_t>(n);
            if (length > maxReply) return {};
        }
        const std::string_view frame(bytes.data(), length);
        if (query == Query::Panel && frame == "SKIP\x1e") return "no"; // optional Today overlay
        if (length < 4 || frame.substr(0, 3) != "OK\x1f" || frame.back() != '\x1e') return {};
        const auto value = frame.substr(3, length - 4);
        if (value.find_first_of("\0\x1e\x1f", 0, 3) != std::string_view::npos) return {};
        return std::string(value);
    }
};

// Wayland uses native-endian, four-byte-aligned words. Copy them to avoid
// depending on the alignment of incoming buffers.
uint32_t word(const char *data) {
    uint32_t value;
    std::memcpy(&value, data, sizeof value);
    return value;
}

void append(std::string &packet, std::initializer_list<uint32_t> fields) {
    packet.append(reinterpret_cast<const char *>(fields.begin()), fields.size() * sizeof(uint32_t));
}

constexpr char manager[] = "zwlr_foreign_toplevel_manager_v1";
constexpr size_t padded(size_t n) { return (n + 3) & ~size_t(3); }

struct Window {
    std::string app;
    bool active = false;
};

class Foreground {
    Connection conn;
    std::array<char, 8192> buffer;
    size_t offset = 0, used = 0;
    uint32_t global = 0;
    std::unordered_map<uint32_t, Window> windows;

    bool take(char *dest, size_t count) {
        while (count) {
            if (offset == used) {
                const auto n = conn.readSome(buffer.data(), buffer.size());
                if (n <= 0) return false;
                offset = 0;
                used = static_cast<size_t>(n);
            }
            const size_t chunk = std::min(count, used - offset);
            std::memcpy(dest, buffer.data() + offset, chunk);
            offset += chunk;
            dest += chunk;
            count -= chunk;
        }
        return true;
    }

    bool registry(uint32_t op, std::string_view data) {
        if (op == 1) { // global_remove
            if (data.size() != 4) return false;
            return word(data.data()) != global; // never switch managers mid-snapshot
        }
        if (op != 0 || data.size() < 12) return false;
        const size_t n = word(data.data() + 4);
        if (!n || n > data.size() - 12 || padded(n) != data.size() - 12 || data[7+n] != '\0')
            return false;
        if (n == sizeof manager && !std::memcmp(data.data() + 8, manager, n)) {
            if (global || !word(data.data() + data.size() - 4)) return false;
            global = word(data.data());
        }
        return true;
    }

    bool toplevel(uint32_t id, uint32_t op, std::string_view data) {
        if (id == 4) {
            if (op != 0 || data.size() != 4) return false;
            const uint32_t handle = word(data.data());
            return handle > 5 && windows.try_emplace(handle).second;
        }
        const auto it = windows.find(id);
        if (it == windows.end()) return false;
        auto &window = it->second;
        if (op == 1) { // app_id
            if (data.size() < 4) return false;
            const size_t n = word(data.data());
            window.app.clear();
            if (n < 2 || n > 256 || padded(n) != data.size() - 4 || data[n+3] != '\0') return true;
            const auto raw = data.substr(4, n - 1);
            for (unsigned char c : raw) {
                if (c < 32 || c > 126) {
                    window.app.clear();
                    break;
                }
                window.app += static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a'-'A') : c);
            }
            // Legacy IDs are case-insensitive. Custom IDs must match WPE byte for byte.
            if (window.app != raw && isCustomWeb(window.app)) window.app.clear();
        } else if (op == 4) { // state replaces the entire previous array
            if (data.size() < 4 || word(data.data()) != data.size() - 4) return false;
            window.active = false;
            for (size_t i = 4; i < data.size(); i += 4)
                if (word(data.data()+i) == 2) window.active = true;
        } else if (op == 6) {
            if (!data.empty()) return false;
            windows.erase(it);
        } else if (op == 5) { // done
            return data.empty();
        } else if (op == 2 || op == 3) { // output_enter or output_leave
            return data.size() == 4;
        } else { // Only title remains in version 1. Ignore its contents.
            return op == 0 && data.size() >= 4 && padded(word(data.data())) == data.size() - 4;
        }
        return true;
    }

    bool roundtrip(std::string request, uint32_t callback) {
        append(request, {1, 12u << 16, callback}); // wl_display.sync
        if (!conn.writeAll(request)) return false;
        std::string data;
        size_t total = 0;
        for (unsigned i = 0; i < 1024; ++i) {
            char header[8];
            if (!take(header, sizeof header)) return false;
            const uint32_t id = word(header), tag = word(header + 4);
            const size_t size = tag >> 16;
            const uint32_t op = tag & 0xffff;
            if (!id || size < 8 || size % 4 || (total += size) > 1024 * 1024) return false;
            data.resize(size - 8);
            if (!take(data.data(), data.size())) return false;
            if (id == callback) return op == 0 && data.size() == 4 && global != 0;
            if (id == 1) {
                if (op != 1 || data.size() != 4) return false; // only wl_display.delete_id
            } else if (id == 2) {
                if (!registry(op, data)) return false;
            } else if (callback != 5 || !toplevel(id, op, data)) return false;
        }
        return false;
    }

public:
    std::string query(const std::string &display) {
        if (!conn.open(display)) return {};
        std::string request;
        append(request, {1, (12u << 16) | 1u, 2}); // wl_display.get_registry
        if (!roundtrip(std::move(request), 3)) return {};
        request.clear();
        constexpr uint32_t length = padded(sizeof manager);
        append(request, {2, (24u + length) << 16, global, sizeof manager});
        request.append(manager, sizeof manager);
        request.append(length - sizeof manager, '\0');
        append(request, {1, 4}); // bind manager at version 1
        if (!roundtrip(std::move(request), 5)) return {};
        const Window *active = nullptr;
        for (const auto &entry : windows) {
            if (!entry.second.active) continue;
            if (active) return {}; // never guess between active windows
            active = &entry.second;
        }
        return active ? active->app : std::string{};
    }
};

bool securePin(const std::string &text) {
    if (text.empty() || text.size() > maxReply || text.find('\0') != std::string::npos) return false;
    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new_ex(16), json_tokener_free);
    if (!parser) return false;
    json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    std::unique_ptr<json_object, decltype(&json_object_put)> root(
        json_tokener_parse_ex(parser.get(), text.data(), static_cast<int>(text.size())), json_object_put);
    if (!root || json_tokener_get_error(parser.get()) != json_tokener_success ||
        json_tokener_get_parse_end(parser.get()) != text.size() ||
        !json_object_is_type(root.get(), json_type_object)) return false;
    // json-c overwrites duplicate fields and truncates keys at decoded NULs.
    // Count members of this validated top-level object before trusting it.
    if (text.find("\\u0000") != std::string::npos) return false;
    int depth = 0, fields = 0;
    bool quoted = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted && c == '\\') ++i;
        else if (c == '"') quoted = !quoted;
        else if (!quoted) {
            if (c == '{' || c == '[') ++depth;
            else if (c == '}' || c == ']') --depth;
            else if (depth == 1 && c == ':') ++fields;
        }
    }
    if (fields != json_object_object_length(root.get())) return false;
    auto flag = [&](const char *key, bool expected) {
        const auto *value = json_object_object_get(root.get(), key);
        return json_object_is_type(value, json_type_boolean) && bool(json_object_get_boolean(value)) == expected;
    };
    const auto *screens = json_object_object_get(root.get(), "realScreens");
    return flag("locked", true) && flag("secure", true) && flag("sessionLocked", true) &&
           flag("authenticating", false) && json_object_is_type(screens, json_type_int) &&
           json_object_get_int64(screens) == 1;
}

} // namespace

std::string unlockedApp(const std::string &runtime) {
    ShellProbe probe;
    if (!probe.init(runtime) || probe.read(Query::Locked) != "false") return {};
    const auto panel = probe.read(Query::Panel);
    if (panel == "yes") return "org.omarchy.makase";
    if (panel != "no") return {};
    return Foreground().query(probe.display);
}

bool pinSession(const std::string &runtime) {
    ShellProbe probe;
    return probe.init(runtime) && securePin(probe.read(Query::Status));
}

} // namespace tvremote
