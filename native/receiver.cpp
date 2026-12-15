#include "receiver.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace tvremote {

// A broken pipe reports HUP on its reader or ERR on its writer. SSH can
// also use a stream socket and shut down only its sending half. In either
// case unread bytes belong to the old connection, even when POLLIN is set.
bool disconnected() {
    pollfd endpoints[]{{STDIN_FILENO, POLLRDHUP, 0}, {STDOUT_FILENO, 0, 0}};
    int rc;
    do rc = poll(endpoints, 2, 0); while (rc < 0 && errno == EINTR);
    return rc != 0; // only hangup and error events were requested
}

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr const char *pinTarget = "@lock";
constexpr size_t maxFrame = 2400;
constexpr short transportLoss = POLLHUP | POLLRDHUP | POLLERR | POLLNVAL;

bool line(std::string text) {
    text += '\n';
    return write(STDOUT_FILENO, text.data(), text.size()) == ssize_t(text.size());
}

std::string newGrant() {
    unsigned char random[6];
    if (getrandom(random, sizeof random, 0) != sizeof random) return {};
    const char digits[] = "0123456789abcdef";
    std::string key;
    for (auto b : random) {
        key += digits[b >> 4];
        key += digits[b & 15];
    }
    return key;
}

struct Status {
    Media media;
    std::string candidate;
    std::optional<std::string> audio;
    std::string colors;
};

// Only one lookup in flight, no queue of commands and no shared input or
// editor state. Wake poll as soon as a probe finishes, including the first.
class Sampler {
    const std::string runtime, palette;
    const bool canType = access("/usr/bin/wtype", X_OK) == 0;
    std::mutex lock;
    std::condition_variable wake;
    bool stopping = false, requested = false, refresh = false;
    Status result;
    int signal = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    std::thread worker;

    Status sample(bool checkAudio) const {
        Status next;
        const auto app = unlockedApp(runtime);
        next.media = snapshot(app);
        if (isNative(app)) {
            if (next.media.session) next.candidate = app;
        } else if (canType && (!isWeb(app) || next.media.matchesWeb(app))) {
            if (eligible(app)) next.candidate = app;
            else if (app.empty() && pinSession(runtime)) next.candidate = pinTarget;
        }
        if (checkAudio) {
            next.audio = audio();
            next.colors = theme(palette);
        }
        if (isCustomWeb(app) && (!next.media.matchesWeb(app) || unlockedApp(runtime) != app)) {
            next.media = {"", 0, 0u};
            next.candidate.clear();
        }
        return next;
    }

    void run() {
        std::unique_lock guard(lock);
        while (true) {
            wake.wait(guard, [this] { return stopping || requested; });
            if (stopping) return;
            const bool checkAudio = refresh;
            requested = false;
            guard.unlock();
            auto data = sample(checkAudio);
            guard.lock();
            result = std::move(data);
            while (eventfd_write(signal, 1) < 0 && errno == EINTR) {}
        }
    }

public:
    Sampler(const std::string &dir, const std::string &themePath)
        : runtime(dir), palette(themePath), worker(&Sampler::run, this) {}
    ~Sampler() {
        {
            std::lock_guard guard(lock);
            stopping = true;
        }
        wake.notify_one();
        worker.join();
        if (signal >= 0) close(signal);
    }
    int descriptor() const { return signal; }
    void start(bool checkAudio) {
        std::lock_guard guard(lock);
        refresh = checkAudio;
        requested = true;
        wake.notify_one();
    }
    Status collect() {
        eventfd_t count;
        while (eventfd_read(signal, &count) < 0 && errno == EINTR) {}
        std::lock_guard guard(lock);
        return std::move(result);
    }
};

class KeyboardVisibility {
    static constexpr const char *name = "omarchy-keyboard-visible";
    const std::string path;
    int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
public:
    explicit KeyboardVisibility(const std::string &runtime) : path(runtime + "/" + name) {
        if (fd >= 0 && inotify_add_watch(fd, runtime.c_str(),
                          IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_DELETE) < 0) {
            close(fd);
            fd = -1;
        }
    }
    ~KeyboardVisibility() { if (fd >= 0) close(fd); }
    int descriptor() const { return fd; }
    bool changed() {
        alignas(inotify_event) char events[4096];
        auto count = read(fd, events, sizeof events);
        for (ssize_t offset = 0; offset < count;) {
            auto event = reinterpret_cast<const inotify_event *>(events + offset);
            if ((event->mask & IN_Q_OVERFLOW) || (event->len && event->name == std::string_view(name)))
                return true;
            offset += sizeof(inotify_event) + event->len;
        }
        return false;
    }
    bool visible() const {
        int file = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (file < 0) return false;
        char data[4];
        const auto n = read(file, data, sizeof data);
        close(file);
        return (n == 1 || (n == 2 && data[1] == '\n')) && data[0] == '1';
    }
};

class Editor {
    const std::string &runtime;
    const KeyboardVisibility &keyboard;
    const bool extended;
    std::string target, token, dismissed, webPeer;
    bool editing = false, suppressed = false, reported = false, lastVisible = false;
    uint32_t session = 0;

    bool focused() const { return unlockedApp(runtime) == target; }
    bool stillWeb() const {
        const Media current = snapshot(target);
        return current.matchesWeb(target) && current.webPeer == webPeer && current.session == session &&
               current.controls.has_value() == reported && focused();
    }
    void stopEdit(bool restore) {
        if (editing && isNative(target)) edit(session, false);
        if (suppressed && restore && focused()) utility({"omarchy-keyboard", "show"});
        suppressed = editing = false;
    }
    void hideKeyboard() {
        if (editing && !isNative(target) && keyboard.visible() && focused() && !disconnected()) {
            utility({"omarchy-keyboard", "hide"});
            suppressed = true;
        }
    }

    bool insert(std::string_view frame) const {
        if (frame.size() < 3 || (frame[0] != '0' && frame[0] != '1') || frame[1] != ' ') return false;
        const auto text = decodeText(frame.substr(2));
        if (!text) return false;
        if (target == pinTarget) {
            // Only the secure numeric keypad, never a general Return key.
            return text->size() == 6 && text->find_first_not_of("0123456789") == text->npos &&
                   pinSession(runtime) && !disconnected() && sendText(*text, false, true);
        }
        if (!focused()) return false;
        const bool submit = frame[0] == '1';
        if (isNative(target)) return editing && session && !disconnected() && searchText(session, *text, submit);
        if (!eligible(target) || (isWeb(target) && ((!editing && reported) || !stillWeb()))) return false;
        return !disconnected() && sendText(*text, submit, false);
    }

public:
    Editor(const std::string &dir, const KeyboardVisibility &osk, bool v2)
        : runtime(dir), keyboard(osk), extended(v2) {}
    ~Editor() { stopEdit(true); }

    bool sync(const Status &state) {
        const auto &next = state.candidate;
        const bool web = isWeb(next) && state.media.controls.has_value();
        const bool visible = keyboard.visible();
        const bool sameTarget = target == next && webPeer == state.media.webPeer;
        if (!sameTarget || session != state.media.session || reported != web) {
            const bool keepHidden = suppressed && sameTarget && state.media.session;
            stopEdit(sameTarget && !state.media.session);
            suppressed = keepHidden;
            dismissed.clear();
            if (next.empty() && !token.empty() && !line("Keyboard off")) return false;
            token.clear();
        }
        target = next;
        webPeer = state.media.webPeer;
        session = state.media.session;
        reported = web;
        hideKeyboard();
        if (!target.empty() && (token.empty() ||
            (!session && visible && !lastVisible && !suppressed && target != dismissed))) {
            const bool autoOpen = target != dismissed && (session || target == pinTarget || visible || agent(target));
            token = newGrant();
            if (token.empty()) return false;
            const char *mode = autoOpen ? " masked" : "";
            if (target == pinTarget) mode = autoOpen ? " pin" : " keypad";
            else if (isNative(target) && session && extended) mode = autoOpen ? " search" : " query";
            if (!line("Keyboard " + token + mode)) return false;
        }
        if (!session && !visible && lastVisible && !suppressed) dismissed.clear();
        lastVisible = visible;
        return true;
    }

    bool accept(std::string_view frame, bool &refresh) {
        const auto space = frame.find(' ');
        auto verb = frame.substr(0, space);
        frame.remove_prefix(space + 1);
        if (verb == "Text") {
            auto cut = frame.find(' ');
            // A late command must never consume a newly issued grant.
            if (token.empty() || frame.substr(0, cut) != token) return line("Rejected");
            bool success = cut != frame.npos && insert(frame.substr(cut + 1));
            // Keep an interrupted edit for teardown. Do not send a delayed
            // rejection or consume the grant on behalf of a departed peer.
            if (!success && disconnected()) return true;
            if (!success) stopEdit(true);
            suppressed = editing = false;
            dismissed = target;
            token.clear();
            refresh = true;
            return disconnected() || (line(success ? "Typed" : "Rejected") && line("Keyboard off"));
        }
        if (token.empty() || frame != token) return true;
        if (verb == "Edit") {
            if (target != pinTarget && focused() && !disconnected()) {
                if (isWeb(target)) editing = stillWeb();
                else editing = !isNative(target) || edit(session, true);
                hideKeyboard();
            }
        } else {
            stopEdit(true);
            dismissed = target;
            // Cancellation revokes every editor, including the PIN prompt
            // and manual browser input. A late Text cannot reuse the grant.
            token.clear();
            refresh = true;
            return disconnected() || line("Keyboard off");
        }
        return true;
    }
};

} // namespace

int serve(int fd, const std::string &runtime, const std::string &palette, bool extended) {
    if (!line(extended ? "Ready v2" : "Ready")) return 1;
    Sampler sampler(runtime, palette);
    if (sampler.descriptor() < 0) return 1;
    KeyboardVisibility keyboard(runtime);
    Editor editor(runtime, keyboard, extended);
    std::string sentState, sentColors, colors, sink = "None", partial;
    Clock::time_point due{}, stats{};
    bool busy = false, stale = false;
    while (true) {
        auto now = Clock::now();
        if (!busy && now >= due) {
            sampler.start(now >= stats);
            if (now >= stats) stats = now + 2s;
            due = now + 550ms;
            busy = true;
            stale = false;
        }
        pollfd fds[]{{STDIN_FILENO, POLLIN | POLLRDHUP, 0}, {sampler.descriptor(), POLLIN, 0},
                     {keyboard.descriptor(), POLLIN, 0}, {STDOUT_FILENO, 0, 0}};
        const int limit = busy ? -1 : int(std::chrono::ceil<std::chrono::milliseconds>(due - now).count());
        int rc = poll(fds, 4, limit);
        if (rc < 0 && errno == EINTR) continue;
        if (rc < 0) return 1;
        if ((fds[0].revents | fds[3].revents) & transportLoss) return 0;
        if (fds[0].revents & POLLIN) {
            char block[512];
            const auto n = read(STDIN_FILENO, block, sizeof block);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return n == 0 ? 0 : 1;
            for (ssize_t i = 0; i < n; ++i) {
                if (block[i] != '\n') {
                    if (partial.size() == maxFrame) return 1;
                    partial += block[i];
                    continue;
                }
                const auto &s = partial;
                if (s.compare(0, 5, "Edit ") == 0 || s.compare(0, 8, "Dismiss ") == 0 ||
                    s.compare(0, 5, "Text ") == 0) {
                    bool immediate = false;
                    if (!editor.accept(s, immediate)) return 1;
                    if (immediate) {
                        due = {};
                        stale = busy;
                    }
                } else {
                    if (!dispatch(fd, runtime, s)) return 1;
                    // A probe may have captured the previous window or search
                    // field before blocking on audio. Drop that result, without
                    // waiting here or queuing a probe per repeated direction.
                    const bool move = s == "Left" || s == "Right" || s == "Up" || s == "Down";
                    const bool navigate = s == "Home" || s == "Back" || s == "Apps" || s == "Select" ||
                        s == "Play" || s == "Context" || s == "Controls" || s == "BrowserBack" ||
                        s == "BrowserForward" || s == "Refresh";
                    if (busy && (navigate || move)) stale = true;
                    if (navigate || (busy && move) || s == "Up" || s == "Mute") {
                        due = std::min(due, Clock::now() + 120ms);
                        if (s == "Mute") stats = {};
                    }
                }
                partial.clear();
                // A foreground or media lookup can outlive the sender.
                // Drop any remaining batch and let the editor release its
                // grant. A single action goes straight back to poll.
                if (i + 1 < n && disconnected()) return 0;
            }
        }
        if (fds[2].revents && keyboard.changed()) due = {};
        if (fds[1].revents) {
            busy = false;
            auto sample = sampler.collect();
            // Sink and palette are independent of foreground focus. Keep
            // them for the replacement sample and preserve the 2 s cadence.
            if (sample.audio) {
                sink = std::move(*sample.audio);
                colors = std::move(sample.colors);
            }
            if (stale) continue;
            std::string state = std::string("State ") + context(sample.media.app) + " " + sink;
            if (extended && sample.media.controls) state += " " + std::to_string(*sample.media.controls);
            if (sentState != state && !line(state)) return 1;
            sentState = state;
            if (!colors.empty() && colors != sentColors && !line(colors)) return 1;
            sentColors = colors;
            if (!editor.sync(sample)) return 1;
        }
    }
}

} // namespace tvremote
