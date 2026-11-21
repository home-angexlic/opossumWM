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

Use `opossumwm-session --xwayland` for a direct session. The `DISPLAY` environment variable is set for programs started by that session. X11 application rules match the X11 window class in `app_id` and can also match a title. An XTerm smoke test verifies window mapping, typing, and closing. Kitty also launched and received keyboard input using native Wayland.

### Steam and Vesktop on Arch

Install Steam from Arch's `multilib` repository and start it from the launcher or a terminal in a session started with `--xwayland`. The Arch package installed in the test environment. Steam's 32-bit bootstrap could not run because that environment cannot execute 32-bit x86 binaries. The Steam client and games still need testing on a regular Arch installation.

Vesktop 1.7.0 opened its setup window and reached the Discord sign-in screen on native Wayland. Launch with `vesktop --ozone-platform=wayland` to select native Wayland explicitly. The nested test used software rendering, special sandbox flags, and a prefilled Vencord cache to work around test-environment restrictions. Signing in and sharing in an actual call still need testing.

## Screen sharing and portals

Install PipeWire, the desktop portals, and a chooser for sharing a full monitor or a single window.

```sh
sudo pacman -S --needed pipewire wireplumber xdg-desktop-portal xdg-desktop-portal-gtk fuzzel slurp
```

Install **xdg-desktop-portal-wlr 0.9.0 or later**. The 0.8.4 Arch package can disconnect during monitor capture and supports monitor sharing only. If your Arch repositories still offer 0.8.4, build the upstream 0.9.0 release using the recipe in this checkout.

```sh
cd packaging/portal-wlr
makepkg -si
```

Open a fresh opossumWM session from your login manager or with `opossumwm-session`. The packaged `opossumwm-portals.conf` routes ScreenCast and Screenshot to the wlr backend. In your app, open the screen-sharing dialog and choose a monitor or window. Apps control which source types they request.

If you already have a custom wlr portal chooser set to `none` or to a monitor-only Slurp command, use a menu chooser. Add these values under `[screencast]` in `${XDG_CONFIG_HOME:-~/.config}/xdg-desktop-portal-wlr/opossumwm`. If the wlr portal is already running, restart it from within opossumWM with `systemctl --user restart xdg-desktop-portal-wlr.service xdg-desktop-portal.service`.

```ini
[screencast]
chooser_type=dmenu
chooser_cmd=fuzzel --dmenu --prompt 'Share: '
```

Window sharing captures the selected window's contents and subsurfaces, including when another window covers it or it moves to another workspace. Other windows, separate popup surfaces, panels, and the pointer stay out of the capture. Closing the window or locking the session ends its stream.

For portal testing in a nested session, use an isolated D-Bus session so the parent's launcher and portal instances keep their own display environment. See [testing](testing.md).
