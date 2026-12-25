# opossumWM

A lightweight, configurable Wayland compositor for Arch Linux and Debian testing. Configure tiling, monitors, colors, animations, and shortcuts in TOML.

[Install](#install) · [Features](#features) · [Shortcuts](#shortcuts) · [Configuration](#configuration) · [Documentation](#documentation)

## Install

### Arch Linux (x86_64)

Build and install from the release branch:

```sh
sudo pacman -Syu --needed git base-devel
git clone --branch release/opossumwm-0.1.0 https://github.com/home-angexlic/opossumWM.git
cd opossumWM/packaging/arch
makepkg -si
```

The standard Arch `makepkg -si` workflow installs dependencies, builds, runs checks, and installs through pacman. Personal configuration is preserved. Debug packages are disabled by default.

### Debian testing (amd64)

Run these commands on Debian testing:

```sh
sudo apt update
sudo apt install git build-essential debhelper meson ninja-build pkgconf \
  libwlroots-0.20-dev libscenefx-0.5-dev libwayland-dev wayland-protocols \
  libxkbcommon-dev libinput-dev libdrm-dev libpixman-1-dev python3
git clone --branch release/opossumwm-0.1.0 https://github.com/home-angexlic/opossumWM.git
cd opossumWM
dpkg-buildpackage -us -uc -b
sudo apt install ../opossumwm_0.7.0_amd64.deb
```

Debian 13 stable does not provide the required wlroots 0.20 development package. See the [Debian guide](docs/debian.md) for updates, notifications, and the current screen sharing limitation.

Choose **opossumWM** in your login manager, or start `opossumwm-session` from a local text console. To try it in a window inside an existing Wayland session:

```sh
opossumwm --nested --desktop
```

Run `opossumwm --doctor` to check your setup, or `opossumwm-health` inside the session for monitor modes, CPU, and RAM. See [troubleshooting](docs/troubleshooting.md) for app and session logs. Press **Super+Shift+Escape** to exit.

<details>
<summary>Update an existing installation</summary>

On Arch, run these commands from the root of your release checkout. Log out and back in after installing. For automatic recovery from a damaged checkout or package, run `./update.sh` from the checkout root; it preserves the old folder and your personal config. Debian update commands are in the [Debian guide](docs/debian.md).

```sh
git pull --ff-only
cd packaging/arch
makepkg -si
```

</details>

<details>
<summary>Optional recovery for a damaged installation</summary>

If an old cached package is corrupt, run `makepkg -Cfsi` in `packaging/arch` to force a fresh build. If pacman reports unowned conflicting opossumWM files, run `./install.sh` once from the repository root. This recovery helper backs up those files and validates a fresh package before installing. It refuses to overwrite files owned by another package. Normal installation and future updates continue to use `makepkg -si`; the helper is not required for a healthy installation.

</details>

## Features

- **Tiling and window controls.** Dwindle, master-stack, and monocle layouts with adjustable gaps and master count. Drag tiles, float windows, or tuck one away in the scratchpad.
- **Independent monitors.** Nine workspaces per monitor with remembered layout and focus. Configure each connector’s resolution, refresh rate, position, scale, and rotation. Discover connected monitors with `opossumwm --list-outputs`.
- **Editable appearance.** Set background and border colors, static gradients, shadow offsets, opacity, cursor theme, and animation timing directly. Adjust horizontal and vertical gaps independently. Choose window and workspace effects, per-app animation rules, dialog effects, and cubic Bézier easing. The optional `opossumwm-fx` build adds GPU rounding and blur through SceneFX.
- **Desktop integration.** Foot, Waybar, Rofi, optional notifications, clipboard persistence, and a PolicyKit agent for direct sessions. Optional XWayland supports X11 applications. Monitor and window sharing use PipeWire and `xdg-desktop-portal-wlr` 0.9.0 or newer. [Desktop setup](docs/desktop.md)

## Shortcuts

**Super** is the Windows key on most keyboards. Use the number row for workspaces.

| Shortcut | Action |
| --- | --- |
| Volume up / down / mute | Control the default audio output |
| Super+Enter | Open a terminal |
| Super+D | Open the app launcher |
| Super+1–9 | Switch workspaces on the selected monitor |
| Super+Shift+1–9 | Send a window to another workspace |
| Super+left drag | Move a window |
| Super+right drag | Resize the tile split or a floating window |
| Super+Space | Cycle the layout |
| Super+Shift+R | Reload the config |
| Super+Shift+Escape | Exit the session |

<details>
<summary>All default shortcuts</summary>

| Shortcut | Action |
| --- | --- |
| Hover or click a window | Focus the window |
| Super+Return | Start a terminal |
| Super+D | Open Rofi’s application menu |
| Super+Shift+R | Reload the configuration |
| Super+Tab or Super+arrow | Cycle focus or focus a window in that direction |
| Super+Q | Ask the focused application to close |
| Super+1–9 | Switch workspaces on the monitor under the pointer or selected with the keyboard |
| Super+Shift+1–9 | Send the focused window to a workspace on its current monitor |
| Super+Space | Cycle this workspace through dwindle, master-stack, and monocle |
| Super+Comma / Super+Period | Focus the previous or next monitor |
| Super+Shift+Return | Promote the focused tiled window to the first tile in dwindle or master-stack |
| Super+I / Super+O | Increase or decrease the number of master tiles in master-stack |
| Super+Shift+Space | Cycle the configured keyboard layouts |
| Super+V | Toggle tiling and floating |
| Super+F or Super+M | Toggle fullscreen or maximize |
| Super+Shift+arrow | Move a floating window or swap two tiled windows |
| Super+Ctrl+arrow | Resize a floating window or adjust the main tile split |
| Super+left drag | Move a window. Tiles snap back into the layout on release |
| Super+1–9 during a left drag | Carry the window to a numbered workspace |
| Super+right drag | Resize the main split from inside a tile, or resize a floating window |
| Super+Shift+S | Put the focused window in the single-window scratchpad |
| Super+S | Show or hide the scratchpad window |
| Super+Shift+Escape | End the opossumWM session |

Super is the Windows key on most keyboards. Workspaces use the number row. In monocle, use Super+Tab to cycle windows that share the same tile.

</details>

## Configuration

The first launch creates `~/.config/opossumwm/config.toml` or the equivalent under `$XDG_CONFIG_HOME`. Edit the existing sections and press **Super+Shift+R** to reload. Use `opossumwm --check-config` to validate your settings. [Configuration reference](docs/configuration.md) · [Example TOML](examples/config.toml)

```toml
[theme]
background = "#101014"

[decoration]
border_size = 2
gradient = "horizontal"
active_border = "#7AA2FF"
active_border_end = "#E38BFF"
```

## Development

<details>
<summary>Build local changes with Meson</summary>

The Arch package recipe builds the current Git branch instead of a bundled source archive. To work on the editable sources, run these commands from the repository root.

```sh
sudo pacman -Syu --needed base-devel meson ninja wlroots0.20 wayland wayland-protocols libxkbcommon libinput libdrm pixman foot ttf-dejavu
meson setup build --buildtype=release
meson compile -C build
./build/opossumwm --nested --startup foot
```

Use `WLR_RENDERER=pixman` if renderer initialization fails. To build `opossumwm-fx`, install `scenefx` and configure Meson with `-Dscenefx=enabled`. SceneFX needs a DRM render device with OpenGL ES support. [Testing and hardware coverage](docs/testing.md)

</details>

## Documentation

- [Configuration reference](docs/configuration.md)
- [Desktop setup, portals, and screen sharing](docs/desktop.md)
- [Wallpaper switching with possumwall](docs/wallpaper.md)
- [Build and test guide](docs/testing.md)
- [Architecture](docs/architecture.md)
- [Performance notes](docs/performance.md)
- [Roadmap](docs/roadmap.md)
- [Arch package recipe](packaging/arch/PKGBUILD)
- [Debian testing installation](docs/debian.md)

Licensed under [MIT](LICENSE). The compositor is based on the [wlroots TinyWL example](https://gitlab.freedesktop.org/wlroots/wlroots/-/tree/0.20.2/tinywl).
