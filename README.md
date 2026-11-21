# opossumWM

opossumWM is an MIT-licensed Wayland compositor for Linux. Version 0.1.0 is the first development milestone. It opens native Wayland applications in a stacked desktop, routes keyboard and pointer input, and uses the wlroots scene graph to render damaged regions.

## Requirements

- Arch Linux on x86_64. Start from an existing Wayland desktop for the first run.
- The Arch package uses wlroots 0.20.2 or a later 0.20.x release, Wayland, and libxkbcommon. `makepkg` installs missing dependencies through Pacman.
- Foot is the default terminal. You can substitute another native Wayland terminal. opossumWM itself can start without `xdg-desktop-portal`.

## Install from GitHub

1. Install Git, the Arch build tools, and Foot.

   ```sh
   sudo pacman -Syu --needed git base-devel foot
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

4. Open a terminal in your current Wayland desktop and start opossumWM in a window.

   ```sh
   opossumwm --nested --startup foot
   ```

Press **Super+Shift+Escape** to quit. If the parent desktop captures the shortcut, press **Ctrl+C** in the terminal you launched from.

## Build the editable source with Meson

The Arch recipe packages the bundled 0.1.0 source archive. Run these commands from the repository root to build local code changes.

```sh
sudo pacman -Syu --needed base-devel meson ninja wlroots0.20 wayland wayland-protocols libxkbcommon foot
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
| Click a window | Focus it and bring it to the front |
| Super+Return | Start a terminal |
| Super+Tab | Cycle through mapped windows |
| Super+Q | Ask the focused application to close |
| Super+Shift+Escape | End the opossumWM session |

Set `OPOSSUMWM_TERMINAL` to an executable name or path before starting opossumWM to replace the default. Use `--startup 'command with arguments'` to run a shell command on the nested display. To launch a separate native client from your host terminal, take the socket name printed by opossumWM and run `WAYLAND_DISPLAY=wayland-N foot`, substituting that name.

The parent compositor can intercept your shortcuts. Close the **opossumWM** host window or press Ctrl+C in the host terminal used to launch it if the quit shortcut does not reach the nested session. The initial host window uses an 800×560 buffer and follows later size requests from the parent.

See [testing and TTY launch](docs/testing.md) and [architecture](docs/architecture.md) for details.

## Phase 1 coverage

- Wayland core surface and subsurface handling, `xdg-shell` v5 toplevels and popups, and the standard Wayland data-device clipboard path.
- Nested Wayland backend, one nested output window, and an explicit DRM/libinput mode for hardware testing.
- Click-to-focus, active-window state, application launch, orderly shutdown, and client window-close requests.

Tiling, floating-window controls, workspaces, fullscreen, output configuration, TOML, animations and effects are future milestones. Desktop protocols for a panel, screenshots, screen sharing, locking and XWayland are also pending.

The implementation follows the wlroots 0.20.2 API and draws on the upstream TinyWL example. The upstream license notices are included. [wlroots 0.20.2 TinyWL](https://gitlab.freedesktop.org/wlroots/wlroots/-/tree/0.20.2/tinywl)
