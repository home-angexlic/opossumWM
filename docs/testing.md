# Testing

## Nested smoke test

Start the compositor from an existing Wayland session.

```sh
./build/opossumwm --nested --verbose --startup foot
```

1. Type a command such as `printf 'first window\n'` in Foot and check the output.
2. Press Super+Return. Two terminal windows should be visible, with the newer one in front.
3. Click the exposed edge of the first terminal and type in it. Press Super+Tab and check that the other terminal takes input.
4. Press Super+Q. The focused terminal should close and the remaining terminal should take focus.
5. Optionally launch `weston-eventdemo` from Foot and right-click its title bar to exercise an XDG popup. Click outside the popup to dismiss it.
6. Resize the parent window and check that the nested session continues drawing. Exit with Super+Shift+Escape or Ctrl+C in the host terminal and check that the nested socket disappears.

The `wayland-utils` package supplies `wayland-info`. You can use it from a separate host terminal with the socket name printed by opossumWM.

```sh
WAYLAND_DISPLAY=wayland-N wayland-info
```

## Automated Arch smoke test

The test runs a separate Weston parent under Xvfb. opossumWM and its clients communicate over Wayland. Install the optional test tools on Arch and pass the built binary to the script.

```sh
sudo pacman -Syu --needed weston xorg-server-xvfb xorg-xauth xorg-xwd xdotool python ttf-dejavu wayland-utils wl-clipboard
xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  timeout 45 ./tests/nested-smoke.sh ./build/opossumwm
```

Passed on Arch Linux x86_64 with wlroots 0.20.2 and Pixman. The test reads rendered pixels from two Foot clients, exercises keyboard and pointer focus, opens and dismisses a Weston XDG popup, checks clipboard transfer, and verifies socket cleanup on exit, SIGTERM, and parent disconnect. The same checks passed with AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection was disabled for that run.

## Direct session

After the nested smoke test, switch to a free VT and log in as a regular user. Start the direct session from your source directory with `dbus-run-session`.

```sh
dbus-run-session -- ./build/opossumwm --tty --startup foot
```

This mode needs access to the active session and DRM devices. On Arch, a normal logind session supplies seat access. Exit with Super+Shift+Escape. If input or rendering fails, switch back to another VT and terminate opossumWM from there. Direct DRM and GPU rendering require verification on a physical system.
