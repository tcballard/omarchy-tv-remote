# Set up and maintain a remote

## TV requirements

The setup helper checks the Apple TV HD model, ARM64 board and writable Orchard USB root before it changes anything on the TV. Use the TV desktop account, without sudo, on the correct machine. A phone and TV can present identical USB addresses. Verify the physical device and host key independently. Keep the live root connected throughout.

The TV needs an existing SSH service with an Ed25519 host key, an Omarchy session on `wayland-0`, the session bus, and permission for the desktop user to use `/dev/uinput`. GLib/GIO, json-c and libpulse are runtime dependencies. Generic text entry also uses `wtype`. The installer leaves system permissions, sound, Bluetooth, sleep settings and storage layout alone.

On a verified TV session, get a trusted checkout or copy the reviewed release into a private temporary directory. Run the following from the checkout to check the package.

```bash
(cd libexec && sha256sum --check --quiet SHA256SUMS)
bin/pair list
```

Use the [pairing steps](../README.md#pair-a-tv) for each controller. On a first installation `bin/pair allow` places the native receiver at `~/.config/omarchy-tv-remote/receive` and adds the controller to `~/.ssh/authorized_keys` with an OpenSSH restricted forced command. It will refuse a different installed receiver. The receiver runs only for the lifetime of an authenticated session. There is no separate listening service or cloud account.

A paired controller has real control of the TV including input. Authorize only devices you trust. Use the TV's actual desktop login. Login names must be lowercase Unix account names up to 32 characters. Root is excluded.

## Manual pairing

Use an authenticated channel for the public files and protect their integrity. Run commands from the plugin directory. Save files to new, private paths. Do not copy the controller identity or an Orchard login key.

1. Run `bin/pair init` on the controller. It creates or verifies a dedicated key and prints its public part. Transfer `~/.config/omarchy-tv-remote/id_ed25519.pub` to the TV under a unique name such as `phone.pub`.
2. On the TV use `bin/pair allow phone.pub`. Save the output of `bin/pair tv-key` as `tv.pub` and transfer it back to the controller.
3. On the controller run `bin/pair pin 10.0.0.10 tv.pub --user tablet` with the TV's real address and login. The first login defaults to `tablet`. Later calls keep the saved login when `--user` is omitted. Open the remote and check that it connects.

For Wi-Fi address changes, re-run `bin/pair pin` with the same verified public key. Alternatively, `bin/pair invite 10.0.0.10` on the TV prints a fresh reply for an authorized controller. On that controller, `bin/pair pin-stdin` accepts one verified reply followed by Return. Never update a changed key on the strength of an address alone.

## Revoke one device

Keep one public key file per controller. On the TV, `bin/pair list` prints the managed SHA256 fingerprints. Match the intended file with `ssh-keygen -lf phone.pub` before revoking it.

```bash
bin/pair revoke phone.pub
bin/pair list
```

Revocation blocks new connections. Close any open session on that controller. Other controllers retain access. The helper refuses edited or ambiguous authorizations. Do not use an older single-controller revoke command after adding another controller. Removing the plugin locally preserves its pairing files.

## Existing installations

- A compatible phone pairing can be reused in place. Keep `~/.config/omarchy-tv-remote` outside the plugin checkout. The laptop needs a separate controller key even if it has an Orchard administrator login.
- For an existing 0.7 native receiver, keep the matching release while any legacy laptop still pins that receiver. On the verified TV, `bin/pair allow laptop.pub --receiver /path/to/reviewed/receive` accepts only a matching installed binary. Supply the exact trusted ARM64 release you previously installed.
- If the existing forced command uses the old Python receiver, migrate that pair using its original matched updater and test it before adding another controller. The public installer never silently replaces that receiver or weakens a host pin.
- For a manual plugin with this ID, use its platform's reversible migration tool where available. Otherwise close the panel, preserve the entire previous plugin outside the scanned plugins directory, rescan and install a clean copy. Keep your launcher, shell settings and pairing files. To undo this, move the new checkout aside, restore the original directory and reload the plugins. Never swap live USB disks to migrate a controller.

## Custom StreamHub apps

The 0.8.1 receiver adds browser controls and masked typing for custom StreamHub web apps. A different page may support different controls. The receiver checks the foreground app and the active browser session. Neither check identifies the page's origin. Verify the page on the TV before typing.

On a verified USB-backed Omarchy TV, use the TV desktop account and the reviewed 0.8.2 checkout. Close all controllers first. Finish any earlier paired migration before updating the receiver separately. The laptop and phone must no longer rely on a paired installer that pins the old receiver. Keep the Orchard disk connected.

```bash
(cd libexec && sha256sum --check --quiet SHA256SUMS)
bin/pair receiver-update --check
```

After a successful check, `bin/pair receiver-update --apply` backs up a recognized native 0.7.0, 0.8.0 or 0.8.1 receiver and atomically replaces only that executable. Reopen the remote. Keep the backup in the private pairing directory. To restore the original executable, close the remote and run `bin/pair receiver-update --rollback` from the same checkout. Do that before reverting an earlier paired installation. These commands leave authorizations, host keys, pins and controller settings in place. Unknown builds and Python installations must use their original paired updater.

## Controller updates and rollback

Close the panel. From the installed checkout, confirm that `git status --short` shows no local changes and record `git rev-parse HEAD` for rollback. Use the plugin manager on a desktop.

```bash
omarchy plugin update io.github.tcballard.tvremote
```

On a shell without that command, go to the installed checkout, review the incoming changes and run

```bash
git pull --ff-only
bin/plugin reload
```

For a clean Git-managed installation, `git switch --detach PREVIOUS_COMMIT` followed by `bin/plugin reload` restores a known working version. Use the recorded commit in place of `PREVIOUS_COMMIT`. Return to the normal update path with `git switch main` and reload. Never discard uncommitted work. Controller updates leave the TV receiver and authorized controllers untouched.

To uninstall, remove the optional launcher with `bin/shortcut remove` first. Then use `omarchy plugin remove io.github.tcballard.tvremote`. On Omarchy A without the plugin manager, use `bin/plugin disable`, move the checkout to a private backup outside the plugins directory and run `omarchy-shell shell rescanPlugins`. To deny future connections, also revoke the controller on the TV.

## Connection states

| Status | Check |
| --- | --- |
| `CLOSED` | The panel is closed and the connection has been released or is closing. |
| `UNPAIRED` | Complete pairing. Missing identity files should be restored from a trusted backup when possible. |
| `UNTRUSTED` | Verify the TV host key, controller authorization, file ownership and modes. The remote does not retry a trust failure. |
| `OFFLINE` | Check the private network and TV session. A previously connected panel retries after a drop. Old commands are discarded. |
| `READY` | The receiver handshake completed. Available controls depend on the current TV app and audio state. |
