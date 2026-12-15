#include "platform.h"

#include <gio/gio.h>
#include <chrono>
#include <memory>
#include <mutex>
#include <string_view>

namespace tvremote {
namespace {

constexpr auto hub = "org.mpris.MediaPlayer2.streamhub";
constexpr auto hubPath = "/org/mpris/MediaPlayer2";
constexpr auto hubInterface = "org.omarchy.StreamHub";
constexpr auto player = "org.mpris.MediaPlayer2.Player";
constexpr auto web = "org.omarchy.StreamHub.Web";
constexpr auto webPath = "/org/omarchy/StreamHub/Web";
constexpr auto properties = "org.freedesktop.DBus.Properties";
constexpr auto daemon = "org.freedesktop.DBus";
constexpr uint32_t activeBit = 1, seekBit = 2, nativeMask = 63, webMask = 1 | 2 | 4 | 32;
constexpr int nativeMs = 350, webMs = 150;
using Clock = std::chrono::steady_clock;
using Bus = std::shared_ptr<GDBusConnection>;

int remaining(Clock::time_point end) {
    return int(std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now()).count());
}

// The receiver pins DBUS_SESSION_BUS_ADDRESS before starting either thread.
// Never try autolaunch, a fallback address or the system bus. Bound the initial
// connection as well as RPCs, including a socket that stalls on authentication.
Bus openBus(int timeout) {
    const char *address = g_getenv("DBUS_SESSION_BUS_ADDRESS");
    if (!address || !g_str_has_prefix(address, "unix:path=/") || g_strstr_len(address, -1, ";"))
        return {};
    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    g_autoptr(GSource) timer = g_timeout_source_new(timeout);
    g_source_set_callback(timer, [](gpointer data) -> gboolean {
        g_cancellable_cancel(G_CANCELLABLE(data));
        return G_SOURCE_REMOVE;
    }, cancel, nullptr);
    g_source_attach(timer, context);
    struct Pending {
        GDBusConnection *connection = nullptr;
        bool done = false;
    } pending;
    g_main_context_push_thread_default(context);
    constexpr auto flags = GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                                G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION);
    g_dbus_connection_new_for_address(address, flags, nullptr, cancel,
        [](GObject *, GAsyncResult *result, gpointer data) {
            auto &p = *static_cast<Pending *>(data);
            p.connection = g_dbus_connection_new_for_address_finish(result, nullptr);
            p.done = true;
        }, &pending);
    while (!pending.done) g_main_context_iteration(context, true);
    g_source_destroy(timer);
    g_main_context_pop_thread_default(context);
    if (!pending.connection) return {};
    g_dbus_connection_set_exit_on_close(pending.connection, false);
    return Bus(pending.connection, g_object_unref);
}

// GDBusConnection allows concurrent calls. Lock only acquisition, so a slow
// status probe cannot block a button press on an established connection.
Bus sessionBus(Clock::time_point end) {
    static std::timed_mutex mutex;
    static Bus connection;
    std::unique_lock lock(mutex, end);
    if (!lock) return {};
    if (!connection || g_dbus_connection_is_closed(connection.get())) {
        const int timeout = remaining(end);
        if (timeout <= 0) return {};
        connection = openBus(timeout);
    }
    return connection;
}

struct Request {
    const Clock::time_point end;
    const Bus bus;
    explicit Request(int ms, const Bus &pinned = {})
        : end(Clock::now() + std::chrono::milliseconds(ms)), bus(pinned ? pinned : sessionBus(end)) {}

    GVariant *call(const char *name, const char *path, const char *interface, const char *method,
                   GVariant *args, const char *replyType, GError **error = nullptr) const {
        g_autoptr(GVariant) owned = g_variant_ref_sink(args);
        const int timeout = remaining(end);
        if (!bus || timeout <= 0) return nullptr;
        return g_dbus_connection_call_sync(bus.get(), name, path, interface, method, owned,
            G_VARIANT_TYPE(replyType), G_DBUS_CALL_FLAGS_NO_AUTO_START, timeout, nullptr, error);
    }

    std::string owner(const char *service = hub) const {
        g_autoptr(GVariant) reply = call(daemon, "/org/freedesktop/DBus", daemon,
            "GetNameOwner", g_variant_new("(s)", service), "(s)");
        if (!reply) return {};
        const char *name = nullptr;
        g_variant_get(reply, "(&s)", &name);
        return g_dbus_is_unique_name(name) ? name : "";
    }
};

bool busError(const GError *error, GDBusError code) {
    return g_error_matches(error, G_DBUS_ERROR, code);
}

Media unavailable() { return {"", 0, 0u}; }

Media legacyPlayer(const Request &request, const std::string &app) {
    g_autoptr(GVariant) reply = request.call(hub, hubPath, properties, "Get",
        g_variant_new("(ss)", player, "PlaybackStatus"), "(v)");
    if (!reply) return unavailable();
    g_autoptr(GVariant) status = nullptr;
    g_variant_get(reply, "(v)", &status);
    if (!g_variant_is_of_type(status, G_VARIANT_TYPE_STRING)) return unavailable();
    const std::string_view state(g_variant_get_string(status, nullptr));
    if (state == "Playing" || state == "Paused") return {app, 0, std::nullopt};
    if (state == "Stopped") return {"", 0, std::nullopt};
    return unavailable();
}

// Editing and text must share both the sender connection and the receiving
// process. Never send a draft to a replacement that acquired the same name.
std::timed_mutex editorMutex;
uint32_t editSession = 0;
std::weak_ptr<GDBusConnection> editBus;
std::string editOwner;

bool validText(const std::string &value, bool submit) {
    if (value.empty() || value.size() > 768 || !g_utf8_validate(value.data(), value.size(), nullptr))
        return false;
    int units = 0;
    bool content = false;
    for (const auto *p = value.c_str(); *p; p = g_utf8_next_char(p)) {
        const auto c = g_utf8_get_char(p);
        units += c > 0xffff ? 2 : 1;
        if (units > 192 || g_unichar_iscntrl(c) || c == 0x2028 || c == 0x2029) return false;
        if (!g_unichar_isspace(c)) content = true;
    }
    return !submit || content;
}

bool accepted(GVariant *reply) {
    if (!reply) return false;
    gboolean result = false;
    g_variant_get(reply, "(b)", &result);
    return result;
}

} // namespace

Media snapshot(const std::string &app) {
    const bool browser = isWeb(app);
    if (!browser && !isNative(app)) return {app, 0, std::nullopt};
    Request request(browser ? webMs : nativeMs);
    // Custom services postdate the Web API. Pin GetAll to its unique owner
    // and reject a handoff, all within the existing browser deadline.
    const bool custom = isCustomWeb(app);
    const auto owner = custom ? request.owner(web) : std::string{};
    if (custom && owner.empty()) return unavailable();
    const auto destination = custom ? owner.c_str() : (browser ? web : hub);
    g_autoptr(GError) error = nullptr;
    g_autoptr(GVariant) reply = request.call(destination, browser ? webPath : hubPath,
        properties, "GetAll", g_variant_new("(s)", browser ? web : hubInterface), "(a{sv})", &error);
    if (!reply) {
        if (browser && !custom && (busError(error, G_DBUS_ERROR_SERVICE_UNKNOWN) ||
                                   busError(error, G_DBUS_ERROR_NAME_HAS_NO_OWNER)))
            return {app, 0, std::nullopt}; // Older browser has no bus name.
        if (!browser && (busError(error, G_DBUS_ERROR_UNKNOWN_INTERFACE) ||
                         busError(error, G_DBUS_ERROR_UNKNOWN_METHOD)))
            return legacyPlayer(request, app);
        return unavailable();
    }

    g_autoptr(GVariant) dict = g_variant_get_child_value(reply, 0);
    std::optional<uint32_t> session, controls;
    bool matched = false;
    GVariantIter iter;
    g_variant_iter_init(&iter, dict);
    const char *key = nullptr;
    GVariant *value = nullptr;
    while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
        g_autoptr(GVariant) field = value;
        const std::string_view property(key);
        if (browser && property == "AppId") {
            if (matched || !g_variant_is_of_type(field, G_VARIANT_TYPE_STRING) ||
                app != g_variant_get_string(field, nullptr)) return unavailable();
            matched = true;
        } else if (property == "SearchSession" ||
                   property == (browser ? "BrowserControls" : "PlaybackControls")) {
            auto &out = property == "SearchSession" ? session : controls;
            if (out || !g_variant_is_of_type(field, G_VARIANT_TYPE_UINT32)) return unavailable();
            out = g_variant_get_uint32(field);
        }
    }
    if (browser) {
        if (!matched || !controls || (*controls & ~webMask)) return unavailable();
        if (custom) {
            if (!session || request.owner(web) != owner) return unavailable();
            // Never carry an editor grant across a bus reconnect or a change
            // of browser owner, even for the same ID and session number.
            const auto guid = g_dbus_connection_get_guid(request.bus.get());
            const auto client = g_dbus_connection_get_unique_name(request.bus.get());
            if (!guid || !g_dbus_is_guid(guid) || !client || !g_dbus_is_unique_name(client))
                return unavailable();
            return {app, *session, controls, std::string(guid) + client + owner};
        }
        return {app, session.value_or(0), controls};
    }
    if (!controls && !session) return legacyPlayer(request, app);
    if (!controls || !session || (*controls & ~nativeMask)) return unavailable();
    return {(*controls & activeBit) ? app : "", *session, controls};
}

bool edit(uint32_t session, bool active) {
    if (!session) return false;
    Request request(nativeMs);
    std::unique_lock lock(editorMutex, request.end);
    if (!lock || !request.bus) return false;
    if (!active && (session != editSession || request.bus != editBus.lock())) return false;
    const auto owner = active ? request.owner() : editOwner;
    if (active && disconnected()) return false;
    editSession = 0;
    if (owner.empty()) return false;
    g_autoptr(GVariant) reply = request.call(owner.c_str(), hubPath, hubInterface, "RemoteEditing",
        g_variant_new("(ub)", session, active), "(b)");
    if (active && !reply) {
        // The app may already have hidden its keyboard. The original deadline
        // can be exhausted, so release just this sender on the original owner
        // with a fresh, short budget. Never retry the edit or reconnect.
        Request cleanup(100, request.bus);
        g_autoptr(GVariant) ignored = cleanup.call(owner.c_str(), hubPath, hubInterface, "RemoteEditing",
            g_variant_new("(ub)", session, false), "(b)");
        return false;
    }
    if (!accepted(reply)) return false;
    if (active) {
        editSession = session;
        editBus = request.bus;
        editOwner = owner;
    }
    return true;
}

bool searchText(uint32_t session, const std::string &value, bool submit) {
    if (!session || !validText(value, submit)) return false;
    Request request(nativeMs);
    std::unique_lock lock(editorMutex, request.end);
    if (!lock || !request.bus || session != editSession || request.bus != editBus.lock() ||
        request.owner() != editOwner || disconnected()) return false;
    g_autoptr(GVariant) reply = request.call(editOwner.c_str(), hubPath, hubInterface, "SearchText",
        g_variant_new("(usb)", session, value.c_str(), submit), "(b)");
    if (!accepted(reply)) return false;
    editSession = 0;
    return true;
}

void control(const std::string &action, uint32_t controls) {
    if (!(controls & activeBit) || (controls & ~nativeMask)) return;
    const bool play = action == "Play";
    if (!play && (!(controls & seekBit) || (action != "Rewind" && action != "Forward"))) return;
    Request request(nativeMs);
    if (!request.bus || disconnected()) return;
    const gint64 offset = action == "Rewind" ? -10000000 : 10000000;
    // A null callback requests no reply from GDBus. The next state sample
    // reports what the player actually did. Never retry a toggle or seek.
    g_dbus_connection_call(request.bus.get(), hub, hubPath, player, play ? "PlayPause" : "Seek",
        play ? nullptr : g_variant_new("(x)", offset), nullptr,
        G_DBUS_CALL_FLAGS_NO_AUTO_START, nativeMs, nullptr, nullptr, nullptr);
}

} // namespace tvremote
