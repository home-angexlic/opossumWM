# opossumWM

opossumWM is an MIT-licensed tiling Wayland desktop for Linux. The Arch package starts with Foot, a Waybar panel, the Rofi app launcher, and notifications. Monitor and window sharing use xdg-desktop-portal-wlr 0.9.0 or later. An optional SceneFX build adds GPU rounded corners and background blur.

## Requirements

- Arch Linux on x86_64. Start from a login manager, a local Linux text console, or an existing Wayland desktop.
- The Arch package uses wlroots 0.20.2 or a later 0.20.x release, Wayland, and libxkbcommon. `makepkg` installs missing dependencies through Pacman.
- The package installs Foot and a monospace font. Install the portal separately for screen sharing and desktop dialogs.

## Install from GitHub

1. Install Git and the Arch build tools.

   ```sh
   sudo pacman -Syu --needed git base-devel
   ```

2. Clone this repository. If you downloaded the source archive instead, extract it and open the resulting `opossumWM` folder.

   ```sh
   git clone --branch release/opossumwm-0.1.0 https://github.com/home-angexlic/opossumWM.git
   cd opossumWM
   ```

3. Build and install the package as your regular user. Pacman may prompt for your password when installing dependencies or the finished package.

   ```sh
   cd packaging/arch
   makepkg -si
   opossumwm --version
   ```

4. Select **opossumWM** at your login screen. From a local Linux text console, sign in as your regular user and run:

   ```sh
   opossumwm
   ```

Press **Super+Shift+Escape** to exit. Run `opossumwm --doctor` to check the config, fonts, launcher, and screen-sharing tools. If you already cloned the release branch, run `git pull --ff-only` from that checkout, then rebuild with `makepkg -si` in `packaging/arch`.

## Build the editable source with Meson

The Arch recipe packages the bundled 0.7.0 source archive. Run these commands from the repository root to build local code changes.

```sh
sudo pacman -Syu --needed base-devel meson ninja wlroots0.20 wayland wayland-protocols libxkbcommon libinput libdrm pixman foot ttf-dejavu
meson setup build --buildtype=release
meson compile -C build
./build/opossumwm --version
```

## Run a nested session

Start opossumWM from a terminal inside your existing **Wayland** desktop.

```sh
./build/opossumwm --nested --startup foot
```

The **opossumWM** window opens on your desktop and the terminal prints its separate socket name. If you installed the package, use `opossumwm` in place of `./build/opossumwm`. If renderer initialization fails, start it with Pixman for software rendering.

```sh
WLR_RENDERER=pixman ./build/opossumwm --nested --startup foot
```

| Input | Action |
| --- | --- |
| Hover or click a window | Focus the window |
| Super+Return | Start a terminal |
| Super+D | Open Rofi’s application menu |
| Alt+Tab | Search open windows across workspaces and monitors. Enter switches, Escape cancels |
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
| Super+left drag | Move a window freely, including between monitors. Tiles shrink during the drag and snap back into the layout on release |
| Super+1–9 during a left drag | Carry the window to a numbered workspace |
| Super+right drag | Resize a floating window |
| Super+Shift+S | Put the focused window in the single-window scratchpad |
| Super+S | Show or hide the scratchpad window |
| Super+Shift+Escape | End the opossumWM session |

Super is the Windows key on most keyboards. Workspaces use the number row. In monocle, use Super+Tab to cycle windows that share the same tile.

Set `OPOSSUMWM_TERMINAL` to an executable name or path before starting opossumWM to replace the default. Use `--startup 'command with arguments'` to run a shell command on the nested display. To launch a separate native client from your host terminal, take the socket name printed by opossumWM and run `WAYLAND_DISPLAY=wayland-N foot`, substituting that name.

The parent compositor can intercept your shortcuts. Close the **opossumWM** host window or press Ctrl+C in the host terminal used to launch it if the quit shortcut does not reach the nested session. The initial host window uses an 800×560 buffer and follows later size requests from the parent.

See [testing and TTY launch](docs/testing.md) and [architecture](docs/architecture.md) for details.

## Try the packaged desktop in a window

From an existing Wayland desktop, start a separate opossumWM desktop in a window.

```sh
opossumwm --nested --desktop
```

Use the workspace buttons in Waybar and press **Super+D** for Rofi. [Desktop preview](docs/opossumwm-0.7-desktop.png) · [Desktop setup, screenshots, locking, XWayland, and portals](docs/desktop.md)

## Configure and reload

The first launch creates `~/.config/opossumwm/config.toml`, or its equivalent under `$XDG_CONFIG_HOME`. Edit it to customize layouts, gaps, focus, colors, animation settings, keyboard and mouse shortcuts, and application rules. Press **Super+Shift+R** to apply your changes in the current session.

```sh
opossumwm --check-config
opossumwm --check-config --config /path/to/config.toml
```

[Configuration guide](docs/configuration.md) · [Example TOML](examples/config.toml) · [Remaining features](docs/roadmap.md)

## Performance

The nested Arch benchmark recorded about 14 MiB of compositor PSS with 24 Foot windows and no output submissions during the four-second idle samples. Use `--frame-trace FILE` to capture frame and presentation timings. [Measurements and reproduction steps](docs/performance.md)

## Visual effects

The standard `opossumwm` command animates window opening and closing, layout movement and resizing, workspace changes, fullscreen, floating transitions, and the scratchpad. Focus changes animate the border and the unfocused window's opacity. Interactive dragging follows the pointer directly.

```sh
opossumwm --nested --startup foot --animation-ms 240 --animation-curve spring
```

| Option | Effect |
| --- | --- |
| `--animation-ms N` | Override the event-specific animation durations with a value from 0 to 2000 ms. |
| `--animation-curve CURVE` | Choose `ease-out`, `linear`, `spring`, or `bounce`. |
| `--window-animation STYLE` | Choose `slide`, `fade`, `zoom`, `pop`, or `scale` for opening, closing, and the scratchpad. |
| `--no-animations` | Disable animation timelines. |
| `--no-decorations` | Disable borders and the styled background. It also disables SceneFX corner rounding. |
| `--no-shadows` | Disable floating window shadows. |
| `--inactive-opacity P` | Set opacity for unfocused windows from 0 to 1. The default is 0.94. |

To run with the plain Phase 2 appearance, use all four switches below.

```sh
opossumwm --nested --startup foot --no-animations --no-decorations --no-shadows --inactive-opacity 1
```

For a dark neutral background, warm focused outlines, and quick fades, set `preset = "graphite"` in `[theme]`. Set `gaps_single` in `[general]` to give a lone tiled window a different outer gap. [Configuration guide](docs/configuration.md)

### GPU rounded corners and blur

The Arch build also produces `opossumwm-fx`. It uses SceneFX 0.5 and needs a DRM render device with OpenGL ES support. If you built outside `makepkg`, install `scenefx` and configure Meson with `-Dscenefx=enabled`. The standard command can be built on its own with `-Dscenefx=disabled`.

```sh
sudo pacman -S --needed scenefx
opossumwm-fx --nested --startup foot --blur
```

Open a second terminal with Super+Return, then press Super+V to float it over the first. Blur is opt-in and applies behind floating windows, which become partially translucent in this mode. Adjust the effect with `--blur-radius`, `--blur-passes`, or `--blur-strength`. Use `opossumwm` for Pixman and other standard wlroots renderers.

Compatible Wayland apps suppress their title bars by default. Window outlines default to two pixels. Set `[theme]` with `preset = "vibrant"` for gradient outlines and livelier transitions. The portable effects passed nested Arch testing. The SceneFX executable builds and detects a missing DRM device. Rounded-corner and blur rendering still need a GPU test.

## Window management

- **Dwindle** divides the remaining area along its longer side for each successive tile. **Master-stack** arranges windows in a master column and a stack column. The master count belongs to each workspace on each monitor. **Monocle** gives the tiled windows the same area and raises the focused one. Tiles use eight-pixel gaps.
- Each monitor has its own workspaces 1–9, with a separate layout and remembered focus for each workspace. A monitor selected with Super+Comma or Super+Period receives workspace shortcuts and newly opened windows until you move or click the mouse. Waybar buttons switch workspaces on the monitor that shows them. Application rules can choose a monitor by its output name.
- When a monitor is disconnected, its active workspace's windows move to the active workspace of an available monitor. Windows from its other workspaces keep their workspace numbers.
- To try multiple outputs in a nested session, use `opossumwm --nested --outputs 2 --startup foot`. The parent compositor places the resulting host windows.
- Fullscreen hides other windows on that output. Maximized windows keep the outer gaps and respect the space reserved by the panel. An app rule can decline fullscreen requests while keeping Super+F available.
- Send a visible scratchpad window to another workspace to return it to regular window management and free the scratchpad slot.

The smoke test uses the Pixman renderer in nested Arch Linux. Physical DRM output, GPU rendering, and physical hotplug still need hardware testing. The roadmap tracks remaining animations, gradient borders, desktop features, and hardware checks.

The implementation follows the wlroots 0.20.2 API and draws on the upstream TinyWL example. The upstream license notices are included. [wlroots 0.20.2 TinyWL](https://gitlab.freedesktop.org/wlroots/wlroots/-/tree/0.20.2/tinywl)
