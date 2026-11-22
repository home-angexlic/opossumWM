# opossumWM

[Current source and Arch package](https://github.com/home-angexlic/opossumWM/tree/release/opossumwm-0.1.0)

A lightweight, configurable Wayland tiling compositor for Arch Linux. It gives each monitor its own workspaces and lets you change layouts, colors, animations, and shortcuts in TOML.

[Install](#install-on-arch-linux) · [Shortcuts](#shortcuts) · [Configure](#configure) · [Desktop setup](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/desktop.md) · [Performance](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/performance.md)

![opossumWM desktop with tiled terminal windows and a Waybar panel](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/opossumwm-0.7-desktop.png)

## Install on Arch Linux

The package targets **Arch Linux on x86_64** and uses wlroots 0.20.2 or a newer 0.20.x version. Run `makepkg` as your regular user. It uses Pacman to install missing dependencies and the finished package. [Arch package recipe](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/packaging/arch/PKGBUILD)

```sh
sudo pacman -Syu --needed git base-devel
git clone --branch release/opossumwm-0.1.0 https://github.com/home-angexlic/opossumWM.git
cd opossumWM/packaging/arch
makepkg -si
```

Choose **opossumWM** at your login screen, or run `opossumwm-session` from a local text console. To try it in a window on an existing Wayland desktop, run:

```sh
opossumwm --nested --desktop
```

Press **Super+Shift+Escape** to exit, or press **Ctrl+C** in the host terminal if the parent desktop intercepts the shortcut. Run `opossumwm --doctor` to check your setup. [Desktop setup](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/desktop.md) · [TTY and nested testing](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/testing.md)

<details>
<summary>Update an existing installation</summary>

Run these commands from the root of your release checkout. Log out and back in after installing.

```sh
git pull --ff-only
cd packaging/arch
makepkg -si
```

</details>

## Features

- **Tiling and window controls.** Dwindle, master-stack, and monocle layouts with adjustable gaps and master count. Drag tiles, float windows, or tuck one away in the scratchpad.
- **Independent monitors.** Nine workspaces per monitor with remembered layout and focus. Configure each connector’s resolution, refresh rate, position, scale, and rotation.
- **Window switcher.** Alt+Tab opens a built-in grid of Wayland and XWayland windows across workspaces and monitors.
- **Editable appearance.** Set background and border colors, gradients, shadows, opacity, and animation timing directly. The optional `opossumwm-fx` build adds GPU rounding and blur through SceneFX.
- **Desktop integration.** Foot, Waybar, Rofi, Mako, and a PolicyKit agent for direct sessions. Optional XWayland supports X11 applications. Monitor and window sharing use PipeWire and `xdg-desktop-portal-wlr` 0.9.0 or newer. [Desktop setup](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/desktop.md)

## Shortcuts

**Super** is the Windows key on most keyboards. Use the number row for workspaces.

| Shortcut | Action |
| --- | --- |
| Super+Enter | Open a terminal |
| Super+D | Open the app launcher |
| Alt+Tab | Zoom out to the window grid. Release Alt to switch or press Escape to cancel |
| Super+1–9 | Switch workspaces on the selected monitor |
| Super+Shift+1–9 | Send a window to another workspace |
| Super+left drag | Move a window |
| Super+right drag | Resize tiles at a divider or resize a floating window |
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
| Alt+Tab | Cycle open windows across workspaces and monitors. Shift reverses direction |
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
| Super+right drag | Resize both tiles near a divider, or resize a floating window |
| Super+Shift+S | Put the focused window in the single-window scratchpad |
| Super+S | Show or hide the scratchpad window |
| Super+Shift+Escape | End the opossumWM session |

Super is the Windows key on most keyboards. Workspaces use the number row. In monocle, use Super+Tab to cycle windows that share the same tile.

</details>

## Configure

The first launch creates `~/.config/opossumwm/config.toml` or the equivalent under `$XDG_CONFIG_HOME`. Edit the existing sections and press **Super+Shift+R** to reload. Use `opossumwm --check-config` to validate your settings. [Configuration reference](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/configuration.md) · [Example TOML](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/examples/config.toml)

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

The package recipe builds the bundled source archive. To work on the editable sources, run these commands from the repository root.

```sh
sudo pacman -Syu --needed base-devel meson ninja wlroots0.20 wayland wayland-protocols libxkbcommon libinput libdrm pixman pango foot ttf-dejavu
meson setup build --buildtype=release
meson compile -C build
./build/opossumwm --nested --startup foot
```

Use `WLR_RENDERER=pixman` if renderer initialization fails. To build `opossumwm-fx`, install `scenefx` and configure Meson with `-Dscenefx=enabled`. SceneFX needs a DRM render device with OpenGL ES support. [Testing and hardware coverage](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/testing.md)

</details>

[Architecture](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/architecture.md) · [Testing](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/testing.md) · [Performance measurements](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/performance.md) · [Roadmap](https://github.com/home-angexlic/opossumWM/blob/release/opossumwm-0.1.0/docs/roadmap.md)

[MIT license](LICENSE) · Based on the [wlroots TinyWL example](https://gitlab.freedesktop.org/wlroots/wlroots/-/tree/0.20.2/tinywl).
