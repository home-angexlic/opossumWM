# Desktop integration on Arch Linux

## Try the desktop in a window

Install the desktop tools you want to use. Foot is the default terminal and Fuzzel is the default application launcher when available.

```sh
sudo pacman -S --needed foot waybar fuzzel mako swaybg grim slurp libnotify
```

After installing opossumWM with `makepkg -si`, open a terminal in an existing Wayland session and run the packaged example.

```sh
opossumwm --nested --startup /usr/share/opossumwm/desktop/autostart
```

For a local Meson build, run this from the repository root.

```sh
./build/opossumwm --nested --startup '
  waybar -c examples/desktop/waybar.jsonc -s examples/desktop/waybar.css &
  mako &
  swaybg -c "#183728" &
  foot
'
```

Inside opossumWM, click a workspace in the bar or press **Super+1–9**. Press **Super+D** to open Fuzzel. In a Foot window, run `notify-send 'opossumWM' 'Hello from Mako'` and `grim ~/opossumwm.png`. Run `grim -g "$(slurp)" ~/opossumwm-region.png` to select an area before capturing it. You can also press **Super+Return** for a second terminal and type `firefox` if Firefox is installed.

The example Waybar config uses `ext/workspaces`. A fixed group of nine workspaces spans all connected outputs. Each output reserves its own panel space. Tiled and maximized windows respect that space. Fullscreen windows cover the bar while overlay surfaces can still appear above fullscreen.

## Start a direct session

The package installs an **opossumWM** entry in login managers that read `/usr/share/wayland-sessions`. From an active Arch Linux virtual terminal, you can also run the session wrapper.

```sh
opossumwm-session
```

The wrapper exports the compositor's display details for D-Bus activation and runs your executable `opossumwm/autostart` inside `$XDG_CONFIG_HOME`, which defaults to `~/.config`. To use the packaged example if you do not have an autostart file, install it in your config directory.

```sh
config_dir="${XDG_CONFIG_HOME:-$HOME/.config}/opossumwm"
mkdir -p "$config_dir"
cp -n /usr/share/opossumwm/desktop/autostart "$config_dir/autostart"
chmod +x "$config_dir/autostart"
```

The sample starts Waybar, Mako, swaybg, and Foot. Edit the script to select your tools and arguments. **Super+Shift+Escape** exits the compositor. Physical DRM output and launching from a display manager still need hardware testing.

## Lock the screen

```sh
sudo pacman -S --needed swaylock swayidle
```

Launch `swaylock` from inside your session. To lock automatically after five minutes, add this to your autostart script.

```sh
swayidle -w timeout 300 'swaylock -f' &
```

You can also add a manual lock shortcut to `config.toml`.

```toml
[keys]
"Super+L" = "exec:swaylock"
```

Swaylock uses the account's PAM authentication. opossumWM drops application input and hides the desktop while locked. If the lock client disconnects without unlocking, the session stays locked and shows a blank screen. Restart the session from another virtual terminal if the locker fails.

## Enable XWayland

Install the optional X server and request it for sessions that need X11 applications. opossumWM starts the server on the first X client connection.

```sh
sudo pacman -S --needed xorg-xwayland xterm
opossumwm --nested --xwayland --startup xterm
```

Use `opossumwm-session --xwayland` for a direct session. The `DISPLAY` environment variable is set for programs started by that session. X11 application rules match the X11 window class in `app_id` and can also match a title. An XTerm smoke test verifies window mapping, typing, and closing. Kitty also launched and received keyboard input using native Wayland. Steam and Vesktop still need individual compatibility testing.

## Screen sharing and portals

Wayland apps and the compositor start without a portal. Install these packages for portal-based sharing of an output and general GTK desktop dialogs.

```sh
sudo pacman -S --needed pipewire wireplumber xdg-desktop-portal xdg-desktop-portal-wlr xdg-desktop-portal-gtk slurp
```

Use the normal PipeWire and WirePlumber user services on Arch. Start opossumWM through the session entry or `opossumwm-session` so D-Bus launches portal backends on the right Wayland socket. The packaged `opossumwm-portals.conf` selects the wlr backend for ScreenCast and Screenshot and GTK for other supported portals. An end-to-end Arch smoke check read four frames over PipeWire with the upstream 0.9.0 wlr backend in a nested Pixman session. The packaged 0.8.4 backend occasionally disconnected with an overlapping capture-frame request. Use version 0.9.0 or later for the nested screen-sharing check. Longer capture runs also exposed intermittent PipeWire buffer stalls with 0.9.0. Sustained sharing and individual-window sharing remain open checks.

For portal testing in a nested session, use an isolated D-Bus session so the parent's launcher and portal instances keep their own display environment. See [testing](testing.md).
