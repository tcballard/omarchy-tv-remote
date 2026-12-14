// Test driver for test-native-audio.py. A single process follows the sink
// through changes and disconnects, without ever using a desktop session.
#include "platform.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <vector>

int main() {
    const char *root = std::getenv("XDG_RUNTIME_DIR");
    const char *home = std::getenv("HOME");
    const char *address = std::getenv("PULSE_SERVER");
    if (!root || !home || !address || std::string(root) != home ||
        "unix:" + std::string(root) + "/pulse/native" != address) {
        std::cerr << "Run with tests/test-native-audio.py in a disposable audio session.\n";
        return 2;
    }

    using namespace std::chrono;
    unsigned count;
    while (std::cin >> count) {
        if (!count || count > 256) return 2;
        std::vector<long long> samples;
        std::string result;
        const auto cpu = std::clock();
        for (unsigned i = 0; i < count; ++i) {
            const auto start = steady_clock::now();
            auto status = tvremote::audio();
            samples.push_back(duration_cast<microseconds>(steady_clock::now() - start).count());
            if (status != "None" && status != "Muted" && status != "Sound") return 3;
            if (i && result != status) return 4;
            result = status;
        }
        const auto elapsed = (std::clock() - cpu) * 1000000LL / CLOCKS_PER_SEC;
        std::sort(samples.begin(), samples.end());
        std::cout << result << ' ' << samples[count/2] << ' ' << samples.back() << ' '
                  << elapsed / count << std::endl;
    }
    return 0;
}
