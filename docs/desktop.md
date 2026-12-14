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

The Arch package installs XWayland. Direct desktop sessions enable it automatically; request it explicitly for a nested session. The server starts on the first X client connection.

```sh
sudo pacman -S --needed xorg-xwayland xterm
opossumwm --nested --xwayland --startup xterm
```

The `DISPLAY` environment variable is set for programs started by a direct desktop session. X11 application rules match the X11 window class in `app_id` and can also match a title. An XTerm smoke test verifies window mapping, typing, and closing. Kitty also launched and received keyboard input using native Wayland.

### Steam and Vesktop on Arch

Install Steam from Arch's `multilib` repository and start it from the launcher or a terminal in an opossumWM desktop session. The Arch package installs XWayland and direct desktop sessions start it automatically. The Arch package installed in the test environment. Steam's 32-bit bootstrap could not run because that environment cannot execute 32-bit x86 binaries. The Steam client and games still need testing on a regular Arch installation.

Vesktop 1.7.0 opened its setup window and reached the Discord sign-in screen on native Wayland. Launch with `vesktop --ozone-platform=wayland` to select native Wayland explicitly. The nested test used software rendering, special sandbox flags, and a prefilled Vencord cache to work around test-environment restrictions. Signing in and sharing in an actual call still need testing.

## VPNs and NetworkManager

opossumWM does not manage VPN connections itself. It starts a PolicyKit agent for authentication and provides a Waybar system tray. When `nm-applet` is installed, the default desktop startup adds its NetworkManager icon to that tray. Set `OPOSSUMWM_DESKTOP_NETWORK_APPLET=` before starting the session to disable it, or set the variable to a different applet command. A custom `~/.config/opossumwm/autostart` replaces the default startup and must launch the applet itself.

For Proton VPN or another NetworkManager based VPN on Arch, install and start the system network service first:

```sh
sudo pacman -S --needed networkmanager network-manager-applet gnome-keyring libsecret
sudo systemctl enable --now NetworkManager
```

Install your chosen VPN client separately. NetworkManager and the VPN client provide the tunnel, DNS, and kill switch; opossumWM does not replace those components. The default direct startup starts GNOME Keyring's Secret Service component only if it is installed and no provider already owns the bus name. Set `OPOSSUMWM_SECRET_SERVICE=0` before login to disable that behavior. A custom opossumWM autostart replaces the default startup and must start the desired provider itself. Your login manager's PAM configuration controls automatic keyring unlock; opossumWM does not alter PAM or store VPN passwords. If authentication dialogs are missing, run `opossumwm --doctor` to check the PolicyKit agent.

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

## Wallpapers

Wallpapers and the optional possumwall picker are independent of compositor and application themes. See the [wallpaper guide](wallpaper.md) for installation, usage, troubleshooting, and cleanup instructions for older color-changing versions.
