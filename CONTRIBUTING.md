# Contributing to EarPort

Bug reports, test reports on AirPods models other than the AirPods Pro 2
(USB-C), and translation reviews are as welcome as code. Open an
[issue](https://github.com/Anoryth/earport/issues) first for larger changes.

When reporting a bug, include the service logs, with
[debug logs](README.md#collecting-debug-logs) if the AirPods misbehave.

## Architecture

- **earport-daemon** (`daemon/`, C, GLib) - Talks to the AirPods over
  Bluetooth L2CAP and exposes their state on the session bus
- **GNOME Shell extension** (`extension/`, JavaScript) - Shows that state in
  Quick Settings and the preferences

## Building and installing

Install the build dependencies listed in the [README](README.md#build-from-source),
then `./install.sh` builds and installs both parts for your user
(`--daemon` or `--extension` for one of them).

The manual steps, if you need them:

1. Build the service and install it for your user:

   ```bash
   meson setup daemon/build daemon --buildtype=release
   ninja -C daemon/build
   bash install-daemon.sh --from-file "$(tools/pack-daemon.sh daemon/build)"
   ```

2. Install the extension:

   ```bash
   # Never write over the installed copy: GNOME Shell has its files open
   rm -rf ~/.local/share/gnome-shell/extensions/earport@anoryth.github.io
   tools/pack-extension.sh --dir ~/.local/share/gnome-shell/extensions/earport@anoryth.github.io
   glib-compile-schemas ~/.local/share/gnome-shell/extensions/earport@anoryth.github.io/schemas
   gnome-extensions enable earport@anoryth.github.io
   ```

3. Log out and back in (Wayland), or `Alt+F2`, `r` (X11).

## Testing the daemon

```bash
# Run the daemon in the foreground with debug output
G_MESSAGES_DEBUG=all ./daemon/build/earport-daemon

# Run the tests
meson test -C daemon/build
```

The parser tests use packets captured from real AirPods: add a case when
fixing a parsing bug, and never put addresses, keys or serial numbers in them.

## D-Bus interface

The daemon exposes `io.github.anoryth.EarPort1` at
`/io/github/anoryth/EarPort` on the session bus (`io.github.anoryth.EarPort`):

```bash
# Get battery levels
gdbus call --session --dest io.github.anoryth.EarPort \
  --object-path /io/github/anoryth/EarPort \
  --method org.freedesktop.DBus.Properties.Get \
  io.github.anoryth.EarPort1 BatteryLeft

# Set noise control mode
gdbus call --session --dest io.github.anoryth.EarPort \
  --object-path /io/github/anoryth/EarPort \
  --method io.github.anoryth.EarPort1.SetNoiseControlMode "anc"
```

## Linting the extension

```bash
npm install     # ESLint, development only
npm run lint    # GJS / GNOME Shell rules recommended by gjs.guide
```

CI fails on any lint error.

## Packaging

`tools/pack-extension.sh` builds the extension zip for extensions.gnome.org
and GitHub releases (only the files the extension needs, translations compiled
from `po/`); CI builds it on every push.

## Translations

Translation sources live in `po/`. The German, Spanish, Italian, Brazilian
Portuguese and Dutch translations are machine-assisted first drafts:
corrections from native speakers are very welcome.

```bash
# Start a new language (here Polish)
msginit --no-translator -l pl.UTF-8 -i po/earport.pot -o po/pl.po

# Check it, then try it: install.sh compiles every po/*.po
msgfmt --check -o /dev/null po/pl.po
./install.sh --extension
```
