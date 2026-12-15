# Build and verification

`manifest.json` defines one Omarchy service and bar widget. `RemoteLayout.qml` sizes the shared Qt Quick surface. The shell starts `bin/tv-link` only while the panel is open. That tiny launcher replaces itself with the matching C++17 bridge. Both architectures use the same source, wire protocol and per-controller configuration. The client starts OpenSSH with strict key checking, no agent and no port forwarding.

## Native programs

The package contains stripped Linux executables so installation needs no compiler on a phone. Runtime requirements include glibc 2.34 or later, libgcc and libstdc++ with GLIBCXX_3.4.21 for the controller or GLIBCXX_3.4.30 for the receiver. The TV has [additional requirements](maintenance.md#tv-requirements). The checksums in `libexec/SHA256SUMS` detect file changes. Establish trust in the repository before enabling its code.

Build with GNU Make, a C++17 compiler, pkg-config, GLib/GIO, json-c, Linux input headers and libpulse. For both architectures on x86-64 use `aarch64-linux-gnu-g++`, matching binutils and an ARM64 sysroot containing the development libraries. Set `ORCHARD_SDK` to that sysroot. The optional local default is `~/.cache/orchard/sdk/j42d`.

```bash
./build-native host
./build-native all
bin/package check
```

The host build is enough for ordinary development. The other commands require the cross toolchain. `bin/package check` compares the stripped output byte for byte with the distributed programs. Compiler, linker or SDK changes can cause differences. For a new release, use `bin/package refresh` after reviewing source changes, retest the exact artifacts and commit all three programs plus the manifest together.

## Regression tests

Run as a regular user. All generated keys and simulated traffic stay in disposable test environments. Tests do not contact a TV or use an existing controller identity.

| Command | Coverage |
| --- | --- |
| `tests/run-offline` | ELF and checksum verification, pairing policy, Qt Quick gestures, keyboard, setup, scaling and rotation |
| `tests/run-native portable` | Host controller and receiver, simulated focus, policy, media, missing audio server, private pipe protocol |
| `tests/run-native host` | Also exercises a private PipeWire session, muted and missing sinks, disconnect and reconnection |
| `tests/run-native all` | Also rebuilds both platforms, checks the package and runs the ARM receiver harness and controllers under QEMU and OpenSSH |
| `tests/run-native-sanitized` | Native test targets with AddressSanitizer and UndefinedBehaviorSanitizer |
| `tests/test-service`, `tests/test-service --native`, `tests/test-service --pair` | Actual Quickshell components on a private display with deterministic peers, including lock, cancel, stale output and retries |
| `tests/test-typing` | Real UTF-8 input into the Qt editor on a private seat |
| `tests/preview` | Renders local Qt previews under `preview/` |
| `tests/test-install 768x1024` | Installs the Git index through the real plugin manager, tests ten panel cycles, duplicate installation, update and removal |
| `tests/test-install --pair`, `tests/test-install --pair-desktop` | Interacts with the actual installed panel, clipboard and OpenSSH in a private namespace, checks keyboard, buttons, 20 short swipes, five selections and cleanup |

The Qt tests use Qt 6 Quick, Qt Test, the SVG plugin, a monospace font, Python 3.11+ and desktop-file-utils. System integration checks also use Omarchy, Quickshell, Sway, grim, wtype, wl-clipboard, jq, D-Bus and bubblewrap. Native audio tests use PipeWire with pipewire-pulse, WirePlumber and pactl. The cross tests need qemu-aarch64-static. OpenSSH tests need both client and server programs and permission to create private user and network namespaces. They use pipes and start no listener.

The install tests stage the **Git index**. Run them in a clean checkout or stage the changes being tested. The optional second argument is a new path for a screenshot. To check a trusted Omarchy A shell source tree containing `bin/omarchy-shell` and `shell/shell.qml`, set `TVREMOTE_TEST_SHELL` to its absolute root before running `tests/test-install --pair`. This exercises the alternative Git install path.

The native tests interrupt playback commands, masked input, PIN entry and search while a foreground lookup is pending. They cover a broken input pipe, a socket half-close and a lost reply channel. The service test checks the retry limit with a peer that announces readiness and immediately exits. It checks explicit reopen, a five-second stable connection and rejection of offline taps.

A pipe replaces Linux input in receiver tests. QEMU verifies ARM execution and protocol behavior. Physical touch, Wi-Fi, Bluetooth, actual TV input permissions, hardware timing and video playback need separate tests on the devices.
