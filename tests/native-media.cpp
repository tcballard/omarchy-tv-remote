// Build with native/media.cpp, -I native, and pkg-config gio-2.0.
// Run only on an ephemeral bus with dbus-run-session -- ./native-media-test.
#include "platform.h"

#include <gio/gio.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace tvremote {
thread_local bool linkLost = false;
bool disconnected() { return linkLost; }

bool isNative(const std::string &app) {
    return app == "streamhub" || app == "org.omarchy.streamhub-youtube";
}
bool isWeb(const std::string &app) {
    return app == "streamhub-wpe" || app == "org.omarchy.streamhub-iplayer" || isCustomWeb(app);
}
} // namespace tvremote

namespace {
using namespace tvremote;
constexpr auto hub = "org.mpris.MediaPlayer2.streamhub";
constexpr auto hubPath = "/org/mpris/MediaPlayer2";
constexpr auto interface = "org.omarchy.StreamHub";
constexpr auto browser = "org.omarchy.StreamHub.Web";
constexpr auto webPath = "/org/omarchy/StreamHub/Web";
constexpr auto youtube = "org.omarchy.streamhub-youtube";
constexpr auto iplayer = "org.omarchy.streamhub-iplayer";
constexpr auto custom = "org.omarchy.streamhub-custom-test-7";
constexpr auto draft = "Café 🎥 & '%'";
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "media test failed at line %d\n", __LINE__); std::_Exit(1); } } while (false)

struct Fixture {
    std::mutex lock;
    std::string scenario, sender, webId = iplayer;
    uint32_t session = 0, mask = 0;
    int play = 0, edits = 0, texts = 0;
    std::vector<gint64> seeks;
    std::vector<bool> appliedWithoutReply;

    void set(const std::string &mode, uint32_t generation = 0, uint32_t flags = 0,
             const std::string &id = iplayer) {
        std::lock_guard guard(lock);
        scenario = mode;
        session = generation;
        mask = flags;
        webId = id;
    }

    GVariant *fields(bool web) const {
        GVariantBuilder dict;
        g_variant_builder_init(&dict, G_VARIANT_TYPE("a{sv}"));
        if (scenario != "empty") {
            if (web && scenario != "no-id")
                g_variant_builder_add(&dict, "{sv}", "AppId",
                    scenario == "bad-id" ? g_variant_new_boolean(true) :
                    g_variant_new_string(scenario == "mismatch" ? "streamhub-wpe" : webId.c_str()));
            if (scenario != "old-web")
                g_variant_builder_add(&dict, "{sv}", "SearchSession",
                    scenario == "bad-session" ? g_variant_new_int32(1) : g_variant_new_uint32(session));
            if (scenario == "duplicate")
                g_variant_builder_add(&dict, "{sv}", "SearchSession", g_variant_new_uint32(session));
            if (scenario != "no-mask")
                g_variant_builder_add(&dict, "{sv}", web ? "BrowserControls" : "PlaybackControls",
                    scenario == "bad-mask" ? g_variant_new_boolean(true) : g_variant_new_uint32(mask));
        }
        return g_variant_new("(a{sv})", &dict);
    }

    // A filter permits malformed test replies, unlike a registered fixed schema.
    static GDBusMessage *receive(GDBusConnection *connection, GDBusMessage *message,
                                 gboolean incoming, gpointer data) {
        if (!incoming || g_dbus_message_get_message_type(message) != G_DBUS_MESSAGE_TYPE_METHOD_CALL)
            return message;
        auto &self = *static_cast<Fixture *>(data);
        std::lock_guard guard(self.lock);
        g_autoptr(GDBusMessage) call = message;
        CHECK(g_dbus_message_get_flags(call) & G_DBUS_MESSAGE_FLAGS_NO_AUTO_START);
        const auto *sender = g_dbus_message_get_sender(call);
        CHECK(sender && g_dbus_is_unique_name(sender));
        if (self.sender.empty()) self.sender = sender;
        CHECK(self.sender == sender);
        const std::string_view path(g_dbus_message_get_path(call));
        const std::string_view api(g_dbus_message_get_interface(call));
        const std::string_view method(g_dbus_message_get_member(call));
        auto *args = g_dbus_message_get_body(call);
        GVariant *result = nullptr;
        const char *failure = nullptr;
        if (api == "org.freedesktop.DBus.Properties" && method == "GetAll") {
            CHECK(g_variant_is_of_type(args, G_VARIANT_TYPE("(s)")));
            const char *name = nullptr;
            g_variant_get(args, "(&s)", &name);
            CHECK((path == webPath && g_str_equal(name, browser)) ||
                  (path == hubPath && g_str_equal(name, interface)));
            if (path == webPath && self.webId == custom) {
                CHECK(g_strcmp0(g_dbus_message_get_destination(call),
                                g_dbus_connection_get_unique_name(connection)) == 0);
                // The daemon processes this ReleaseName before the otherwise
                // valid GetAll reply on the same ordered connection.
                if (self.scenario == "drop-name")
                    g_dbus_connection_call(connection, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                        "org.freedesktop.DBus", "ReleaseName", g_variant_new("(s)", browser),
                        nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, nullptr, nullptr, nullptr);
            }
            if (self.scenario == "silent") return nullptr;
            if (self.scenario == "legacy") failure = "org.freedesktop.DBus.Error.UnknownInterface";
            else if (self.scenario == "refused") failure = "org.freedesktop.DBus.Error.AccessDenied";
            else if (self.scenario == "bad-reply") result = g_variant_new("(s)", "wrong");
            else result = self.fields(path == webPath);
        } else if (api == "org.freedesktop.DBus.Properties" && method == "Get") {
            CHECK(path == hubPath && g_variant_is_of_type(args, G_VARIANT_TYPE("(ss)")));
            const char *name = nullptr, *field = nullptr;
            g_variant_get(args, "(&s&s)", &name, &field);
            CHECK(g_str_equal(name, "org.mpris.MediaPlayer2.Player") && g_str_equal(field, "PlaybackStatus"));
            result = g_variant_new("(v)", g_variant_new_string(self.mask == 1 ? "Playing" :
                                                              self.mask == 2 ? "Paused" : "Stopped"));
        } else if (api == interface) {
            CHECK(path == hubPath);
            guint32 session = 0;
            gboolean active = false;
            if (method == "RemoteEditing") {
                CHECK(g_variant_is_of_type(args, G_VARIANT_TYPE("(ub)")));
                g_variant_get(args, "(ub)", &session, &active);
                ++self.edits;
                if (self.scenario == "lost-edit") {
                    CHECK(session == self.session);
                    CHECK(g_strcmp0(g_dbus_message_get_destination(call),
                                    g_dbus_connection_get_unique_name(connection)) == 0);
                    // Apply both changes but lose both acknowledgements. A
                    // second timeout must not cause another cleanup attempt.
                    self.appliedWithoutReply.push_back(active);
                    return nullptr;
                }
            } else {
                CHECK(method == "SearchText" && g_variant_is_of_type(args, G_VARIANT_TYPE("(usb)")));
                const char *value = nullptr;
                g_variant_get(args, "(u&sb)", &session, &value, &active);
                CHECK(g_str_equal(value, draft) && active);
                ++self.texts;
            }
            result = g_variant_new("(b)", session == self.session && self.scenario != "deny");
        } else {
            CHECK(api == "org.mpris.MediaPlayer2.Player" && path == hubPath);
            CHECK(g_dbus_message_get_flags(call) & G_DBUS_MESSAGE_FLAGS_NO_REPLY_EXPECTED);
            if (method == "PlayPause") {
                CHECK(!args || g_variant_is_of_type(args, G_VARIANT_TYPE("()")));
                ++self.play;
            } else {
                CHECK(method == "Seek" && g_variant_is_of_type(args, G_VARIANT_TYPE("(x)")));
                gint64 offset = 0;
                g_variant_get(args, "(x)", &offset);
                self.seeks.push_back(offset);
            }
            // This peer applies controls but never acknowledges them.
            // A later GetAll on this same ordered connection is the barrier.
            return nullptr;
        }
        g_autoptr(GDBusMessage) reply = failure ?
            g_dbus_message_new_method_error_literal(call, failure, "fixture") :
            g_dbus_message_new_method_reply(call);
        if (result) g_dbus_message_set_body(reply, result);
        CHECK(g_dbus_connection_send_message(connection, reply, G_DBUS_SEND_MESSAGE_FLAGS_NONE, nullptr, nullptr));
        return nullptr;
    }
};

GDBusConnection *connect(const char *address) {
    constexpr auto flags = GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                                G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION);
    auto *connection = g_dbus_connection_new_for_address_sync(address, flags, nullptr, nullptr, nullptr);
    CHECK(connection);
    return connection;
}

void name(GDBusConnection *bus, const char *service, bool acquire) {
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", acquire ? "RequestName" : "ReleaseName",
        acquire ? g_variant_new("(su)", service, 4u) : g_variant_new("(s)", service),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, nullptr, nullptr);
    guint32 result = 0;
    CHECK(reply);
    g_variant_get(reply, "(u)", &result);
    CHECK(result == 1);
}

void check(const std::string &app, const std::string &reported, uint32_t session,
           std::optional<uint32_t> controls) {
    const auto media = snapshot(app);
    CHECK(media.app == reported && media.session == session && media.controls == controls);
}
} // namespace

int main() {
    const auto *address = g_getenv("DBUS_SESSION_BUS_ADDRESS");
    if (!address || !g_str_has_prefix(address, "unix:path=/tmp/dbus-") || g_strstr_len(address, -1, ";")) {
        std::fprintf(stderr, "Run this test under dbus-run-session.\n");
        return 2;
    }
    Fixture fixture;
    g_autoptr(GDBusConnection) service = connect(address);
    const auto filter = g_dbus_connection_add_filter(service, &Fixture::receive, &fixture, nullptr);
    check("firefox", "firefox", 0, std::nullopt);
    check(iplayer, iplayer, 0, std::nullopt);
    check(custom, "", 0, 0);
    check(youtube, "", 0, 0);
    name(service, hub, true);
    name(service, browser, true);
    fixture.set("current", UINT32_MAX, 0);
    check("streamhub", "", UINT32_MAX, 0);
    check(iplayer, iplayer, UINT32_MAX, 0);
    fixture.set("current", 0, 63);
    check(youtube, youtube, 0, 63);
    check(iplayer, "", 0, 0);
    fixture.set("old-web", 9, 39);
    check(iplayer, iplayer, 0, 39);
    for (auto scenario : {"mismatch", "no-id", "bad-id", "empty", "old-web"}) {
        fixture.set(scenario, 1, 1);
        if (fixture.scenario != "old-web") check(iplayer, "", 0, 0);
        else check(youtube, "", 0, 0);
    }
    for (auto scenario : {"no-mask", "bad-mask", "bad-session", "bad-reply", "duplicate", "refused"}) {
        fixture.set(scenario, 13, 3);
        check(iplayer, "", 0, 0);
        check(youtube, "", 0, 0);
    }
    fixture.set("current", 1, 64);
    check(youtube, "", 0, 0);
    fixture.set("legacy", 0, 1);
    check("streamhub", "streamhub", 0, std::nullopt);
    fixture.set("legacy", 0, 2);
    check(youtube, youtube, 0, std::nullopt);
    fixture.set("empty", 0, 0);
    check(youtube, "", 0, std::nullopt);

    fixture.set("current", 42, 3);
    std::thread probe([] {
        for (int i = 0; i < 20; ++i) {
            check(youtube, youtube, 42, 3);
            check(iplayer, iplayer, 42, 3);
        }
    });
    control("Play", 0);
    control("Play", 65);
    control("Forward", 1);
    control("Rewind", 2);
    control("Unknown", 63);
    control("Play", 33);
    control("Rewind", 3);
    control("Forward", 3);
    CHECK(!edit(0, true));
    CHECK(!searchText(42, draft, true));
    CHECK(edit(42, true));
    CHECK(!searchText(41, draft, true));
    CHECK(!searchText(42, " \t", false));
    CHECK(!searchText(42, "  ", true));
    CHECK(!searchText(42, std::string("a\0b", 3), true));
    CHECK(!searchText(42, "\xff", false));
    CHECK(!searchText(42, std::string(193, 'x'), false));
    CHECK(searchText(42, draft, true));
    CHECK(!searchText(42, draft, true));
    CHECK(edit(42, true));
    linkLost = true;
    control("Play", 33);
    control("Forward", 3);
    CHECK(!edit(42, true));
    CHECK(!searchText(42, draft, true));
    CHECK(edit(42, false)); // Cleanup still targets the original grant.
    linkLost = false;
    CHECK(!searchText(42, draft, true));
    probe.join();
    fixture.set("no-ack-controls", 42, 3);
    const auto controlsStart = std::chrono::steady_clock::now();
    control("Play", 33);
    control("Forward", 3);
    control("Rewind", 3);
    const auto controlUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - controlsStart).count();
    check(youtube, youtube, 42, 3);
    std::printf("Three controls with withheld replies in %lld us\n", static_cast<long long>(controlUs));
    std::fflush(stdout);
    CHECK(controlUs < 250000);
    fixture.set("deny", 42, 0);
    CHECK(!edit(42, true));
    fixture.set("lost-edit", 91, 0);
    const auto started = std::chrono::steady_clock::now();
    CHECK(!edit(91, true));
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(1));
    CHECK(!searchText(91, draft, true));
    CHECK(!edit(91, false));
    {
        std::lock_guard guard(fixture.lock);
        CHECK(fixture.appliedWithoutReply == std::vector<bool>({true, false}));
    }
    fixture.set("silent");
    const auto before = std::chrono::steady_clock::now();
    check(iplayer, "", 0, 0);
    const auto elapsed = std::chrono::steady_clock::now() - before;
    CHECK(elapsed < std::chrono::seconds(1));
    fixture.set("current", 42, 3);
    CHECK(edit(42, true));
    g_autoptr(GDBusConnection) replacement = connect(address);
    name(service, hub, false);
    name(replacement, hub, true);
    CHECK(!searchText(42, draft, true));
    CHECK(edit(42, false)); // Dismiss only the original editor.
    name(replacement, hub, false);
    for (auto scenario : {"old-web", "no-mask", "bad-session", "bad-id", "duplicate", "mismatch",
                          "refused", "legacy", "silent"}) {
        fixture.set(scenario, 17, 39, custom);
        check(custom, "", 0, 0);
    }
    fixture.set("current", 17, 39, custom);
    check("org.omarchy.streamhub-custom-test-8", "", 0, 0);
    const auto first = snapshot(custom);
    CHECK(first.matchesWeb(custom) && first.controls == 39 && first.session == 17);
    fixture.set("current", 0, 0, custom);
    const auto manual = snapshot(custom);
    CHECK(manual.matchesWeb(custom) && manual.webPeer == first.webPeer && !manual.session);
    fixture.set("drop-name", 17, 39, custom);
    check(custom, "", 0, 0);
    const auto newFilter = g_dbus_connection_add_filter(replacement, &Fixture::receive, &fixture, nullptr);
    name(replacement, browser, true);
    fixture.set("current", 17, 39, custom);
    const auto second = snapshot(custom);
    CHECK(second.matchesWeb(custom) && second.webPeer != first.webPeer && second.session == first.session);
    name(replacement, browser, false);
    g_dbus_connection_remove_filter(replacement, newFilter);
    check(custom, "", 0, 0);
    check(iplayer, iplayer, 0, std::nullopt);
    g_dbus_connection_remove_filter(service, filter);
    {
        std::lock_guard guard(fixture.lock);
        CHECK(fixture.play == 2 && fixture.edits == 8 && fixture.texts == 1);
        CHECK(fixture.seeks == std::vector<gint64>({-10000000, 10000000, 10000000, -10000000}));
    }
    std::puts("PASS native media, legacy MPRIS, WPE identity, deadlines, owner handoff and shared sender");
}
