# opossumWM

opossumWM is an MIT-licensed Wayland compositor for Linux. Version 0.2.0 adds automatic tiling and workspaces to the native Wayland desktop. It routes keyboard and pointer input through wlroots and uses the scene graph to render damaged regions.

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
   git clone --branch phase-2 https://github.com/home-angexlic/opossumWM.git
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

The Arch recipe packages the bundled 0.2.0 source archive. Run these commands from the repository root to build local code changes.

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
| Click a window | Focus the window |
| Super+Return | Start a terminal |
| Super+Tab or Super+arrow | Cycle focus or focus a window in that direction |
| Super+Q | Ask the focused application to close |
| Super+1–9 | Switch workspace |
| Super+Shift+1–9 | Send the focused window to another workspace |
| Super+Space | Cycle this workspace through dwindle, master-stack, and monocle |
| Super+V | Toggle tiling and floating |
| Super+F or Super+M | Toggle fullscreen or maximize |
| Super+Shift+arrow | Move a floating window or swap two tiled windows |
| Super+Ctrl+arrow | Resize a floating window or adjust the main tile split |
| Super+left drag / Super+right drag | Move or resize a floating window |
| Super+Shift+S | Put the focused window in the single-window scratchpad |
| Super+S | Show or hide the scratchpad window |
| Super+Shift+Escape | End the opossumWM session |

Super is the Windows key on most keyboards. Workspaces use the number row. In monocle, use Super+Tab to cycle windows that share the same tile.

Set `OPOSSUMWM_TERMINAL` to an executable name or path before starting opossumWM to replace the default. Use `--startup 'command with arguments'` to run a shell command on the nested display. To launch a separate native client from your host terminal, take the socket name printed by opossumWM and run `WAYLAND_DISPLAY=wayland-N foot`, substituting that name.

The parent compositor can intercept your shortcuts. Close the **opossumWM** host window or press Ctrl+C in the host terminal used to launch it if the quit shortcut does not reach the nested session. The initial host window uses an 800×560 buffer and follows later size requests from the parent.

See [testing and TTY launch](docs/testing.md) and [architecture](docs/architecture.md) for details.

## Window management

- **Dwindle** divides the remaining area along its longer side for each successive tile. **Master-stack** places the first tile beside a vertical stack. **Monocle** gives the tiled windows the same area and raises the focused one. Tiles use eight-pixel gaps.
- All outputs switch to the same numbered workspace. Each workspace remembers its layout and focus. Within it, each output tiles the windows assigned to that output. Windows relocate to an available output when their output closes.
- To try multiple outputs in a nested session, use `opossumwm --nested --outputs 2 --startup foot`. The parent compositor places the resulting host windows.
- Fullscreen hides other windows on that output. Maximizing fills the output while keeping other windows available.
- Send a visible scratchpad window to another workspace to return it to regular window management and free the scratchpad slot.

The smoke test uses the Pixman renderer in nested Arch Linux. Physical DRM output, GPU rendering, and physical hotplug still need hardware testing. Workspace animations, adjustable monitor settings and gaps, TOML, window rules, and XWayland are future work.

The implementation follows the wlroots 0.20.2 API and draws on the upstream TinyWL example. The upstream license notices are included. [wlroots 0.20.2 TinyWL](https://gitlab.freedesktop.org/wlroots/wlroots/-/tree/0.20.2/tinywl)
