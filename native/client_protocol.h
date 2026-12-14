#pragma once

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>

namespace tvremote::link {
using View = std::string_view;
constexpr size_t maxCommand = 2400;
constexpr size_t maxUpdate = sizeof("Theme #000000 #000000 #000000") - 1;

inline bool oneOf(View value, std::initializer_list<View> allowed) {
    return std::find(allowed.begin(), allowed.end(), value) != allowed.end();
}

inline bool take(View &line, View prefix) {
    if (line.substr(0, prefix.size()) != prefix) return false;
    line.remove_prefix(prefix.size());
    return true;
}

inline bool grant(View token) {
    return token.size() == 12 && token.find_first_not_of("0123456789abcdef") == View::npos;
}

inline bool command(View line, bool extended) {
    if (oneOf(line, {"Left", "Right", "Up", "Down", "Select", "Back", "Home", "Apps", "Controls",
                     "Play", "Quieter", "Louder", "Mute", "Context", "Rewind", "Forward", "Info",
                     "Captions", "Previous", "Next", "Queue", "Guide", "ChannelDown", "ChannelUp",
                     "Rotate", "BrowserBack", "BrowserForward", "Refresh"}))
        return true;
    if (!extended) return false;
    if (take(line, "Edit ") || take(line, "Dismiss ")) return grant(line);
    if (!take(line, "Text ") || !grant(line.substr(0, 12))) return false;
    line.remove_prefix(12);
    if (!take(line, " 0 ") && !take(line, " 1 ")) return false;
    constexpr View encoded = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.!~*'()%-";
    return !line.empty() && line.size() <= 2370 && line.find_first_not_of(encoded) == View::npos;
}

inline bool keyboard(View line) {
    if (!take(line, "Keyboard ")) return false;
    if (line == "off") return true;
    return grant(line.substr(0, 12)) &&
           oneOf(line.substr(12), {"", " masked", " pin", " keypad", " search", " query"});
}

inline bool theme(View line) {
    if (!take(line, "Theme")) return false;
    for (int i = 0; i < 3; ++i) {
        if (!take(line, " #") || line.size() < 6 ||
            line.substr(0, 6).find_first_not_of("0123456789abcdefABCDEF") != View::npos)
            return false;
        line.remove_prefix(6);
    }
    return line.empty();
}

inline bool mask(View text) {
    if (text.empty() || text.size() > 2 || text.find_first_not_of("0123456789") != View::npos)
        return false;
    return text.size() == 1 || (text.front() != '0' && text <= "63");
}

// Two independent handshakes protect retained v1 QML and older receivers.
// Only return recognized ASCII frames. Editing contents travel to SSH only.
struct Protocol {
    bool uiV2;
    bool ready = false;
    bool extended = false;

    bool update(View line, std::string &out) {
        if (line.size() > maxUpdate) return false;
        if (!ready) {
            if (line != "Ready" && line != "Ready v2") return false;
            extended = uiV2 && line == "Ready v2";
            ready = true;
            out = "READY";
        } else if (line == "Typed" || line == "Rejected" || keyboard(line)) {
            out = extended ? line : View();
        } else if (take(line, "State ")) {
            const auto space = line.find(' ');
            if (space == View::npos ||
                !oneOf(line.substr(0, space), {"Home", "Video", "Music", "Live", "Photos", "Browser"}))
                return false;
            const auto controls = line.find(' ', space + 1);
            if (!oneOf(line.substr(space + 1, controls - space - 1), {"Muted", "Sound", "None"}))
                return false;
            if (controls != View::npos && !mask(line.substr(controls + 1))) return false;
            out = "STATE ";
            out += extended ? line : line.substr(0, controls);
        } else if (theme(line)) {
            out = "THEME ";
            out += line.substr(6);
        } else {
            return false;
        }
        return true;
    }
};
} // namespace tvremote::link
