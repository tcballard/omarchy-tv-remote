#include "receiver.h"

#include <algorithm>
#include <array>
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace tvremote {
namespace {

using namespace std::literals;
enum class Kind { Home, Video, Music, Live, Photos, Browser };
constexpr const char *labels[]{"Home", "Video", "Music", "Live", "Photos", "Browser"};

template<typename T>
bool includes(const T &list, std::string_view item) {
    return std::find(std::begin(list), std::end(list), item) != std::end(list);
}

Kind kind(const std::string &app) {
    constexpr std::string_view music[]{"spotify", "com.spotify.client", "flowtunes", "org.gnome.music"};
    constexpr std::string_view photos[]{"omaview", "nsxiv", "sxiv"};
    constexpr std::string_view browsers[]{"firefox", "org.mozilla.firefox", "chromium", "google-chrome",
                                          "org.gnome.epiphany", "brave-browser"};
    if (isNative(app)) return Kind::Video;
    if (includes(music, app)) return Kind::Music;
    if (app == "hypnotix") return Kind::Live;
    if (includes(photos, app)) return Kind::Photos;
    if (includes(browsers, app) || isWeb(app)) return Kind::Browser;
    return Kind::Home;
}

struct Action {
    std::string_view name;
    int first;
    Kind scope = Kind::Home;
    int second = 0;
};

// Keep the same fixed set of keys as the paired controller. The TV's
// labwc bindings use PROG1 and PROG2 for volume and F13–F15 for the shell.
constexpr Action actions[]{
    {"Left", KEY_LEFT}, {"Right", KEY_RIGHT}, {"Down", KEY_DOWN}, {"Up", KEY_UP},
    {"Select", KEY_ENTER}, {"Back", KEY_ESC}, {"Home", KEY_F13}, {"Apps", KEY_F14},
    {"Controls", KEY_F15}, {"Context", KEY_COMPOSE}, {"Play", KEY_PLAYPAUSE},
    {"Quieter", KEY_PROG2}, {"Louder", KEY_PROG1}, {"Mute", KEY_MUTE},
    {"Rewind", KEY_J, Kind::Video}, {"Forward", KEY_L, Kind::Video},
    {"Info", KEY_F8, Kind::Video}, {"Captions", KEY_S, Kind::Video},
    {"Previous", KEY_PREVIOUSSONG, Kind::Music}, {"Next", KEY_NEXTSONG, Kind::Music},
    {"Queue", KEY_LIST, Kind::Music}, {"Guide", KEY_EPG, Kind::Live},
    {"ChannelDown", KEY_CHANNELDOWN, Kind::Live}, {"ChannelUp", KEY_CHANNELUP, Kind::Live},
    {"Previous", KEY_LEFT, Kind::Photos}, {"Next", KEY_RIGHT, Kind::Photos},
    {"Rotate", KEY_LEFTSHIFT, Kind::Photos, KEY_DOT},
    {"BrowserBack", KEY_BACK, Kind::Browser}, {"BrowserForward", KEY_FORWARD, Kind::Browser},
    {"Refresh", KEY_F5, Kind::Browser},
};

} // namespace

bool isNative(const std::string &app) {
    return app == "streamhub" || app == "org.omarchy.streamhub-youtube";
}

bool isWeb(const std::string &app) {
    if (app == "streamhub-wpe" || isCustomWeb(app)) return true;
    constexpr auto prefix = "org.omarchy.streamhub-"sv;
    constexpr std::string_view suffixes[]{"wpe", "iplayer", "netflix", "prime", "disney", "max",
                                          "appletv", "twitch", "paramount", "itvx", "plex", "jellyfin"};
    return app.compare(0, prefix.size(), prefix) == 0 &&
           includes(suffixes, std::string_view(app).substr(prefix.size()));
}

bool agent(const std::string &app) {
    constexpr std::string_view agents[]{"org.omarchy.codex", "org.omarchy.claude", "org.omarchy.agent",
        "org.omarchy.grok", "org.omarchy.opencode", "org.omarchy.agy", "org.omarchy.makase"};
    return includes(agents, app);
}

const char *context(const std::string &app) {
    return labels[static_cast<int>(kind(app))];
}

bool eligible(const std::string &app) {
    const auto type = kind(app);
    return type == Kind::Music || type == Kind::Browser || agent(app);
}

bool setupKeyboard(int fd) {
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0) return false;
    for (const auto &a : actions) {
        if (ioctl(fd, UI_SET_KEYBIT, a.first) < 0 ||
            (a.second && ioctl(fd, UI_SET_KEYBIT, a.second) < 0)) return false;
    }
    uinput_setup setup{{BUS_VIRTUAL, 1, 1, 1}, "Omarchy TV remote", 0};
    return ioctl(fd, UI_DEV_SETUP, &setup) == 0 && ioctl(fd, UI_DEV_CREATE) == 0;
}

bool dispatch(int fd, const std::string &runtime, std::string_view name) {
    const auto match = std::find_if(std::begin(actions), std::end(actions),
                                    [name](const Action &a) { return a.name == name; });
    if (match == std::end(actions)) return false;
    if (match->scope == Kind::Home && name != "Play") return press(fd, match->first);

    const auto focused = unlockedApp(runtime);
    if (isWeb(focused) && name != "Play" && match->scope != Kind::Browser) return true;
    const Media media = snapshot(focused);
    if (isWeb(focused)) {
        const uint32_t required = name == "Play" ? 1 : name == "BrowserBack" ? 2 :
                                  name == "BrowserForward" ? 4 : 0;
        if (!media.matchesWeb(focused) || (media.controls && required && !(*media.controls & required)) ||
            unlockedApp(runtime) != focused) return true;
    } else if (isNative(focused)) {
        // Even a legacy PlaybackStatus lookup can span a focus change.
        // Never deliver its J/L/S shortcuts to the replacement window.
        if ((media.controls && !(*media.controls & 1)) || unlockedApp(runtime) != focused) return true;
    }
    // A focus or capability lookup can outlive the controller connection.
    // Recheck at delivery time. Directional taps above have no blocking lookup.
    if (disconnected()) return true;
    if (isNative(focused)) {
        if (media.controls && (name == "Play" || name == "Rewind" || name == "Forward")) {
            control(std::string(name), *media.controls);
            return true;
        }
        if (media.controls && name == "Captions" && !(*media.controls & 4)) return true;
    }
    if (name == "Play") return press(fd, KEY_PLAYPAUSE);
    const auto scope = kind(media.app);
    if (name == "Rotate" && media.app != "sxiv" && media.app != "nsxiv") return true;
    for (const auto &a : actions) {
        if (a.name == name && a.scope == scope) return press(fd, a.first, a.second);
    }
    return true;
}

} // namespace tvremote
