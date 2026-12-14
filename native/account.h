#pragma once
#include <string_view>

namespace tvremote {
inline bool validAccount(std::string_view name) {
    constexpr std::string_view initial = "abcdefghijklmnopqrstuvwxyz_";
    constexpr std::string_view allowed = "abcdefghijklmnopqrstuvwxyz_0123456789-";
    return !name.empty() && name.size() <= 32 && name != "root" &&
           initial.find(name[0]) != initial.npos && name.find_first_not_of(allowed) == name.npos;
}
} // namespace tvremote
