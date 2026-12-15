#pragma once

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

namespace tvremote {

// Match StreamHub's customId exactly. A syntactically valid window ID
// alone grants neither browser controls nor text entry.
inline bool isCustomWeb(std::string_view app) {
    constexpr std::string_view prefix = "org.omarchy.streamhub-";
    if (app.substr(0, prefix.size()) != prefix) return false;
    const auto id = app.substr(prefix.size());
    if (id.size() > 48 || id.substr(0, 7) != "custom-") return false;
    bool word = false;
    for (char c : id.substr(7)) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) word = true;
        else if (word && c == '-') word = false;
        else return false;
    }
    return word;
}

struct Media {
    std::string app;
    uint32_t session = 0;
    std::optional<uint32_t> controls;
    std::string webPeer{}; // Private to this receiver, never sent to a controller.

    bool matchesWeb(const std::string &focused) const {
        return app == focused && (!isCustomWeb(focused) || (controls && !webPeer.empty()));
    }
};

bool isNative(const std::string &app);
bool isWeb(const std::string &app);
std::string utility(std::initializer_list<const char *> argv);
std::string unlockedApp(const std::string &runtime);
bool pinSession(const std::string &runtime);
// Recheck the controller after blocking work, before delivering input.
// Cleanup of an existing editor must still work after a disconnect.
bool disconnected();
std::string audio();
Media snapshot(const std::string &app);
bool edit(uint32_t session, bool active);
bool searchText(uint32_t session, const std::string &value, bool submit);
void control(const std::string &action, uint32_t controls);

} // namespace tvremote
