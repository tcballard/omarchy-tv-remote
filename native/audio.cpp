#include "platform.h"

#include <pulse/pulseaudio.h>
#include <sys/stat.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>

namespace tvremote {
namespace {

// Keep the status probe on a local socket. Never fall back to another
// session, a network server or an autospawned daemon.
std::string pulseSocket() {
    if (const auto *server = std::getenv("PULSE_SERVER"); server && *server) {
        std::string_view path(server);
        if (path.substr(0, 5) == "unix:") path.remove_prefix(5);
        return std::string(path);
    }
    if (const auto *path = std::getenv("PULSE_RUNTIME_PATH"); path && *path)
        return std::string(path) + "/native";
    if (const auto *path = std::getenv("XDG_RUNTIME_DIR"); path && *path)
        return std::string(path) + "/pulse/native";
    return {};
}

void sinkInfo(pa_context *, const pa_sink_info *sink, int end, void *data) {
    if (end || !sink || !sink->name || !*sink->name || std::strcmp(sink->name, "auto_null") == 0)
        return;
    *static_cast<const char **>(data) = sink->mute ? "Muted" : "Sound";
}

} // namespace

std::string audio() {
    const auto socket = pulseSocket();
    struct stat status{};
    if (socket.empty() || socket.front() != '/' || socket.find_first_of(" \r\n\t") != std::string::npos
        || stat(socket.c_str(), &status) != 0 || !S_ISSOCK(status.st_mode))
        return "None";

    // One short-lived client per status refresh. A socket replacement or
    // a new default sink is picked up automatically, with no idle worker.
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + milliseconds(120);
    std::unique_ptr<pa_mainloop, decltype(&pa_mainloop_free)> loop(pa_mainloop_new(), pa_mainloop_free);
    if (!loop) return "None";
    const auto close = [](pa_context *context) {
        pa_context_disconnect(context);
        pa_context_unref(context);
    };
    std::unique_ptr<pa_context, decltype(close)> context(
        pa_context_new(pa_mainloop_get_api(loop.get()), "Omarchy TV Remote"), close);
    if (!context || pa_context_connect(context.get(), ("unix:" + socket).c_str(),
                                       PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0)
        return "None";

    // pa_mainloop_prepare takes microseconds. Share the same deadline
    // between the connection handshake and the sink query.
    const auto advance = [&] {
        const auto remaining = duration_cast<microseconds>(deadline - steady_clock::now()).count();
        return remaining > 0 && pa_mainloop_prepare(loop.get(), static_cast<int>(remaining)) >= 0
            && pa_mainloop_poll(loop.get()) >= 0 && pa_mainloop_dispatch(loop.get()) >= 0;
    };
    while (pa_context_get_state(context.get()) != PA_CONTEXT_READY) {
        if (!PA_CONTEXT_IS_GOOD(pa_context_get_state(context.get())) || !advance()) return "None";
    }

    // The server resolves the default and returns its name and mute bit in
    // a single reply, so a sink change cannot combine two devices' states.
    const char *result = "None";
    auto *op = pa_context_get_sink_info_by_name(context.get(), "@DEFAULT_SINK@", sinkInfo, &result);
    if (!op) return "None";
    while (pa_operation_get_state(op) == PA_OPERATION_RUNNING) {
        if (pa_context_get_state(context.get()) != PA_CONTEXT_READY || !advance()) {
            pa_operation_cancel(op);
            break;
        }
    }
    const bool complete = pa_operation_get_state(op) == PA_OPERATION_DONE;
    pa_operation_unref(op);
    return complete ? result : "None";
}

} // namespace tvremote
