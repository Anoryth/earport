<img src="logo.svg" width="80" alt="EarPort logo">

# EarPort

AirPods integration for GNOME Shell on Linux: battery status, noise control
modes, ear detection, and the AirPods' own features, from Quick Settings.

[![GNOME Extensions](https://img.shields.io/badge/GNOME_Extensions-EarPort-4a86cf?logo=gnome&logoColor=white)](https://extensions.gnome.org/extension/11097/earport/) ![GNOME 46+](https://img.shields.io/badge/GNOME-46%2B-blue) ![License](https://img.shields.io/badge/license-GPL--3.0-green)

<img src="extension.png" width="384" alt="The EarPort menu in GNOME Shell Quick Settings: AirPods Pro at 85 % and 82 %, case charging at 64 %, about 4:30 of listening left, noise cancellation on">

What's new in each version: see the [releases](https://github.com/Anoryth/earport/releases).

## Features

- **Battery** - Left, right and case levels in the menu and in GNOME's own battery lists (Settings › Power), with the remaining listening time learned from your AirPods. The battery still shows when your iPhone uses the AirPods or when you open the case nearby, with a Connect button, as on an iPhone
- **Noise control** - Off, Noise Cancellation, Transparency and Adaptive, from the menu, the Quick Settings tile or a keyboard shortcut (`Super+Shift+N`); choose which modes the stem's long press cycles through
- **Ear detection and stem** - Playback pauses when you take an AirPod out and resumes when you put it back; press the stem twice for the next track, three times for the previous one, once to mute the microphone during a call
- **Conversation Awareness** - Lowers the volume while you speak, and holds notification banners until you stop
- **Pause when falling asleep** - When the AirPods notice you fell asleep, playback pauses after 10 minutes, unless you use the computer meanwhile
- **AirPods settings** - The settings stored on the AirPods (noise cancellation with one AirPod, personalized volume, press speed…), saved per device; only those your model reports are shown
- **Automatic connection** (optional) - Connects the AirPods when you put them in or start playing, never taking them from another device that is playing or in a call
- **[Switch with your Apple devices](#switching-with-your-apple-devices-experimental)** (optional, experimental) - The AirPods move between the computer and your iPhone, iPad or Mac on their own
- **[HD microphone](#hd-microphone-experimental)** (optional, experimental) - Records in high quality while playback stays in high quality
- **Accessibility and translations** - Screen readers, keyboard navigation, Large Text; French, Ukrainian, German, Spanish, Italian, Brazilian Portuguese and Dutch

### Supported Models

| Model                               | Battery | ANC | Transparency | Adaptive | Case battery, AirPods out | Tested |
|-------------------------------------|---------|-----|--------------|----------|---------------------------|--------|
| AirPods 1st/2nd Gen                 | ✓       | \-  | \-           | \-       | \-                        | \-     |
| AirPods 3rd Gen                     | ✓       | \-  | \-           | \-       | \-                        | \-     |
| AirPods 4th Gen                     | ✓       | \-  | \-           | \-       | \-                        | \-     |
| AirPods 4th Gen (ANC)               | ✓       | ✓   | ✓            | ✓        | ✓                         | \-     |
| AirPods 5                           | ✓       | ✓   | ✓            | ✓        | \-                        | \-     |
| AirPods 5 (Wireless Charging Case)  | ✓       | ✓   | ✓            | ✓        | \-                        | \-     |
| AirPods Pro                         | ✓       | ✓   | ✓            | \-       | \-                        | \-     |
| AirPods Pro 2 (Lightning and USB-C) | ✓       | ✓   | ✓            | ✓        | ✓                         | USB-C  |
| AirPods Pro 3                       | ✓       | ✓   | ✓            | ✓        | ✓                         | \-     |
| AirPods Max                         | ✓       | ✓   | ✓            | \-       | \-                        | \-     |
| AirPods Max 2                       | ✓       | ✓   | ✓            | \-       | \-                        | \-     |

EarPort has only been tested on AirPods Pro 2 (USB-C) so far. If you use
another model, please [tell how it went](https://github.com/Anoryth/earport/issues),
even when everything works.

The battery while the AirPods are away comes from their Bluetooth LE
broadcasts: it works once they have connected to this computer at least once.
Inside a closed case they stay silent: open the lid to refresh their levels.

## Installation

EarPort has two parts, both needed: the GNOME Shell extension, and a small
service (`earport-daemon`) that talks to the AirPods over Bluetooth. You need
GNOME Shell 46 or later, BlueZ, and AirPods paired in GNOME's Bluetooth
settings.

### Fedora, Debian and Ubuntu packages

One package holds the service and the extension, and updates with the rest of
your system. Built on the [openSUSE Build Service](https://build.opensuse.org/package/show/home:Anoryth:earport/earport)
for Fedora 42, 43 and 44, Debian 13, Ubuntu 24.04, 25.10 and 26.04 (x86_64).

```bash
# Fedora
sudo dnf config-manager addrepo --from-repofile="https://download.opensuse.org/repositories/home:/Anoryth:/earport/Fedora_$(rpm -E %fedora)/home:Anoryth:earport.repo"
sudo dnf install earport

# Debian 13 (Ubuntu: replace Debian_13 with xUbuntu_24.04, xUbuntu_25.10 or xUbuntu_26.04)
repo=https://download.opensuse.org/repositories/home:/Anoryth:/earport/Debian_13
curl -fsSL "$repo/Release.key" | gpg --dearmor | sudo tee /usr/share/keyrings/earport.gpg > /dev/null
echo "deb [signed-by=/usr/share/keyrings/earport.gpg] $repo/ /" | sudo tee /etc/apt/sources.list.d/earport.list
sudo apt update && sudo apt install earport
```

Log out and back in, then enable EarPort in the Extensions app. If you used
the quick install below before, remove that copy first (`install-daemon.sh --uninstall`).

### Quick Install (any distribution)

**1. The service**, prebuilt for x86_64 and ARM64: no compiler, no sudo,
installed in your home directory. Run the same command again to update it.

```bash
curl -fsSL https://github.com/Anoryth/earport/releases/latest/download/install-daemon.sh | bash
```

<details>
<summary>Prefer to check what you run? Same install, step by step</summary>

```bash
base=https://github.com/Anoryth/earport/releases/latest/download
curl -fsSLO "$base/install-daemon.sh"
curl -fsSLO "$base/earport-daemon-linux-$(uname -m).tar.gz"
curl -fsSLO "$base/SHA256SUMS"
sha256sum --check --ignore-missing SHA256SUMS
gh attestation verify install-daemon.sh --repo Anoryth/earport   # optional: built by this repository's CI
less install-daemon.sh   # read it
bash install-daemon.sh --from-file "earport-daemon-linux-$(uname -m).tar.gz"
```

</details>

**2. The extension**, from [extensions.gnome.org](https://extensions.gnome.org/extension/11097/earport/),
or from the zip of the [latest release](https://github.com/Anoryth/earport/releases/latest):

```bash
gnome-extensions install earport@anoryth.github.io.shell-extension.zip
```

Log out and back in (Wayland), then enable EarPort in the Extensions app.

### Nix

A flake builds both parts from source. Try the service with
`nix run github:Anoryth/earport#earport-daemon`, or install both with
[Home Manager](https://nix-community.github.io/home-manager/): add the flake
as an input (`inputs.earport.url = "github:Anoryth/earport";`), then

```nix
modules = [ earport.homeManagerModules.default ./home.nix ];  # flake.nix
services.earport.enable = true;                               # home.nix
```

The module runs the service as a `systemd` user service. Log out and back in,
then enable EarPort in the Extensions app.

### Build from Source

```bash
# Debian/Ubuntu
sudo apt install meson ninja-build libglib2.0-dev libbluetooth-dev
# Fedora
sudo dnf install meson ninja-build glib2-devel bluez-libs-devel
# Arch Linux
sudo pacman -S meson ninja glib2 bluez-libs
```

For the HD microphone, add `libavcodec-dev libpipewire-0.3-dev` (Debian/Ubuntu),
`libavcodec-free-devel pipewire-devel` (Fedora) or `ffmpeg pipewire` (Arch).
Then, as your regular user:

```bash
./install.sh
```

This installs the service for your user (in `~/.local`, no sudo) and the
extension. The manual steps are in [CONTRIBUTING.md](CONTRIBUTING.md).

## Usage

Connect your AirPods: the EarPort tile appears in Quick Settings. Click it to
see the batteries and change the noise control mode; the preferences hold the
rest.

### Ear Detection & Media Control

Playback pauses when you take one or both AirPods out of your ears, and
resumes when you put them back.

Press the stem twice to skip to the next track, or three times to go back
(turn off **Change Tracks With the Stem** to keep play/pause only). While an
application records, a single press mutes or unmutes the microphone, as in a
call on an iPhone; it is back on when the recording ends.

### Switching With Your Apple Devices (Experimental)

Turn on **Switch With Your Apple Devices** in the preferences. The computer
then presents itself as an Apple device to the AirPods, from your session
only: nothing to change in `/etc/bluetooth/main.conf`, no root, no pairing
again. From then on, as between a Mac and an iPhone:

- the AirPods stay connected to the computer and to your iPhone (or iPad, or Mac) at the same time;
- they play from the one you start playing on: when another device takes them, playback pauses here, and resumes after a notification read aloud or a call;
- **Use on This Computer** in the menu brings them back at once;
- taking out one AirPod keeps the computer connected while it plays.

How the AirPods choose between Apple devices is not documented anywhere:
EarPort's behavior was worked out by watching a Mac and an iPhone, then
checked in many live tests. The idea of presenting the computer as an Apple
device comes from [LibrePods](https://github.com/librepods-org/librepods).

Limitations: tested with AirPods Pro 2 and an iPhone so far. With more than
two devices, the AirPods choose which ones they keep. The quiet reconnection
needs BlueZ 5.73 or later. Other Apple accessories nearby may also take the
computer for an Apple device. After turning it off, the AirPods may keep the
computer next to your iPhone until they next go back in their case.

### HD Microphone (Experimental)

The usual Bluetooth microphone drops the sound to call quality while it is
open. With **HD Microphone** on in the preferences, EarPort adds an input
named after your AirPods with "(HD)": their microphone arrives in high
quality, and playback stays in high quality. Choose it in Settings › Sound or
in your app. Conversation Awareness is paused while it records.

It needs EarPort built with FFmpeg's AAC decoder and PipeWire: the Fedora (43
and later), Debian and Ubuntu packages have it, and so does a build from
source with `libavcodec` and `libpipewire` installed. The prebuilt service of
the quick install doesn't (the switch is then not shown).

## Uninstallation

- Packages: `sudo dnf remove earport` or `sudo apt remove earport`
- Quick install: `curl -fsSL https://github.com/Anoryth/earport/releases/latest/download/install-daemon.sh | bash -s -- --uninstall`, then remove the extension in the Extensions app
- Built from source: `./install.sh --uninstall`

Your settings stay in `~/.config/earport`.

## Troubleshooting

- **The service doesn't start, or doesn't see the AirPods**: `journalctl --user -u earport-daemon.service -f`
- **The extension doesn't appear**: check that it is enabled (`gnome-extensions list --enabled | grep earport`), then look for errors with `journalctl -f /usr/bin/gnome-shell`

### Collecting debug logs

Raw AirPods packets are only logged in debug mode. To include them in the
service logs (useful when reporting a bug):

```bash
systemctl --user edit earport-daemon.service
# Add the following lines, then save:
#   [Service]
#   Environment=G_MESSAGES_DEBUG=all
systemctl --user restart earport-daemon.service
```

Remove the override afterwards with `systemctl --user revert earport-daemon.service`.

## Contributing

Bug reports, test reports on other models and translation reviews are very
welcome: the German, Spanish, Italian, Brazilian Portuguese and Dutch
translations are machine-assisted first drafts. See [CONTRIBUTING.md](CONTRIBUTING.md)
for building, testing and translating.

## Credits

This project is based on the protocol reverse-engineering work from the [LibrePods](https://github.com/librepods-org/librepods) project by Kavish Devar. EarPort is an independent project and is not affiliated with LibrePods.

The HD microphone stream was worked out in LibrePods: protocol found by Kavish Devar and the LibrePods reverse-engineering community, first implemented by LuanAdemi ([LibrePods PR #655](https://github.com/librepods-org/librepods/pull/655)).

The proximity card idea comes from the [OscarHickman/earport](https://github.com/OscarHickman/earport) fork.

AirPods is a trademark of Apple Inc. This project is not affiliated with or endorsed by Apple.

## License

This project is licensed under the GNU General Public License v3.0 - see the [LICENSE](LICENSE) file for details.
