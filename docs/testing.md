# Testing

## Nested smoke test

Start the compositor from an existing Wayland session.

```sh
./build/opossumwm --nested --verbose --startup foot
```

1. Type a command such as `printf 'first window\n'` in Foot and check the output.
2. Press Super+Return. Two terminal windows should tile side by side.
3. Click the first terminal’s tile and type in it. Press Super+Tab and check that the other terminal takes input.
4. Press Super+Q. The focused terminal should close and the remaining terminal should take focus.
5. Optionally launch `weston-eventdemo` from Foot and right-click its title bar to exercise an XDG popup. Click outside the popup to dismiss it.
6. Resize the parent window and check that the nested session continues drawing. Exit with Super+Shift+Escape or Ctrl+C in the host terminal and check that the nested socket disappears.

The `wayland-utils` package supplies `wayland-info`. You can use it from a separate host terminal with the socket name printed by opossumWM.

```sh
WAYLAND_DISPLAY=wayland-N wayland-info
```

## Test the window-management controls

1. Open two terminals. Press Super+Space to cycle through the three layouts. In monocle, use Super+Tab to bring each terminal forward.
2. Send the focused terminal to workspace 2 with Super+Shift+2. Switch with Super+2, type in that terminal, and return with Super+1.
3. Toggle floating with Super+V. Hold Super and drag the window with either mouse button to move or resize it. Toggle fullscreen with Super+F and restore the window.
4. Press Super+Shift+S to stash the focused window. Super+S shows and hides it.
5. For nested output testing, start with `--outputs 2`. Put a window on each output. Change workspaces on one with Super+1–9 or Waybar and verify that the other stays on its current workspace. Close one host window and check that its visible clients relocate to the active workspace on the remaining output.

## Automated Arch smoke test

The test runs a separate Weston parent under Xvfb. opossumWM and its clients communicate over Wayland. Install the optional test tools on Arch and pass the built binary to the script.

```sh
sudo pacman -Syu --needed weston xorg-server-xvfb xorg-xauth xorg-xwd xdotool python ttf-dejavu wayland-utils wl-clipboard waybar grim
dbus-run-session -- xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  timeout 100 ./tests/nested-smoke.sh ./build/opossumwm
```

The test reads rendered pixels and Wayland events from Foot clients. It checks Foot windows with outlines and no client title bars, live gradient colors and direction changes, per-app decoration rules, the three layouts, hover focus, promotion to master, master counts from zero to two, workspace focus, tile movement and resizing, fullscreen, maximize, floating drag, and the scratchpad. A second nested compositor verifies keyboard monitor focus, window placement by output rule, workspace switching, local Waybar clicks, and window migration to the active workspace of the surviving monitor. The suite also checks XDG popup dismissal, clipboard transfer, and socket cleanup on exit, SIGTERM, and parent disconnect.

## Visual effects checks

The same smoke script captures the nested output during a linear animation. It checks opening and closing opacity, typing before the opening transition finishes, workspace slide, an intermediate resize position, a floating shadow, and idle frame scheduling after the final transition. It first runs the window-management checks with effects disabled so their pixel assertions remain exact.

The script also checks display-free config validation, first-launch example creation, a per-event opening style, rule-based workspace and geometry, custom key and mouse commands, and live theme changes. It checks that a rejected reload leaves the current border colors and shortcuts active.

SceneFX 0.5 is built separately and needs a DRM render device. On supported hardware, launch `opossumwm-fx --nested --blur --startup foot`, open another terminal, float it, and move it over the tiled terminal. Check that the background softens only beneath the floating window and that the corners expose the scene underneath. Include parent-window resizing in this test. This rendering check needs hardware.

## Direct session

After the nested smoke test, switch to a free VT and log in as a regular user. Start the direct session from your source directory with `dbus-run-session`.

```sh
dbus-run-session -- ./build/opossumwm --tty --startup foot
```

This mode needs access to the active session and DRM devices. On Arch, a normal logind session supplies seat access. Exit with Super+Shift+Escape. If input or rendering fails, switch back to another VT and terminate opossumWM from there. Direct DRM and GPU rendering require verification on a physical system.

The standard GLES2 build offers explicit DRM synchronization when the renderer and display backend both support it. Look for `Enabled explicit DRM synchronization` in the compositor log. Test typing and screen sharing in a GPU-accelerated app on the affected system. Open and move windows across workspaces during the test. Close and outgoing workspace animations can retain a completed, synchronized GPU frame within the snapshot budget. If a frame is not ready, the compositor skips that snapshot without blocking input.

## Desktop integration smoke test

The desktop test uses an isolated D-Bus session and a Weston parent under Xvfb. It exercises real Waybar workspace buttons, Rofi keyboard focus, Mako notifications, swaybg, Grim and Slurp, and Swayidle and Swaylock. It verifies that a crashed locker leaves the desktop blank and blocks shortcuts. Install the tools from [desktop setup](desktop.md) and the nested test dependencies above.

```sh
dbus-run-session -- xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  timeout 100 ./tests/desktop-smoke.sh ./build/opossumwm
```

Set `OPOSSUM_TEST_XWAYLAND=1` to test an installed XWayland server with XTerm. Set `OPOSSUM_TEST_PORTAL=1` to select monitors and windows through the packaged Rofi chooser and verify their ScreenCast streams. The window test checks that an overlapping window stays private, verifies capture on another workspace, and checks that closing the window or locking the session ends sharing. The test uses a native PipeWire consumer and requires `python-gobject`, `libpipewire`, a C compiler, `pkgconf`, PipeWire, WirePlumber, Rofi, and [xdg-desktop-portal-wlr 0.9.0 or later](desktop.md#screen-sharing-and-portals). Set `OPOSSUM_TEST_PORTAL_BACKEND` to the absolute path of a locally built backend to test it inside the isolated D-Bus session.

Use the installed compositor for the default desktop test. It checks startup with a fresh user config, the missing-font diagnostic, the Rofi launcher from the Waybar button and keyboard shortcut, keyboard layout and repeat, and live fractional scaling.

```sh
dbus-run-session -- xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  bash tests/session-smoke.sh /usr/bin/opossumwm
```

The desktop and original nested tests passed on Arch Linux with Pixman, including runs with AddressSanitizer and UndefinedBehaviorSanitizer. A disposable test account was also used to verify Swaylock's PAM unlock and return of application focus. The physical session and display-manager login still need hardware checks.

## Animation rules, monitor discovery, and pointer capture

After a Meson build, run `meson test -C build --print-errorlogs` for cubic Bézier endpoint, inversion, and overshoot checks, plus animation-rule inheritance and command-line precedence. `tests/animation-config.sh build/opossumwm` checks valid effect configurations and rejects malformed curves.

With the existing nested-test dependencies installed, these tests exercise pixels and protocol behavior.

```sh
xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  tests/animation-rules-smoke.sh ./build/opossumwm
xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  tests/pointer-smoke.sh ./build/opossumwm ./build/pointer-test
```

The pointer test checks locked motion, scaled unlock cursor hints, and confinement-region changes. The installed-session test also checks that `--list-outputs` produces valid TOML and that regular and primary selections survive their original owners exiting. These nested tests do not replace FPS game and mixed-refresh testing on physical hardware.

## File drag and drop

With the nested test dependencies and GTK 3 Python bindings installed:

```sh
xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  tests/file-drag-smoke.sh ./build/opossumwm
```

This sends a real pointer drag between two independent GTK processes, transfers a file URI, and reads the ZIP contents at the destination. It uses an isolated Wayland display and temporary test files.

## GTK dialog roles and focus-loss regression

With GTK 3/4 Python bindings and XWayland installed:

```sh
xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  tests/dialog-role-smoke.sh ./build/opossumwm
```

This checks that creating an xdg-dialog object does not float a normal GTK4 main window, that a modal child floats, and that standalone authentication-agent and fixed-size Steam-updater roles float. The helpers imitate these roles; they do not perform a real drive mount or Steam update. The pointer suite also opens another window while the game-like test client has capture, verifies release, and checks that raw motion no longer reaches the old game.

### Workspace transition regression check

`xvfb-run -a bash tests/workspace-animation-smoke.sh build/opossumwm` renders push, cover, sweep, lift, crossfade, and focus transitions through a Weston parent. It verifies intermediate pixels in both directions, distinct horizontal/vertical and crossfade/focus frames, final geometry, rapid-switch recovery, and config-save reload without restarting. Set `OPOSSUM_TEST_TWO_OUTPUTS=1` and give Xvfb a `1700x700x24` screen to also verify that every intermediate frame leaves a neighboring output unchanged. Requires Weston, Xvfb, xdotool, Foot, Grim, and Python Pillow. `tests/config-reload-smoke.sh` additionally checks included files, atomic saves, invalid-edit recovery, and disabling/re-enabling automatic reload.

### Arch installer repair regression

`bash tests/session-launcher.sh` verifies that the session launcher rejects missing, empty, and silently invalid executables, and forwards normal session arguments correctly.

`tests/arch-install-repair.sh CHECKOUT` is destructive and refuses to run without root and `OPOSSUM_TEST_DISPOSABLE=1`. Use only a disposable Arch container with build/runtime dependencies installed, no existing opossumWM installation, a checkout readable by `nobody`, and passwordless sudo configured for that test account (the account must not be expired). It reproduces zero-length unowned files, a corrupt cached archive, and truncated installed files. It verifies backup and recovery through real makepkg/pacman transactions, then checks that a simulated foreign package owner blocks replacement. Never run this regression on a personal installation.

### Monitor reload transactions

`xvfb-run -a bash tests/output-reload-smoke.sh build/opossumwm` verifies live scale and rotation changes through rendered output-state commits. `output-mode-unit` uses synthetic advertised 60 Hz and 165.003 Hz modes and mocked render/test/commit failure stages to verify mode selection, preservation, and transaction rejection. These tests do not exercise physical DRM link training, NVIDIA scanout, or the monitor accepting a high-refresh signal.
