# Desktop integration on Arch Linux

## Try the desktop in a window

The Arch package installs Foot, the default fonts, Waybar, Rofi, and Mako. From an existing Wayland session, run the packaged desktop in a window.

```sh
opossumwm --nested --desktop
```

For a local Meson build, run this from the repository root.

```sh
./build/opossumwm --nested --startup '
  waybar -c examples/desktop/waybar.jsonc &
  mako &
  swaybg -c "#183728" &
  foot
'
```

Inside opossumWM, click a workspace in the bar or press **Super+1–9**. Press **Super+D** to open Rofi. In a Foot window, run `notify-send 'opossumWM' 'Hello from Mako'` and `grim ~/opossumwm.png`. Run `grim -g "$(slurp)" ~/opossumwm-region.png` to select an area before capturing it. You can also press **Super+Return** for a second terminal and type `firefox` if Firefox is installed.

Install `libnotify`, `grim`, and `slurp` for the notification and screenshot commands above.

The example Waybar config uses `ext/workspaces` with `all-outputs` set to `false`. Each bar shows the nine workspaces for its monitor. Clicking a workspace on one monitor leaves the workspace selection on other monitors alone. Each monitor reserves its own panel space. Tiled and maximized windows respect that space. Fullscreen windows cover the bar while overlay surfaces can still appear above fullscreen.

## Start a direct session

The package installs an **opossumWM** entry in login managers that read `/usr/share/wayland-sessions`. From an active Arch Linux virtual terminal, run `opossumwm` as your regular user. Use `opossumwm-session` to request the same direct desktop session explicitly.

```sh
opossumwm-session
```

Direct desktop startup exports the compositor's display details for D-Bus activation and opens Waybar, Mako, and Foot. XWayland starts on demand when installed. Desktop apps load their own styles and user settings. Waybar uses the bundled workspace panel configuration when you have no Waybar configuration. An executable `~/.config/opossumwm/autostart` replaces the default desktop commands in a direct session. Use the same path under `$XDG_CONFIG_HOME` if you set it.

### Drive mounting and authentication

Direct desktop sessions start a PolicyKit authentication agent before running desktop apps. Dolphin uses it to request authentication when UDisks needs permission to mount a drive. Install `udisks2` if your file manager needs drive mounting support and the package is missing. Start a fresh opossumWM login after upgrading.

For a custom desktop session, set `OPOSSUMWM_POLKIT_AGENT` before launching opossumWM to use another executable. Set it to `none` if your own session startup already runs an agent. Nested sessions leave authentication to the host desktop.


**Super+Shift+Escape** exits the compositor. If a terminal or launcher fails to open, run `opossumwm --doctor` from the console. Use `WLR_RENDERER=pixman opossumwm` if the default renderer fails to initialize.

## Clipboard

Use your application’s copy and paste shortcuts. Foot uses **Ctrl+Shift+C** and **Ctrl+Shift+V** for clipboard text. Desktop sessions start `wl-clip-persist` for the regular and primary selections, so copied content remains available after its source app closes. It retains the current selection, without saving history to disk. A 16 MiB limit bounds retained selection data, so larger copies remain source-dependent. Set `OPOSSUMWM_CLIPBOARD_PERSIST=0` before starting the session to disable persistence. Custom sessions without `--desktop` can start `wl-clip-persist --clipboard both --selection-size-limit 16777216` themselves. Text selection and middle-click paste use a separate primary selection supported by compatible Wayland and XWayland apps.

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
sudo pacman -S --needed pipewire wireplumber xdg-desktop-portal xdg-desktop-portal-gtk
```

Install **xdg-desktop-portal-wlr 0.9.0 or later**. The 0.8.4 Arch package can disconnect during monitor capture and supports monitor sharing only. If your Arch repositories still offer 0.8.4, build the upstream 0.9.0 release using the recipe in this checkout.

```sh
cd packaging/portal-wlr
makepkg -si
```

Open a fresh opossumWM session from your login manager or with `opossumwm-session`. Direct startup updates the Wayland environment and restarts already running screen-sharing portals. The package routes ScreenCast and Screenshot to the wlr backend and uses Rofi for monitor and window selection. In your app, open the screen-sharing dialog and choose a source. Apps control which source types they request.

In OBS Studio, add **Screen Capture (PipeWire)** for a monitor or **Window Capture (PipeWire)** for a single window. The **Video Capture Device** source lists cameras and capture cards. In Vesktop, join a call and use **Share Your Screen** to open the desktop chooser.

If the chooser is missing after switching from another desktop, run these commands from a terminal inside the direct opossumWM session, then reopen the app.

```sh
systemctl --user start pipewire.socket wireplumber.service
dbus-update-activation-environment --systemd WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE
systemctl --user restart xdg-desktop-portal-wlr.service xdg-desktop-portal.service
```

Run `opossumwm --doctor` to check the PipeWire socket, installed portal version, and the ScreenCast sources available to apps. If it reports no sources, inspect the services with `journalctl --user -b -u xdg-desktop-portal -u xdg-desktop-portal-wlr --no-pager -n 60`. In OBS, reopen the application after fixing the portal so it picks up the updated list of source types.

If you already have a custom wlr portal chooser set to `none` or to a monitor-only Slurp command, use a menu chooser. Add these values under `[screencast]` in `${XDG_CONFIG_HOME:-~/.config}/xdg-desktop-portal-wlr/opossumwm`. If the wlr portal is already running, restart it from within opossumWM with `systemctl --user restart xdg-desktop-portal-wlr.service xdg-desktop-portal.service`.

```ini
[screencast]
chooser_type=dmenu
chooser_cmd=rofi -dmenu -p 'Share'
```

Window sharing captures the selected window's contents and subsurfaces, including when another window covers it or it moves to another workspace. Other windows, separate popup surfaces, panels, and the pointer stay out of the capture. Closing the window or locking the session ends its stream.

For portal testing in a nested session, use an isolated D-Bus session so the parent's launcher and portal instances keep their own display environment. See [testing](testing.md).

## Dragging files between apps

Drag files with the left mouse button from a file manager onto a compatible upload area in another app. Do not hold Super, which is reserved for moving windows. The compositor validates the initiating pointer press, routes the file offer to the drop target, and displays the drag icon. The receiving app controls accepted file types and upload limits.

The regression test transfers a ZIP archive between two separate native Wayland GTK processes and verifies the receiving process can read its contents. Firefox, Discord/Vesktop, and XWayland combinations still need end-to-end checking on the user's desktop.

### Capture pacing and startup

Direct desktop startup now starts/restarts the wlr backend before the portal frontend, after importing the current session environment. The packaged wlr configuration caps full-monitor capture at 60 FPS to avoid capturing at a high-refresh monitor's unrestricted rate. Individual-window capture uses a 30 FPS cadence measured from render start, rather than adding a full 33 ms delay after every request. Pending requests stay coalesced rather than queueing old frames.

These changes do not verify NVIDIA encoder or network latency. If Vesktop logs that Wayland is incompatible with Vulkan, test a fresh launch with `vesktop --disable-features=Vulkan` to distinguish application renderer settings from portal capture. Existing per-user portal configuration overrides the packaged file; check its `max_fps` when comparing results.

## Repairing or updating an Arch installation

Normal installation and updates use `makepkg -si` in `packaging/arch`. Update the checkout with `git pull --ff-only` first. The repair helper is optional: run `./install.sh` from the checkout root only when recovering a damaged installation or unowned file conflicts. Run it as your normal user. It requests sudo for dependency installation, backing up conflicting files, and pacman installation.

The installer never reuses old package archives or staging directories. It builds in a fresh temporary directory, runs the package tests, validates package metadata and ELF binaries, checks `--version`, and validates the bundled TOML before installation. It verifies the installed executable and pacman file integrity afterward. Failed builds retain their directory for diagnosis.

If old unowned opossumWM files conflict, it backs them up under `/var/backups/opossumwm/` before replacing only those exact package paths. It refuses to overwrite a file owned by a different package. It does not alter `~/.config/opossumwm` or delete your old checkout/build files. Debug packages are disabled by default; previously installed debug packages can remain but are not needed to run the compositor.

`makepkg -si` can reuse an existing archive, even when it is damaged. For manual builds, `makepkg -Cfsi` forces rebuilding, but does not repair unowned filesystem conflicts. Use the optional helper for that one-time recovery, then return to `makepkg -si`. Standard pacman checks file conflicts before running package install hooks, so a package hook cannot repair these pre-existing unowned files. Missing metadata, zero-length binaries, and unowned package files can follow an interrupted write, a filesystem/storage problem, or an earlier manual installation; the error alone does not establish which occurred.

The session launcher now reports empty, missing, or invalid compositor executables instead of silently returning to the TTY. If corruption returns after a verified install, check free disk space and filesystem/storage errors rather than repeatedly reinstalling.

## Wallpaper colors

Install the wallpaper tool with `sudo pacman -S --needed swaybg`. Pywal is an optional AUR package (`python-pywal`); without it, the wallpaper still changes and colors stay as they are. To change a wallpaper and, when Pywal is installed, opossumWM colors together, run this inside opossumWM:

```sh
opossumwm-wallpaper ~/Pictures/wallpaper.jpg
```

This runs Pywal without letting it start a second wallpaper program, applies the palette to opossumWM, and starts `swaybg` on the current Wayland display. Subsequent runs replace the `swaybg` process started by this command. If you already start `swaybg` in your session config, remove that startup command when you switch to this workflow. You can put `opossumwm-wallpaper ~/Pictures/wallpaper.jpg` in `[desktop] startup` to restore the image at login. To apply Pywal colors after changing an image with another tool, run `wal -i /path/to/image -n -q && opossumwm-pywal` as that tool's after-change command.

The palette helper also generates optional app color files at `~/.cache/opossumwm/colors-waybar.css`, `colors-rofi.rasi`, and `colors-kitty.conf`. These do not replace the apps' default appearance. To opt in, import the relevant file in your existing app config: `@import url("/home/YOU/.cache/opossumwm/colors-waybar.css");` in Waybar CSS, `@import "/home/YOU/.cache/opossumwm/colors-rofi.rasi"` in Rofi Rasi, or `include ~/.cache/opossumwm/colors-kitty.conf` in Kitty's config. Adjust the Waybar path to your actual home directory. Rofi uses new colors when opened again; restart Waybar after applying a new palette; Kitty uses them for new windows. These files supply colors, but existing app rules must reference them to change visible widgets.

Firefox has no standard Pywal color import. A Firefox theme extension or custom `userChrome.css` is required and may need a Firefox restart. No Firefox settings are modified by this command.

Walt currently requires Hyprland's `hyprctl` and `hyprpaper`, so its normal wallpaper switching and rotation do not work in an opossumWM session. Hyprpaper configurations that rely on `hyprctl hyprpaper` have the same limitation. Use the command above for opossumWM until those tools add a compositor-independent control path.

For automatic Pywal colors on Arch, install the AUR package with your AUR helper (`yay -S python-pywal`) or clone `https://aur.archlinux.org/python-pywal.git` and run `makepkg -si` in that directory. Confirm `command -v wal` prints a path. possumwall then runs Pywal when applying a wallpaper. The default border gradient picks three Pywal colors at different brightness levels so the result remains visible. It also updates the solid active border fallback and enables decorations. Existing nonzero border sizes are preserved. To choose another set, export `OPOSSUMWM_PYWAL_BORDER_COLORS=1,3,5,7` before starting possumwall; use 2 to 8 indices from 0 to 15. Without Pywal, wallpaper changes continue but colors do not; the command prints a notice.
