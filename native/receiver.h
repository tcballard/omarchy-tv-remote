#pragma once

#include "platform.h"

#include <string_view>

namespace tvremote {

// Only these entry points touch a privileged input device. Tests use a pipe.
bool setupKeyboard(int fd);
bool press(int fd, int first, int second = 0);
bool sendText(const std::string &text, bool submit, bool pin);

const char *context(const std::string &app);
bool agent(const std::string &app);
bool eligible(const std::string &app);
bool dispatch(int fd, const std::string &runtime, std::string_view action);
std::string theme(const std::string &path);
std::optional<std::string> decodeText(std::string_view encoded);
int serve(int fd, const std::string &runtime, const std::string &palette, bool extended);

} // namespace tvremote
