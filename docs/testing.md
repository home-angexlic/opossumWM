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
5. For nested output testing, start with `--outputs 2`. Close one host window and check that its clients relocate to the remaining output.

## Automated Arch smoke test

The test runs a separate Weston parent under Xvfb. opossumWM and its clients communicate over Wayland. Install the optional test tools on Arch and pass the built binary to the script.

```sh
sudo pacman -Syu --needed weston xorg-server-xvfb xorg-xauth xorg-xwd xdotool python ttf-dejavu wayland-utils wl-clipboard
xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  timeout 45 ./tests/nested-smoke.sh ./build/opossumwm
```

Passed on Arch Linux x86_64 with wlroots 0.20.2 and Pixman. The test reads rendered pixels from two Foot clients. It checks the three layouts, workspace focus, tile movement and resizing, fullscreen, maximize, floating drag, and the scratchpad. It also closes a nested output and checks that a client enters the remaining output, opens and dismisses a Weston XDG popup, checks clipboard transfer, and verifies socket cleanup on exit, SIGTERM, and parent disconnect. The same checks passed with AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection was disabled for that run.

## Direct session

After the nested smoke test, switch to a free VT and log in as a regular user. Start the direct session from your source directory with `dbus-run-session`.

```sh
dbus-run-session -- ./build/opossumwm --tty --startup foot
```

This mode needs access to the active session and DRM devices. On Arch, a normal logind session supplies seat access. Exit with Super+Shift+Escape. If input or rendering fails, switch back to another VT and terminate opossumWM from there. Direct DRM and GPU rendering require verification on a physical system.
