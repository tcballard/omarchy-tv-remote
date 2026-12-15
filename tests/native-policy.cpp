// Run via tests/run-native-policy. Real protocol, poll loop, parser and Linux
// event encoder. Everything that would interact with another process is fake.
#include "receiver.h"

#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;
using namespace tvremote;
using Clock = std::chrono::steady_clock;
constexpr auto youtube = "org.omarchy.streamhub-youtube";
constexpr auto iplayer = "org.omarchy.streamhub-iplayer";
constexpr auto netflix = "org.omarchy.streamhub-netflix";
constexpr auto custom = "org.omarchy.streamhub-custom-fixture-7";
constexpr auto encoded = "Caf%C3%A9%20%F0%9F%8E%A5%20%26%20%27%25%27";
constexpr auto decoded = "Café 🎥 & '%'";
std::string runtime, palette, visible;
const char *scenario = "setup";
#define CHECK(test) do { if (!(test)) { \
    std::fprintf(stderr, "%s failed at line %d\n", scenario, __LINE__); std::_Exit(1); \
} } while (false)

struct Typed {
    std::string value;
    bool submit, pin;
    uint32_t session;
};
struct Status {
    std::string app;
    uint32_t session = 0;
    std::optional<uint32_t> controls;
    std::string sink = "None";
    bool locked = false, canType = true, allowEdit = true;
    std::string handoff, webPeer;
    bool holdAudio = false;
    unsigned audioReads = 0;
    bool holdControl = false, controlStarted = false;
    unsigned holdLookupAt = 0;
    bool waitingForLookup = false;
};
thread_local bool inputThread = false;
std::mutex lock;
std::condition_variable changed;
Status state;
std::vector<Typed> typed;
std::vector<std::string> calls;
void setup(const char *label, const std::string &app, uint32_t session = 0,
           std::optional<uint32_t> controls = std::nullopt) {
    scenario = label;
    state = Status{};
    state.app = app;
    state.session = session;
    state.controls = controls;
    typed.clear();
    calls.clear();
    unlink(visible.c_str());
    unlink(palette.c_str());
}

void writeAll(int fd, const std::string &data) {
    CHECK(write(fd, data.data(), data.size()) == ssize_t(data.size()));
}
void file(const std::string &path, const std::string &data) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    CHECK(fd >= 0);
    writeAll(fd, data);
    CHECK(!close(fd));
}

struct Pipe {
    int fd[2]{};
    explicit Pipe(bool stream = false) {
        if (stream) CHECK(!socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fd));
        else CHECK(!pipe2(fd, O_CLOEXEC));
    }
    ~Pipe() { for (int n : fd) if (n >= 0) close(n); }
    void end() { CHECK(!close(fd[1])); fd[1] = -1; }
    bool readable(int ms) const {
        pollfd desc{fd[0], POLLIN, 0};
        const auto n = poll(&desc, 1, ms);
        CHECK(n >= 0);
        return n && (desc.revents & POLLIN);
    }
    void receive(void *dst, size_t length) const {
        while (length) {
            CHECK(readable(1800));
            const auto n = read(fd[0], dst, length);
            CHECK(n > 0);
            length -= size_t(n);
            dst = static_cast<char *>(dst) + n;
        }
    }
    void key(unsigned first, unsigned second = 0) const {
        auto event = [&](unsigned type, unsigned code, int value) {
            input_event e{};
            receive(&e, sizeof e);
            CHECK(e.type == type && e.code == code && e.value == value);
        };
        event(EV_KEY, first, 1);
        if (second) event(EV_KEY, second, 1);
        event(EV_SYN, SYN_REPORT, 0);
        if (second) event(EV_KEY, second, 0);
        event(EV_KEY, first, 0);
        event(EV_SYN, SYN_REPORT, 0);
    }
};

class Session {
    Pipe input, output;
    int oldIn = dup(STDIN_FILENO), oldOut = dup(STDOUT_FILENO);
    std::thread worker;
    int result = -1;
    bool disconnected = false;
public:
    Pipe events;
    explicit Session(bool extended = true, bool stream = false) : input(stream) {
        CHECK(oldIn >= 0 && oldOut >= 0);
        CHECK(dup2(input.fd[0], STDIN_FILENO) == STDIN_FILENO);
        CHECK(dup2(output.fd[1], STDOUT_FILENO) == STDOUT_FILENO);
        worker = std::thread([this, extended] {
            inputThread = true;
            result = serve(events.fd[1], runtime, palette, extended);
        });
        expect(extended ? "Ready v2" : "Ready");
    }
    ~Session() { if (worker.joinable()) finish(); }
    enum class Loss { Input, HalfClose, Output };
    void disconnect(Loss how) {
        disconnected = true;
        if (how == Loss::Input) input.end();
        else if (how == Loss::HalfClose) {
            if (shutdown(input.fd[1], SHUT_WR)) {
                // Some offline sandboxes allow socketpair but deny shutdown.
                CHECK(errno == EPERM || errno == EACCES);
                std::fputs("SKIP socket half-close denied, testing full socket close instead\n", stderr);
                input.end();
            }
        } else {
            CHECK(!close(output.fd[0]));
            output.fd[0] = -1;
        }
    }
    void finish(int code = 0) {
        // An invalid frame must end the session on its own. Do not let
        // transport EOF race or mask the parser's failure.
        if (!disconnected && code == 0) input.end();
        worker.join();
        CHECK(dup2(oldIn, STDIN_FILENO) == STDIN_FILENO);
        CHECK(dup2(oldOut, STDOUT_FILENO) == STDOUT_FILENO);
        close(oldIn);
        close(oldOut);
        CHECK(result == code);
        quiet();
    }
    void quiet() { CHECK(!output.readable(0) && !events.readable(0)); }
    void send(const std::string &data) { writeAll(input.fd[1], data); }
    std::string line() {
        std::string result;
        char c;
        while (true) {
            output.receive(&c, 1);
            if (c == '\n') return result;
            result += c;
            CHECK(result.size() <= 80);
        }
    }
    void expect(const std::string &text) { CHECK(line() == text); }
    std::string grant(const std::string &mode) {
        const auto message = line();
        CHECK(message.compare(0, 9, "Keyboard ") == 0 && message.size() == 21 + mode.size());
        const auto token = message.substr(9, 12);
        CHECK(token.find_first_not_of("0123456789abcdef") == token.npos);
        CHECK(message.substr(21) == mode);
        return token;
    }
    void barrier() { send("Right\n"); events.key(KEY_RIGHT); }
};
} // namespace

// Linker barriers ensure the receiver neither invokes wtype nor starts helpers.
extern "C" int __wrap_posix_spawnp(pid_t *, const char *, const posix_spawn_file_actions_t *,
                                   const posix_spawnattr_t *, char *const *, char *const *) {
    CHECK(false);
    return -1;
}
extern "C" int __wrap_access(const char *path, int mode) {
    CHECK(!std::strcmp(path, "/usr/bin/wtype") && mode == X_OK);
    std::lock_guard guard(lock);
    return state.canType ? 0 : -1;
}
extern "C" ssize_t __wrap_getrandom(void *buffer, size_t count, unsigned flags) {
    CHECK(count == 6 && flags == 0);
    static std::atomic<uint64_t> sequence{0};
    const auto next = ++sequence;
    std::memcpy(buffer, &next, count);
    return ssize_t(count);
}

namespace tvremote {
static void blockLookup(std::unique_lock<std::mutex> &guard) {
    if (inputThread && state.holdLookupAt && --state.holdLookupAt == 0) {
        state.waitingForLookup = true;
        changed.notify_all();
        CHECK(changed.wait_for(guard, 3s, [] { return !state.waitingForLookup; }));
    }
}
std::string unlockedApp(const std::string &path) {
    CHECK(path == runtime);
    std::unique_lock guard(lock);
    blockLookup(guard);
    return state.app;
}
bool pinSession(const std::string &path) {
    CHECK(path == runtime);
    std::unique_lock guard(lock);
    blockLookup(guard);
    return state.locked;
}
Media snapshot(const std::string &app) {
    std::lock_guard guard(lock);
    if (!state.handoff.empty()) {
        state.app = state.handoff;
        state.handoff.clear();
    }
    const bool inactive = isNative(app) && state.controls && !(*state.controls & 1);
    return {inactive ? "" : app, state.session, state.controls, state.webPeer};
}
bool edit(uint32_t session, bool active) {
    std::unique_lock guard(lock);
    if (!active) blockLookup(guard);
    calls.push_back(std::string(active ? "edit " : "close ") + std::to_string(session));
    return state.allowEdit && state.session == session;
}
bool searchText(uint32_t session, const std::string &value, bool submit) {
    std::lock_guard guard(lock);
    if (!session || session != state.session) return false;
    typed.push_back({value, submit, false, session});
    return true;
}
bool sendText(const std::string &value, bool submit, bool pin) {
    std::lock_guard guard(lock);
    typed.push_back({value, submit, pin, 0});
    return true;
}
std::string utility(std::initializer_list<const char *> argv) {
    CHECK(argv.size() == 2 && !std::strcmp(*argv.begin(), "omarchy-keyboard"));
    std::lock_guard guard(lock);
    calls.emplace_back(*(argv.begin() + 1));
    return {};
}
std::string audio() {
    std::unique_lock guard(lock);
    ++state.audioReads;
    changed.notify_one();
    CHECK(changed.wait_for(guard, 3s, [] { return !state.holdAudio; }));
    return state.sink;
}
void control(const std::string &action, uint32_t controls) {
    std::unique_lock guard(lock);
    calls.push_back(action + " " + std::to_string(controls));
    state.controlStarted = true;
    changed.notify_all();
    CHECK(changed.wait_for(guard, 3s, [] { return !state.holdControl; }));
}
} // namespace tvremote

namespace {
std::string repeat(const std::string &text, int count) {
    std::string result;
    while (count--) result += text;
    return result;
}

void boundaries() {
    setup("custom Web ID grammar", "");
    const std::string prefix = "org.omarchy.streamhub-custom-";
    for (const auto &id : {std::string(custom), prefix + "0", prefix + std::string(41, 'a')}) {
        CHECK(isWeb(id) && isCustomWeb(id) && !isNative(id));
        CHECK(std::string_view(context(id)) == "Browser");
    }
    for (const auto &id : {prefix, prefix + "-bad", prefix + "bad-", prefix + "a--b",
                           prefix + "UPPER", prefix + "a.b", prefix + "a_b", prefix + "a/b",
                           prefix + "é", prefix + std::string("a\0b", 3), prefix + std::string(42, 'a'),
                           "other." + prefix + "a", std::string("org.omarchy.streamhub-unlisted")}) {
        CHECK(!isWeb(id) && !eligible(id) && std::string_view(context(id)) == "Home");
    }
    setup("decode boundaries", "");
    CHECK(decodeText(encoded) == decoded);
    CHECK(decodeText("Aa00_-.!~*'()%2B%3d") == "Aa00_-.!~*'()+=");
    for (const auto *bad : {"", "+", "raw space", "%", "a%3", "%FF", "%ZZ", "%00", "%0aHome",
                            "%0D", "%1b", "%7f", "%c2%85", "%E2%80%A8", "%E2%80%A9", "%c0%80",
                            "%ED%A0%80", "%F4%90%80%80", "é", "x/y", "x?y"})
        CHECK(!decodeText(bad));
    CHECK(decodeText(std::string(192, 'a')));
    CHECK(!decodeText(std::string(193, 'a')));
    const auto film = repeat("%F0%9F%8E%A5", 96);
    CHECK(decodeText(film) == repeat("🎥", 96));
    CHECK(!decodeText(film + "x"));
    CHECK(decodeText(repeat("%E6%9D%B1", 192)) == repeat("東", 192));
    CHECK(!decodeText(repeat("%61", 769)));
    CHECK(!decodeText(std::string(2305, 'x')));
    const std::string paletteData = "background='#012345'\naccent=\"#abcdef\" # fixture\nforeground='#FEDCBA'\n";
    file(palette, paletteData);
    CHECK(theme(palette) == "Theme #012345 #abcdef #FEDCBA");
    for (const auto &bad : {paletteData + "accent='#000000'\n", paletteData + std::string(65536, 'x'),
                           std::string("background='#123456'\n[other]\n") + paletteData})
        { file(palette, bad); CHECK(theme(palette).empty()); }
}

void navigation() {
    setup("navigation during blocked audio", "");
    state.holdAudio = true;
    Session s;
    {
        std::unique_lock guard(lock);
        CHECK(changed.wait_for(guard, 2s, [] { return state.audioReads != 0; }));
    }
    const auto start = Clock::now();
    s.send("Rig");
    s.send("ht\nUp\nLeft\nDown\nSelect\nBack\nHome\nApps\nControls\nContext\nLouder\nQuieter\nMute\n");
    for (auto k : {KEY_RIGHT, KEY_UP, KEY_LEFT, KEY_DOWN, KEY_ENTER, KEY_ESC, KEY_F13, KEY_F14,
                   KEY_F15, KEY_COMPOSE, KEY_PROG1, KEY_PROG2, KEY_MUTE}) s.events.key(k);
    s.send(repeat("Right\n", 20));
    for (int i = 0; i < 20; ++i) s.events.key(KEY_RIGHT);
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start);
    s.quiet();
    // This barrier, not a timing threshold, proves the input loop kept running.
    {
        std::lock_guard guard(lock);
        CHECK(state.holdAudio);
        state.holdAudio = false;
        changed.notify_one();
    }
    s.expect("State Home None");
    s.finish();
    std::fprintf(stderr, "33 complete pipe taps while probe blocked in %lld us\n",
                 static_cast<long long>(elapsed.count()));
}

void disconnectedBatch() {
    using Loss = Session::Loss;
    for (auto how : {Loss::Input, Loss::HalfClose, Loss::Output}) {
        setup("disconnect during delayed media control", youtube, 19, 3);
        state.holdControl = true;
        Session s(true, how == Loss::HalfClose);
        s.expect("State Video None 3");
        const auto token = s.grant(" search");
        const auto pending = "Select\nDown\nHome\nText " + token + " 1 stale\n";
        // Check both commands already in the 512-byte read buffer and
        // commands still readable on a half-closed socket.
        s.send("Edit " + token + "\nPlay\n" + (how == Loss::HalfClose ? "" : pending));
        {
            std::unique_lock guard(lock);
            CHECK(changed.wait_for(guard, 2s, [] { return state.controlStarted; }));
            if (how == Loss::HalfClose) s.send(pending);
            s.disconnect(how);
            state.app = "firefox";
            state.holdControl = false;
            changed.notify_all();
        }
        s.finish(); // no late taps, replies or pending text
        CHECK(typed.empty());
        CHECK(calls == std::vector<std::string>({"edit 19", "Play 3", "close 19"}));
    }
}

void disconnectedDuringLookup() {
    using Loss = Session::Loss;
    for (auto how : {Loss::Input, Loss::HalfClose, Loss::Output}) {
        for (std::string verb : {"Play", "Info", "Text", "Edit", "Dismiss", "Web", "Pin"}) {
            const bool pin = verb == "Pin", web = verb == "Web";
            if (pin) {
                setup("disconnect during keypad lookup", "");
                state.locked = true;
            } else if (web) {
                setup("disconnect during masked web input", custom, 19, 35);
                state.webPeer = "one";
            } else setup("disconnect during final focus check", youtube, 19, 3);
            Session s(true, how == Loss::HalfClose);
            s.expect(pin ? "State Home None" : web ? "State Browser None 35" : "State Video None 3");
            const auto token = s.grant(pin ? " pin" : web ? " masked" : " search");
            const std::string edit = "Edit " + token + "\n";
            const bool nativeEdit = verb == "Text" || verb == "Dismiss";
            if (nativeEdit || web) {
                s.send(edit);
                s.barrier();
            }
            {
                std::unique_lock guard(lock);
                // Media controls and masked web input recheck focus after
                // the media lookup. Pause the last lookup or edit release.
                state.holdLookupAt = (web || verb == "Play" || verb == "Info") ? 2 : 1;
                if (pin) s.send("Text " + token + " 0 246810\n");
                else if (web || verb == "Text") s.send("Text " + token + " 1 stale\n");
                else if (verb == "Edit" || verb == "Dismiss") s.send(verb + " " + token + "\n");
                else s.send(verb + "\n");
                CHECK(changed.wait_for(guard, 2s, [] { return state.waitingForLookup; }));
                s.disconnect(how);
                state.waitingForLookup = false;
                changed.notify_all();
            }
            s.finish();
            CHECK(typed.empty());
            if (nativeEdit) CHECK(calls == std::vector<std::string>({"edit 19", "close 19"}));
            else CHECK(calls.empty());
        }
    }
}

void frameLimits() {
    for (const auto *bad : {"Power", "Ctrl+Q", "Left;Right", "Left\r", "Right Right", "KEY_ENTER", ""}) {
        setup("unsupported macro", "");
        Session s;
        s.expect("State Home None");
        s.send("Right\n" + std::string(bad) + "\nLeft\n");
        s.events.key(KEY_RIGHT);
        s.finish(1);
    }
    for (const auto &frame : {std::string("Left\0Right\n", 11), std::string(2401, 'x'), std::string(2400, 'x')}) {
        setup("frame and EOF limits", "");
        Session s;
        s.expect("State Home None");
        s.send(frame);
        s.finish(frame.size() == 2400 ? 0 : 1); // Incomplete EOF is discarded.
    }
}

void actions() {
    setup("one chord per command", "nsxiv");
    {
        Session s;
        s.expect("State Photos None");
        s.send("Rotate\nNext\nPrevious\n");
        s.events.key(KEY_LEFTSHIFT, KEY_DOT);
        s.events.key(KEY_RIGHT);
        s.events.key(KEY_LEFT);
    }
    Pipe events;
    const auto send = [&](const char *verb) { CHECK(dispatch(events.fd[1], runtime, verb)); };
    setup("restricted actions", "omaview");
    send("Rotate");
    CHECK(!events.readable(0));
    setup("music actions", "spotify");
    send("Previous"); send("Next"); send("Queue");
    events.key(KEY_PREVIOUSSONG); events.key(KEY_NEXTSONG); events.key(KEY_LIST);
    setup("live actions", "hypnotix");
    send("Guide"); send("ChannelDown"); send("ChannelUp");
    events.key(KEY_EPG); events.key(KEY_CHANNELDOWN); events.key(KEY_CHANNELUP);
    setup("legacy video actions", "streamhub");
    send("Play"); send("Rewind"); send("Forward"); send("Info"); send("Captions");
    events.key(KEY_PLAYPAUSE);
    events.key(KEY_J); events.key(KEY_L); events.key(KEY_F8); events.key(KEY_S);
    for (auto verb : {"Rewind", "Forward", "Info", "Captions", "Play"}) {
        setup("legacy MPRIS foreground handoff", "streamhub");
        state.handoff = "firefox";
        send(verb);
        CHECK(calls.empty() && !events.readable(0));
    }
    setup("web capabilities", iplayer, 0, 35);
    for (auto verb : {"Play", "BrowserBack", "BrowserForward", "Refresh", "Captions", "Rewind"}) send(verb);
    events.key(KEY_PLAYPAUSE); events.key(KEY_BACK); events.key(KEY_F5);
    state.handoff = netflix;
    send("BrowserBack");
    CHECK(!events.readable(0));
    setup("custom Web requires an owner and capabilities", custom, 7, 39);
    for (auto verb : {"Play", "BrowserBack", "BrowserForward", "Refresh"}) send(verb);
    CHECK(!events.readable(0));
    state.webPeer = "first";
    state.controls.reset();
    send("Refresh");
    CHECK(!events.readable(0));
    state.controls = 37;
    for (auto verb : {"Play", "BrowserBack", "BrowserForward", "Refresh", "Captions", "Rewind"}) send(verb);
    events.key(KEY_PLAYPAUSE); events.key(KEY_FORWARD); events.key(KEY_F5);
    state.handoff = "org.omarchy.streamhub-custom-other";
    send("Play");
    CHECK(calls.empty() && !events.readable(0));
    state.webPeer.clear();
    send("Back"); send("Right");
    events.key(KEY_ESC); events.key(KEY_RIGHT);
    setup("native handoff", youtube, 0, 7);
    state.handoff = "firefox";
    send("Play");
    CHECK(calls.empty() && !events.readable(0));
    setup("unsupported native captions", youtube, 0, 1);
    send("Captions");
    CHECK(calls.empty() && !events.readable(0));
}

void states() {
    setup("state changes and duplicate suppression", youtube, 0, 39);
    file(palette, "accent='#112233'\nbackground='#223344'\nforeground='#8899aa'\n");
    state.sink = "Sound";
    Session s;
    s.expect("State Video Sound 39");
    s.expect("Theme #223344 #112233 #8899aa");
    s.send("Play\nRewind\nForward\nInfo\nCaptions\n");
    s.events.key(KEY_F8);
    s.events.key(KEY_S);
    {
        std::lock_guard guard(lock);
        state.sink = "Muted";
        state.controls = 3;
    }
    s.send("Mute\n");
    s.events.key(KEY_MUTE);
    s.expect("State Video Muted 3");
    s.finish();
    CHECK(calls == std::vector<std::string>({"Play 39", "Rewind 39", "Forward 39"}));
}

void cancelledText() {
    for (bool pin : {false, true}) {
        setup(pin ? "dismiss PIN" : "dismiss browser", pin ? "" : "firefox");
        state.locked = pin;
        Session s;
        s.expect(pin ? "State Home None" : "State Browser None");
        const auto token = s.grant(pin ? " pin" : "");
        s.send("Dismiss " + token + "\nText " + token + " 1 123456\n");
        s.expect("Keyboard off");
        s.expect("Rejected");
        const auto fresh = s.grant(pin ? " keypad" : "");
        CHECK(fresh != token);
        s.send("Edit " + fresh + "\nText " + token + " 1 stale\nText " + fresh + " 1 246810\n");
        s.expect("Rejected");
        s.expect("Typed");
        s.expect("Keyboard off");
        CHECK(s.grant(pin ? " keypad" : "") != fresh);
        s.finish();
        CHECK(typed.size() == 1 && typed[0].value == "246810" && typed[0].pin == pin);
        CHECK(typed[0].submit == !pin); // PIN cannot submit a general Return.
    }
}

void nativeSearch() {
    for (bool v2 : {true, false}) {
        const std::string app = v2 ? youtube : "streamhub";
        setup("native edit, cancel and disconnect", app, 19, 0);
        state.canType = false; // Native search works without an external key injector.
        Session s(v2);
        s.expect(v2 ? "State Home None 0" : "State Home None");
        const auto automatic = s.grant(v2 ? " search" : " masked");
        const auto text = "Edit " + automatic + "\nText " + automatic + " 1 " + encoded + "\n";
        s.send(text.substr(0, text.size() - 4));
        s.send(text.substr(text.size() - 4));
        s.expect("Typed");
        s.expect("Keyboard off");
        const auto manual = s.grant(v2 ? " query" : "");
        s.send("Edit " + manual + "\nDismiss " + manual + "\n");
        s.expect("Keyboard off");
        const auto next = s.grant(v2 ? " query" : "");
        CHECK(manual != next);
        s.send("Edit " + manual + "\nText " + manual + " 1 late\nEdit " + next + "\n");
        s.expect("Rejected");
        s.barrier();
        s.finish();
        CHECK(calls == std::vector<std::string>({"edit 19", "edit 19", "close 19", "edit 19", "close 19"}));
        CHECK(typed.size() == 1 && typed[0].session == 19 && typed[0].submit && typed[0].value == decoded);

        setup("no replay on reconnect", app, 19, 0);
        Session again(v2);
        again.expect(v2 ? "State Home None 0" : "State Home None");
        const auto current = again.grant(v2 ? " search" : " masked");
        CHECK(current != next);
        again.send("Edit " + next + "\nText " + next + " 1 replay\n");
        again.expect("Rejected");
        // A long but valid frame spans several 512-byte reads.
        again.send("Edit " + current + "\nText " + current + " 0 " + repeat("%E6%9D%B1", 192) + "\n");
        again.expect("Typed");
        again.expect("Keyboard off");
        again.grant(v2 ? " query" : "");
        again.finish();
        CHECK(calls == std::vector<std::string>({"edit 19"}));
        CHECK(typed.size() == 1 && !typed[0].submit && typed[0].session == 19 &&
              typed[0].value == repeat("東", 192));
    }
    setup("denied native edit", youtube, 55, 0);
    state.allowEdit = false;
    Session denied;
    denied.expect("State Home None 0");
    const auto token = denied.grant(" search");
    denied.send("Edit " + token + "\nText " + token + " 1 unused\n");
    denied.expect("Rejected");
    denied.expect("Keyboard off");
    denied.grant(" query");
    denied.finish();
    CHECK(typed.empty());
}

void staleProbe() {
    setup("pending probe is superseded by submit", youtube, 19, 0);
    Session s;
    s.expect("State Home None 0");
    const auto token = s.grant(" search");
    s.send("Edit " + token + "\n");
    s.barrier();
    {
        std::lock_guard guard(lock);
        state.session = 23;
        state.holdAudio = true;
        state.audioReads = 0;
    }
    s.send("Mute\n"); // Refresh the sink after taking a snapshot of session 23.
    s.events.key(KEY_MUTE);
    {
        std::unique_lock guard(lock);
        CHECK(changed.wait_for(guard, 2s, [] { return state.audioReads != 0; }));
        state.session = 19;
    }
    s.send("Text " + token + " 1 fixture\n");
    s.expect("Typed");
    s.expect("Keyboard off");
    {
        std::lock_guard guard(lock);
        state.session = 0;
        state.controls = 1;
        state.holdAudio = false;
        changed.notify_one();
    }
    // No late Keyboard prompt for 23 before the new playback status.
    s.expect("State Video None 1");
    s.finish();
    CHECK(typed.size() == 1 && typed[0].session == 19);
}

void navigationDuringSearch() {
    // The worker has already captured the old search field. Change focus
    // during the sink lookup, before it can publish a stale editor prompt.
    struct Step { const char *name; unsigned key; bool web = false; };
    constexpr Step moves[] = {{"Home", KEY_F13}, {"Apps", KEY_F14}, {"Back", KEY_ESC},
                              {"Select", KEY_ENTER}, {"Controls", KEY_F15}, {"Context", KEY_COMPOSE},
                              {"Left", KEY_LEFT}, {"Right", KEY_RIGHT}, {"Up", KEY_UP}, {"Down", KEY_DOWN},
                              {"BrowserBack", KEY_BACK, true}, {"BrowserForward", KEY_FORWARD, true},
                              {"Play", KEY_PLAYPAUSE, true}, {"Refresh", KEY_F5, true}};
    for (const auto &move : moves) {
        setup(move.name, move.web ? iplayer : youtube, 71, move.web ? 7 : 0);
        state.holdAudio = true;
        state.sink = "Sound";
        file(palette, "accent='#112233'\nbackground='#223344'\nforeground='#8899aa'\n");
        Session s;
        {
            std::unique_lock guard(lock);
            CHECK(changed.wait_for(guard, 2s, [] { return state.audioReads != 0; }));
        }
        const int count = move.key == KEY_RIGHT ? 20 : 1;
        s.send(repeat(std::string(move.name) + "\n", count));
        for (int i = 0; i < count; ++i) s.events.key(move.key);
        s.quiet();
        {
            std::lock_guard guard(lock);
            state.app = iplayer;
            state.session = 72;
            state.controls = 35;
            state.holdAudio = false;
            changed.notify_one();
        }
        s.expect("State Browser Sound 35");
        s.expect("Theme #223344 #112233 #8899aa");
        s.grant(" masked");
        s.finish();
        CHECK(state.audioReads == 1 && calls.empty() && typed.empty());
    }
}

void browserSearch() {
    setup("masked web editor follows search generation", iplayer, 17, 35);
    Session s;
    s.expect("State Browser None 35");
    const auto old = s.grant(" masked");
    s.send("Edit " + old + "\n");
    s.barrier();
    {
        std::lock_guard guard(lock);
        state.session = 23;
    }
    s.send("Up\n");
    s.events.key(KEY_UP);
    const auto current = s.grant(" masked");
    CHECK(old != current);
    s.send("Edit " + current + "\nText " + old + " 1 late\nText " + current + " 0 " + encoded + "\n");
    s.expect("Rejected");
    s.expect("Typed");
    s.expect("Keyboard off");
    const auto manual = s.grant("");
    s.send("Edit " + manual + "\n");
    s.barrier();
    {
        std::lock_guard guard(lock);
        state.handoff = netflix; // Focus changes while the bus query is in flight.
    }
    s.send("Text " + manual + " 1 private\n");
    s.expect("Rejected");
    s.expect("Keyboard off");
    s.grant(" masked");
    s.finish();
    CHECK(typed.size() == 1 && typed[0].session == 0 && !typed[0].submit && typed[0].value == decoded);

    for (const bool available : {false, true}) {
        setup("legacy manual web input", "streamhub-wpe");
        state.canType = available;
        Session legacy(false);
        legacy.expect("State Browser None");
        if (available) {
            const auto token = legacy.grant("");
            legacy.send("Text " + token + " 1 fixture\n");
            legacy.expect("Typed");
            legacy.expect("Keyboard off");
            legacy.grant("");
        }
        legacy.finish();
        CHECK(typed.size() == size_t(available));
    }

    setup("restore OSK on web dismissal and disconnect", iplayer, 31, 0);
    file(visible, "1\n");
    Session osk;
    osk.expect("State Browser None 0");
    const auto grant = osk.grant(" masked");
    osk.send("Edit " + grant + "\nDismiss " + grant + "\n");
    osk.expect("Keyboard off");
    const auto replacement = osk.grant("");
    osk.send("Edit " + replacement + "\n");
    osk.barrier();
    osk.finish();
    CHECK(calls == std::vector<std::string>({"hide", "show", "hide", "show"}));
    CHECK(typed.empty());
}

void customWeb() {
    setup("no grants for ownerless Web IDs", custom, 19, 35);
    {
        Session s;
        s.expect("State Home None 0");
    }
    setup("no grant during foreground handoff", custom, 19, 35);
    state.webPeer = "original";
    state.handoff = "firefox";
    {
        Session s;
        s.expect("State Home None 0");
    }
    setup("same custom ID and generation, new process", custom, 19, 35);
    state.webPeer = "original";
    Session s;
    s.expect("State Browser None 35");
    const auto old = s.grant(" masked");
    s.send("Edit " + old + "\n");
    s.barrier();
    {
        std::lock_guard guard(lock);
        state.webPeer = "replacement";
    }
    s.send("Text " + old + " 1 late\n");
    s.expect("Rejected");
    s.expect("Keyboard off");
    const auto current = s.grant(" masked");
    CHECK(old != current);
    s.send("Text " + old + " 1 stale\nEdit " + current + "\nText " + current + " 1 " + encoded + "\n");
    s.expect("Rejected");
    s.expect("Typed");
    s.expect("Keyboard off");
    const auto dismissed = s.grant("");
    {
        std::lock_guard guard(lock);
        state.webPeer = "reconnected";
    }
    s.send("Up\n");
    s.events.key(KEY_UP);
    CHECK(s.grant(" masked") != dismissed);
    s.finish();
    CHECK(typed.size() == 1 && typed.front().value == decoded && typed.front().submit);
    CHECK(!typed.front().pin && !typed.front().session && calls.empty());

    setup("intentional masked manual entry, no search", custom, 0, 0);
    state.webPeer = "original";
    Session manual(false);
    manual.expect("State Browser None");
    const auto first = manual.grant("");
    manual.send("Text " + first + " 1 unedited\n");
    manual.expect("Rejected");
    manual.expect("Keyboard off");
    const auto token = manual.grant("");
    manual.send("Edit " + token + "\nText " + token + " 0 " + encoded + "\n");
    manual.expect("Typed");
    manual.expect("Keyboard off");
    manual.grant("");
    manual.finish();
    CHECK(typed.size() == 1 && typed.front().value == decoded && !typed.front().submit);
    CHECK(!typed.front().pin && !typed.front().session && calls.empty());
}

void pinBoundaries() {
    setup("secure keypad rejects invalid or unlocked input", "");
    state.locked = true;
    Session s;
    s.expect("State Home None");
    auto token = s.grant(" pin");
    for (const auto *invalid : {"12345", "1234567", "12345a", "12345%0A", "%C3%A912345"}) {
        s.send("Text " + token + " 0 " + invalid + "\n");
        s.expect("Rejected");
        s.expect("Keyboard off");
        token = s.grant(" keypad");
    }
    {
        std::lock_guard guard(lock);
        state.locked = false;
    }
    s.send("Text " + token + " 1 246810\n");
    s.expect("Rejected");
    s.expect("Keyboard off");
    s.finish();
    CHECK(typed.empty());
}
} // namespace

int main() {
    const auto *home = std::getenv("HOME");
    const auto *dir = std::getenv("XDG_RUNTIME_DIR");
    CHECK(home && dir && std::string(home).find("/native-policy.") != std::string::npos);
    CHECK(std::string(home) + "/runtime" == dir);
    runtime = dir;
    visible = runtime + "/omarchy-keyboard-visible";
    palette = runtime + "/colors.toml";
    boundaries();
    navigation();
    disconnectedBatch();
    disconnectedDuringLookup();
    frameLimits();
    actions();
    states();
    cancelledText();
    nativeSearch();
    staleProbe();
    navigationDuringSearch();
    browserSearch();
    customWeb();
    pinBoundaries();
    std::puts("PASS native receiver policy");
}
