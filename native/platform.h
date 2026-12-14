#pragma once

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>

namespace tvremote {

struct Media {
    std::string app;
    uint32_t session = 0;
    std::optional<uint32_t> controls;
};

bool isNative(const std::string &app);
bool isWeb(const std::string &app);
std::string utility(std::initializer_list<const char *> argv);
std::string unlockedApp(const std::string &runtime);
bool pinSession(const std::string &runtime);
std::string audio();
Media snapshot(const std::string &app);
bool edit(uint32_t session, bool active);
bool searchText(uint32_t session, const std::string &value, bool submit);
void control(const std::string &action, uint32_t controls);

} // namespace tvremote
