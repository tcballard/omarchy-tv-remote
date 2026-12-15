# Omarchy TV Remote

Use one Omarchy shell plugin on a phone, tablet, laptop or desktop to control an Omarchy TV. Phones get a full-screen controller. On larger displays the same controls fit into a panel. The layout follows the logical display size and rotation.

<img src="docs/phone-swipe.png" alt="Phone in swipe mode" height="400"> <img src="docs/desktop.png" alt="Desktop controller with directional buttons and video controls" height="400"> <img src="docs/pair-small.png" alt="Guided pairing on a small display" height="400">

These are Qt previews with synthetic state. [StreamHub](https://github.com/tcballard/streamhub) supplies playback and search integration. Directional navigation works outside StreamHub too.

## Install on a controller

Use an Omarchy Wayland session with Quickshell plugins, Git and OpenSSH. The package includes the C++17 bridges for x86-64 and ARM64 Linux. Pairing uses Python 3. The running remote needs no compiler, SDK, Python process, Orchard checkout or administrator identity.

On a current Omarchy desktop, review the plugin and run

```bash
omarchy plugin add https://github.com/tcballard/omarchy-tv-remote.git --enable
```

On Omarchy A images that provide `omarchy-shell` without the plugin manager, use the same repository. This path also needs `jq`.

```bash
(
  set -eu
  dest="$HOME/.config/omarchy/plugins/io.github.tcballard.tvremote"
  git clone -- https://github.com/tcballard/omarchy-tv-remote.git "$dest"
  "$dest/bin/plugin" enable
  "$dest/bin/shortcut"
)
```

The optional `bin/shortcut` adds the TV Remote app icon to the current account. It preserves customized shortcuts. You can also open the remote from its bar icon or run `omarchy-shell tvremote open`.

**Already using this plugin ID?** Keep the existing installation and its pairing. Use the [upgrade guide](docs/maintenance.md#existing-installations) before changing a manually installed controller. A stock iOS or iPadOS device cannot run an Omarchy shell plugin.

## Pair a TV

Each controller has its own key. The TV owner authorizes it once. Exchange the two public messages over a trusted channel. Verify who sent each one. Keep your private key, PIN and login credentials on their own devices.

1. On the phone or computer, open **TV Remote → Start pairing → Copy public key**. Give this single public line to the TV owner.
2. On the **verified TV**, the owner runs the command below from a trusted copy of this repository, as the desktop user. Use the TV's private IPv4 address in place of `10.0.0.10`. Paste the controller's public line into the waiting command and press Return. The owner can also replace `-` with the path to a saved controller public key file.

   ```bash
   bin/pair allow - --address 10.0.0.10
   ```

3. The owner returns the public line beginning with `omarchy-tv-v1`. In the remote choose **Paste**, then **Connect**. The reply pins the TV host key and sets the account and address. A different host key is refused.

Use the TV's Wi-Fi address for a phone. A laptop can use the same Wi-Fi network or the TV's private USB address. Each controller stores its own address and pin. The receiver currently supports an **Apple TV HD running Omarchy Linux from an Orchard USB-backed root**. Keep the disk server and USB connection up. See [TV requirements, manual pairing and revocation](docs/maintenance.md) before the first setup.

## Use the remote

- Open **Omarchy TV → Remote options → Navigation** to switch between buttons and swipes. A short swipe moves one item. Tap separately to select. Hold to repeat.
- **Menu** goes back. The Omarchy logo goes Home. Playback and browser buttons follow the active app. Volume controls require a usable audio sink.
- Supported search fields can open the remote keyboard. Browser drafts and PINs stay masked. Voice input is outside the plugin.
- A keyboard can use arrows, Return, Escape, Home and Space. **Ctrl+,** opens options, **Ctrl+K** opens an available keyboard and **Ctrl+W** closes the remote.

```bash
omarchy-shell tvremote toggle
omarchy-shell tvremote status
omarchy-shell tvremote close
```

Closing or locking the controller closes its connection. Playback runs on the TV.

Version 0.8.2 limits automatic retries when a connection keeps dropping. Reopening the panel or staying connected for five seconds restores the retry budget. The receiver checks the connection again after waiting for the foreground app or media controls, so a lost connection cancels pending input.

The receiver recognizes StreamHub custom web apps. Browser controls follow the foreground window. Keyboard requests require a matching Web session and expire when the owner or the focused app changes. Existing native receivers have a [separate, reversible update](docs/maintenance.md#custom-streamhub-apps).

[Maintenance and rollback](docs/maintenance.md) · [Build and verification](docs/testing.md)
