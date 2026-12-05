# Configuration

opossumWM reads `$XDG_CONFIG_HOME/opossumwm/config.toml`, or `~/.config/opossumwm/config.toml` when `XDG_CONFIG_HOME` is unset. The first launch creates a commented example at that path if it is missing. You can also start a session with `opossumwm --nested --config /path/to/config.toml`.

```sh
opossumwm --check-config
opossumwm --check-config --config /path/to/config.toml
```

Validation exits without opening a display or running commands. It reports the file, line, and setting when possible. An absent default file uses the built-in defaults. An explicitly selected file must exist.

Save your edits to reload automatically (enabled by default). **Super+Shift+R** also reloads manually. You can also send `kill -HUP PID` to the opossumWM process from the host. If validation fails, the session keeps its previous settings and reports the error in the terminal that started it. A successful reload settles in-flight animations, then applies the new settings. Effect options supplied on the command line take precedence on startup and reload.

## Splitting files

Place `include` at the top of the main file. Relative paths are resolved from that file's directory. Each fragment uses the same TOML format and can contain any supported section except `include`. Later fragments take precedence, followed by the main file. Window rule arrays are read in order across the files.

```toml
include = ["theme.toml", "keys.toml", "animations.toml", "rules.toml"]

[general]
layout = "dwindle"
gaps_inner = 6
gaps_outer = 10
gaps_single = 4
focus = "pointer"
master_count = 1
client_titlebars = false

[workspaces]
"2" = "master"
"3" = "monocle"
```

Gaps are in logical pixels, from 0 to 256. By default, moving the pointer onto a window gives it keyboard focus. Set `focus = "click"` to use click-to-focus. The keyboard focus shortcuts work in either mode. Set `client_titlebars = true` to request app-drawn title bars from Wayland clients that support xdg-decoration. The default hides title bars for those clients. Custom headers and clients without xdg-decoration control their own appearance. The configured layout is the initial layout for that workspace number on every monitor. A changed default applies to that number on every monitor on reload. Super+Space changes the layout of the selected monitor's active workspace. That choice survives reload while its configured default stays the same.

`master_count` sets the starting count for every workspace, from 0 to 32. In master-stack, **Super+I** adds a master tile and **Super+O** removes one on the selected monitor's active workspace. With a count of zero, the stack fills the width. When all tiles fit in the master column, that column fills the width. The shortcut changes survive reload while the configured default stays the same.

Use `gaps_single` to set the outer gap when a workspace has one tiled window. Omitting it uses `gaps_outer`. Managed floating and maximized windows use `gaps_outer`.

## Colors and effects

```toml
[theme]
preset = "dark"
background = "#1E1E2E"
accent = "#89B4FA"

[decoration]
border_size = 2
gradient = "horizontal"
active_border_end = "#CC87F7"
inactive_border_end = "#5E4778"
rounding = 10
inactive_border = "#45475A"
active_opacity = 1.0
inactive_opacity = 0.95
shadows = true
shadow_size = 14
shadow_softness = 1.0
shadow_color = [0.0, 0.0, 0.0, 0.5]
```

Colors accept `#RRGGBB`, `#RRGGBBAA`, and `[red, green, blue, alpha]` with channels from 0 to 1. The accent supplies the active border color. Set `decoration.active_border` to override it. To switch presets, choose `dark`, `light`, `low-effects`, `visual-effects`, `vibrant`, or `graphite` and reload. `graphite` uses warm gradient outlines, fully opaque windows, and short fades and layout transitions. `vibrant` enables cyan-to-violet focused outlines, pop opening and closing, and zoom for the scratchpad. Explicit settings override presets. `low-effects` disables decorations, shadows, and animations and uses full window opacity. `visual-effects` enables blur on SceneFX.

Windows are opaque by default. Set `inactive_opacity` below 1 if you want to dim unfocused windows.

Use `theme.background_enabled` for the background, `decoration.enabled` for borders and rounding, and `decoration.shadows` for floating-window shadows. Set `border_size` from 0 to 20. The default is two pixels. Set it to zero to hide window outlines. Choose `none`, `horizontal`, or `vertical` for `gradient`. Gradients blend from the border color to its corresponding `_end` color left to right or top to bottom. Gradients use square outlines in both builds. SceneFX supports rounded solid outlines. Set `rounding` and `shadow_size` from 0 to 64. `shadow_softness` ranges from 0.25 to 2.0. Rounding requires `opossumwm-fx`.

```toml
[blur]
enabled = true
radius = 6
passes = 2
strength = 0.85
noise = 0.0
brightness = 1.0
saturation = 1.0
```

Blur applies behind floating windows on SceneFX. Radius ranges from 1 to 30, passes from 1 to 4, strength and noise from 0 to 1, and brightness and saturation from 0 to 2. The standard renderer accepts the same file and skips GPU blur. Applications retain their own theme settings.

## Animations

The shipped config lists `[animations.window_open]`, `[animations.window_close]`, and `[animations.workspace]` explicitly, with separate styles, durations, and easing controls. Change those existing sections directly. The optional `[animations.window]` shorthand remains supported for shared opening and closing defaults.

By default, windows zoom in over 200 ms and shrink/fade out over 160 ms. Workspace switching uses its own 320 ms full-monitor push with smooth acceleration/deceleration. Workspace movement stays within the output bounds on multi-monitor layouts.

```toml
[animations.window]
style = "zoom"
duration_ms = 220
easing = "ease-out"

[animations.workspace]
style = "workspace-sweep"
direction = "auto"
distance = 160
duration_ms = 320
easing = "ease-in-out"
initial_opacity = 0.0
```

| Setting | Values |
| --- | --- |
| `duration_ms` | Integer from 0 to 2000. Focus defaults to half the common duration. |
| `easing` | `ease-in`, `ease-out`, `ease-in-out`, `linear`, `spring`, `bounce`. `ease_out_cubic` is an alias for `ease-out`. |
| `speed` | 0.25 to 4. A speed of 2 halves the duration. |
| `stiffness`, `damping` | Spring curve parameters. Stiffness ranges from 1 to 900 and damping from 1 to 30. |
| `enabled` | `true` or `false`. Global `false` disables all events. |

Use `window` for shared opening and closing settings. A `window_open` or `window_close` table overrides individual fields for that event. Window effects support `slide`, `fade`, `zoom`, `pop`, `scale`, `slide-fade`, `slide-zoom`, and `expand`. Workspace effects have their own names: `workspace-push`, `workspace-cover`, `workspace-sweep`, `workspace-lift`, `workspace-crossfade`, and `workspace-focus`. Other event tables are `window_move`, `window_resize`, `fullscreen`, `maximize`, `floating`, `focus`, and `scratchpad`. For slides, choose a `direction` of `auto`, `up`, `down`, `left`, or `right`. The string shorthand such as `window_close = "fade"` sets only the style. Shift/Ctrl plus arrows can animate move and resize. For a slide, set `distance` from 0 to 512 logical pixels in the event table. Zero chooses the event’s default distance. Pointer drags follow the pointer directly. Rofi fades in using the window-open timing and uses the window-close effect on dismissal by default. Give it separate settings with `launcher_open` and `launcher_close`. The opening effect supports `slide` and `fade`. The closing effect also supports `zoom`, `pop`, and `scale`. Set a duration of zero to skip an effect.

```toml
[animations.launcher_open]
style = "slide"
direction = "down"
duration_ms = 180

[animations.launcher_close]
style = "fade"
duration_ms = 120
```

Window opening, closing, and the scratchpad also accept `zoom`, `pop`, and `scale`. Zoom fades in while growing from 92% of the final size. Pop grows from 88% and overshoots before settling with the default easing. Scale starts at 82% size and fades while growing. Zoom and pop shrink and fade out when closing. Scale shrinks and fades. They scale around the center and work with the standard renderer.

```toml
[animations]
window_open = "pop"
window_close = "zoom"
scratchpad = "scale"
```

## Keyboard and mouse

```toml
[keys]
"Super+Return" = "exec:kitty"
"Super+D" = "launcher"
"Super+Shift+Q" = "close"
"Super+Q" = "none"
"Super+Ctrl+2" = "workspace:2"

[mouse]
"Alt+left" = "drag"
"Super+left" = "none"
```

Use `Super`, `Shift`, `Ctrl`, and `Alt` with XKB key names such as `Return`, `space`, or `Left`. Mouse buttons are `left`, `right`, `middle`, `back`, and `forward`. Unspecified shortcuts retain their defaults. `none` removes an inherited shortcut. `exec:COMMAND` runs through `/bin/sh` on the compositor's Wayland display. The `launcher` action starts Rofi with its own configuration. Use an `exec:` binding to change the launcher command.


Other actions are `terminal`, `focus-next`, `close`, `cycle-layout`, `toggle-floating`, `fullscreen`, `maximize`, `scratchpad`, `store-scratchpad`, `keyboard-next`, `quit`, and `reload`. Use `workspace:1` through `workspace:9` to switch workspaces on the monitor under the pointer, or on the monitor selected with `focus-monitor-prev` or `focus-monitor-next` until the next pointer movement or click. Use `send:1` through `send:9` to move the focused window to a workspace on its current monitor. `promote-to-master` places the focused tile first in dwindle or master-stack. `master-count-increase` and `master-count-decrease` change the master count. Use `focus:left`, `move:left`, or `resize:left` with any of the four directions. `drag` moves floating windows and detaches tiles at 70% of their tiled size on the first drag, subject to client size hints. On release, a dragged tile rejoins the layout near the pointer. An already-floating window stays floating. A drop goes to the active workspace of the monitor under the pointer. Use a `workspace:1` through `workspace:9` key binding during a move to carry the window to that workspace. `drag-resize` adjusts the main split from inside either tile or from the divider in dwindle or master-stack. It also resizes floating windows. The default binding is Super+right-drag.

Use XKB layout names separated by commas and press **Super+Shift+Space** to cycle. Keys without a shortcut in the current layout can still use the first layout's shortcuts. The optional `variant` and `options` strings use XKB names. `repeat_rate` is repeats per second from 0 to 100, where 0 disables repeat. `repeat_delay` is the delay in milliseconds from 0 to 5000.

```toml
[keyboard]
layout = "us,pl"
repeat_rate = 25
repeat_delay = 600

[touchpad]
tap_to_click = true
natural_scroll = true
```

Keyboard and supported libinput touchpad settings apply on reload. Leave touchpad settings unset to use the device defaults. In a nested session, the parent desktop controls the physical touchpad.

## Application rules

```toml
[[rules]]
app_id = "kitty"
output = "DP-2"
border = false
allow_fullscreen = false
floating = true
workspace = 2
width = 720
height = 480
x = 40
y = 60
opacity = 0.94
```

Match an XDG app ID or an XWayland window class with `app_id`. Match a title with `title`. Matches are case-sensitive and accept shell patterns such as `proof.*`. If you set both, both must match. Later matching rules override individual fields. Set `output` to an exact monitor name from `wayland-info`. A window opens on that monitor's active workspace unless you also set `workspace` to a specific number. If the output is unavailable, the window uses its usual monitor. Width, height, `x`, and `y` apply to floating windows. Size or position fields imply floating unless a matching rule gives an explicit `floating` setting. Positions are relative to the output's origin and are clamped to the visible area. Placement applies as windows map. Reloading reapplies opacity, `border`, and `titlebar` to existing windows. Set `border = false` to keep an app borderless when borders are enabled. Set `titlebar = true` to request an app-drawn title bar for a compatible Wayland app.

`allow_fullscreen = false` declines fullscreen requests from a matching app, including when it opens. The Steam client defaults to declining app-requested fullscreen. Set `allow_fullscreen = true` in a matching Steam rule to opt in. Dialogs open floating above regular windows and decline app-requested fullscreen and maximize. Use `dialog = true` in a matching rule for an app that labels its pop-up as a regular window. Super+F still lets you switch the focused window into fullscreen. Maximized windows use the work area inside `gaps_outer`.

## Outputs

```toml
[outputs."DP-1"]
mode = "1920x1080@60"
scale = 1.0
x = 0
y = 0

[outputs."HDMI-A-1"]
mode = "preferred"
rotation = 90
scale = 1.0
x = 1920
y = 0
```

Run `opossumwm --list-outputs` inside your session for connector names, advertised modes, current refresh rates, positions, scales, and copyable TOML. This is a read-only command. `--outputs N` still creates N nested output windows. Position, scale and rotation apply on reload with Super+Shift+R. Set `rotation` to 0, 90, 180 or 270 degrees. Coordinates are logical pixels after scaling and rotation. Use `mode = "preferred"`, a size such as `"2560x1440"`, or a size and refresh rate such as `"2560x1440@144"`. Whole-Hz requests match the closest advertised rate within half a hertz. A fractional rate such as `"1920x1080@59.94"` matches that rate in millihertz. With no position set, opossumWM places the output automatically. The existing `width`, `height`, and optional `refresh_mhz` fields also work. With no refresh specified, the compositor chooses the fastest available mode at that size. Physical mode changes apply on reload if the backend accepts them. An unavailable mode uses the preferred mode at startup and preserves the current mode during reload. Removing the configured scale returns it to 1. For nested outputs, configure the initial window size at startup and let the parent compositor handle later resizes and refresh timing.

### Fullscreen cursor confinement

The focused fullscreen window keeps the pointer on its monitor. Hold **Super** while moving the mouse to cross to another monitor, or set `fullscreen_confine = false` under `[general]` to disable the compositor’s fullscreen confinement. Games can still request pointer lock through the Wayland pointer-constraints protocol. Fullscreen buffers that stay smaller than the output are scaled to fit, preserving aspect ratio.

## Replace an older config

The package ships the concise example at `/usr/share/opossumwm/config.toml`. To use it in an existing installation, back up your current file before copying it.

```sh
cp ~/.config/opossumwm/config.toml ~/.config/opossumwm/config.toml.backup
cp /usr/share/opossumwm/config.toml ~/.config/opossumwm/config.toml
opossumwm --check-config
```

Press Super+Shift+R after validation. Copy any monitor, keyboard, or app rules you want to keep from the backup.

## Additional animation controls

`slide` moves without fading. `slide-fade` combines movement and opacity. `slide-zoom` also grows from 92% size. `expand` fades from 110% down to normal size when opening and expands on closing. These effects use the existing frame scheduler and bounded close snapshots. They add no background timer or renderer dependency.

Set `easing` to a curve name or four cubic Bézier control coordinates. The x coordinates must be between 0 and 1. The y coordinates can range from -2 to 3 for deliberate overshoot. The final frame always settles at the exact target.

```toml
[animations.window]
style = "slide-zoom"
easing = [0.16, 1.0, 0.3, 1.0]
duration_ms = 260

[animations.workspace]
style = "slide-fade"
direction = "left"
distance = 140
easing = [0.22, 1.0, 0.36, 1.0]
duration_ms = 300

[animations.dialog_open]
style = "pop"
duration_ms = 190

[animations.dialog_close]
style = "fade"
duration_ms = 140
```

Dialogs inherit normal window effects unless their event is configured. Animation rules use the same app ID and title glob matching as placement rules. A matching rule overrides only the events it names. For the same event, the last matching rule wins and unspecified fields inherit the global configuration. Shared `window` overrides affect opening and closing, including dialogs unless a dialog event is explicit. Workspace transitions always use the global workspace settings. Global event disabling and command-line overrides take precedence.

```toml
[[rules]]
app_id = "foot"
[rules.animations]
window_open = { style = "slide-zoom", duration_ms = 240 }
window_close = { style = "fade", duration_ms = 160 }

[[rules]]
app_id = "my.game"
[rules.animations]
enabled = false
```

## Mouse acceleration

```toml
[pointer]
accel_profile = "flat"
accel_speed = 0.0
```

Profiles are `default`, `flat`, and `adaptive`. Speed ranges from -1 to 1. Unspecified settings use the device driver's defaults, including after a config entry is removed and reloaded. These settings apply to supported libinput mice. Touchpads keep their separate settings. Relative-pointer clients receive both accelerated and raw deltas, so games can choose raw input independently. Pointer lock freezes the compositor cursor while preserving relative motion. Confinement updates and unlock cursor hints respect surface scaling. Hold Super to leave capture. Physical GPU performance, mixed-refresh timing, and FPS game behavior still need testing on real hardware.

## Desktop applications

Choose desktop components in the same `config.toml` as your window manager settings:

```toml
[desktop]
terminal = "kitty"
launcher = "fuzzel"
bar = "waybar"
notifications = "swaync"
startup = "swaybg -i ~/Pictures/wallpaper.png"
```

Commands support arguments and shell quoting. Use an empty string to disable a component. Omit `bar` to keep the default Waybar startup with its workspace configuration. Omitted settings retain the default apps. Install replacement applications before selecting them.

Super+Enter, Super+D, and the command-line terminal and launcher helpers use these choices. Reload with Super+Shift+R for terminal and launcher changes. Log out and back in for bar, notification daemon, and startup changes. Each startup command runs once per desktop session. An existing executable custom autostart script still takes precedence over the standard bar and notification startup.

## More appearance and input controls

```toml
[general]
gaps_inner_x = 5
gaps_inner_y = 8
gaps_outer_x = 15
gaps_outer_y = 12
cursor_theme = "Bibata-Modern-Ice"
cursor_size = 24
new_is_master = false

[keyboard]
numlock = true

[decoration]
shadow_size = 14
shadow_softness = 1.0
shadow_offset_x = 0
shadow_offset_y = 4
shadow_only_floating = true

[animations.window_open]
zoom_ratio = 0.6
initial_opacity = 0.3
easing = [0.22, 1.0, 0.36, 1.0]
opacity_easing = [0.16, 1.0, 0.3, 1.0]

[animations.window_close]
zoom_ratio = 0.8
end_opacity = 0.0
opacity_easing = "linear"
```

Axis gaps override the corresponding shared inner or outer gap. A configured `gaps_single` overrides both outer axes for a single tile. Cursor sizes range from 8 to 128. The cursor theme must be installed. Cursor and gap settings reload with Super+Shift+R; already running apps may keep their own cursor appearance.

`new_is_master = true` inserts new windows at the first tile; `false` appends them, preserving the existing tile order. This affects new windows and does not reorder existing ones. Num Lock applies when a keyboard is added and when the setting changes on reload.

`zoom_ratio` ranges from 0.05 to 1.5 and overrides the scale for zoom, pop, scale, slide-zoom, and expand. Opening `initial_opacity` and closing `end_opacity` range from 0 to 1. The slide style keeps its opacity; scale now fades to avoid abrupt disappearance. `easing` controls geometry; `opacity_easing` controls fading independently and accepts the same named or Bézier curves. Both share the event duration. Omit `opacity_easing` to use the movement curve. These options also work in per-app animation rules.

## Keyboard volume controls

The standard keyboard volume keys and wheels that emit XF86 audio keys work without Super. Volume changes in 5% steps with a 100% maximum. Mute toggles the default output. PipeWire and WirePlumber must be running. Customize the actions in the existing keys section:

```toml
[keys]
"XF86AudioRaiseVolume" = "exec:wpctl set-volume -l 1.0 @DEFAULT_AUDIO_SINK@ 5%+"
"XF86AudioLowerVolume" = "exec:wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-"
"XF86AudioMute" = "exec:wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"
```

A wheel exposing a vendor-specific USB event instead of standard volume keys needs device-specific mapping. The compositor cannot change hardware DPI through these bindings.

## Animation and dialog fixes in 0.7.0-28

`ease-in-out` uses a smooth quintic curve with zero velocity at both ends. Spring motion now settles continuously at the configured deadline. Automatic spring/pop/bounce opacity follows a monotonic ease-out curve; explicit `opacity_easing` still overrides it. The shipped defaults use a 200 ms subtle zoom for opening, a 160 ms closing fade, and a 240 ms workspace crossfade. Existing user settings remain authoritative; copy these values into existing sections if you want the new defaults.

Normal GTK windows remain tiled even if the toolkit creates an xdg-dialog object. Only modal state, a transient parent, an explicit rule, or a recognized authentication-agent role makes them dialogs. Steam fixed-size updater windows and known update titles float. Authentication prompts remain visible above fullscreen clients. File managers are not floated by app name.

Pointer constraints require keyboard focus on the same root surface, and relative motion stops reaching a game when keyboard focus leaves it. Holding Super releases capture before processing further relative motion.

### Automatic reload on save

`[general] reload_on_save = true` (the default) applies saved configuration changes without logging out or rebooting. This includes workspace and window animation styles, durations, curves, colors, gaps, and input settings. Files listed in `include` are watched too, including editor saves that replace a file by renaming it. Changes are combined over a short 150 ms delay. Invalid configurations keep the previous working settings and report an error in the compositor log. There is no polling or periodic reload timer while idle.

Set `reload_on_save = false` to reload only with **Super+Shift+R** or SIGHUP. Saving `true` while automatic reload is disabled requires one manual reload to enable it. Desktop startup programs still require restarting the corresponding program or session; changing an animation does not. Command-line animation overrides continue to take precedence over the file.

## Workspace transitions in 0.7.0-30

Workspace transitions are separate from window opening/closing. Global animation duration, easing, speed, zoom and opacity defaults no longer leak into workspace settings. Global `enabled = false` still disables everything. Use `[animations.workspace]` to set its own `duration_ms`, `easing`, `speed`, `initial_opacity`, and `end_opacity`.

| Workspace style | Behavior |
| --- | --- |
| `workspace-sweep` | Incoming workspace slides from the next/previous workspace direction and fades in while the outgoing workspace slides away and fades out. Default distance: 160 logical pixels. |
| `workspace-lift` | The same directional change along the vertical axis. `auto` moves up/down according to workspace number. |
| `workspace-crossfade` | Changes between workspace contents without moving or resizing windows. |
| `workspace-focus` | Scales the layout around the monitor center while fading, preserving the relationship between tiles. Default starting/ending scale: 92%. |

`direction` overrides the automatic direction for sweep/lift; `distance` controls travel. Workspace snapshots are clipped to their monitor, so all tiles can share the same travel distance without entering another output. Focus transitions cap `zoom_ratio` at 1 to avoid growing beyond the monitor. These effects use the existing bounded snapshot budget, with no background animation loop once the transition ends.

Older workspace style names are accepted for compatibility: `slide`, `slide-fade`, and `slide-zoom` map to sweep; `fade` maps to crossfade; `zoom`, `pop`, and `scale` map to focus. New workspace names cannot be used as window effects. Existing user configurations remain authoritative: change the existing `[animations.workspace]` section to try the new defaults, rather than adding a duplicate section.

Window pop now begins at 88% rather than 69%; scale starts at 82% rather than 50%; expand starts at 106% rather than 110%. Scale also fades, avoiding a sudden cut at the end. Default closing uses a 160 ms zoom with `ease-in`, accelerating away instead of slowing down before disappearing. Opening and closing remain independently configurable. Saving applies changes automatically when `general.reload_on_save` is enabled.

## Desktop-style workspace motion in 0.7.0-31

The new default `workspace-push` moves one desktop out while the next enters from the opposite edge. Both remain opaque: this avoids the overlapping translucent windows visible in older workspace effects. `workspace-cover` keeps the outgoing desktop stationary while the next slides over it. When switching to an empty workspace, cover slides the old contents away instead.

```toml
[animations.workspace]
enabled = true
style = "workspace-push"       # Or workspace-cover
duration_ms = 320
easing = "ease-in-out"
direction = "auto"            # Also up, down, left, right
```

Push and cover always travel the monitor's full width (or height for vertical directions). `distance`, opacity settings, and `zoom_ratio` do not affect them. Use `duration_ms`, `speed`, `easing`, and `direction` to customize their motion. The existing sweep, lift, crossfade, and focus options remain available.

Workspace transitions now use one shared clock, settled layout geometry, and monitor-clipped snapshots for both outgoing and incoming contents. Borders move with the windows. This prevents individual tiles from using different edge-limited offsets, prevents movement into a neighboring monitor, and avoids window-open animations during a workspace switch. The panel and wallpaper stay stationary.

Snapshots are temporary and bounded by the existing resource limits. If a buffer is not ready or a snapshot cannot fit the budget, the switch falls back to the settled workspace rather than leaving a blank or partial animation. Dragging a window between workspaces switches directly so the dragged window continues to follow the pointer. Rapid workspace changes and config reloads release the old transition and restore live windows. No animation frames are scheduled once the transition ends.

Your existing config is preserved. To try the new default, edit the existing workspace section instead of adding a duplicate. Save to reload on versions supporting `general.reload_on_save`, or press Super+Shift+R. After updating the executable, restart the session once.

## Monitor reload fixes in 0.7.0-34

Omitting `mode` now preserves the current resolution and refresh rate during reload. This differs from `mode = "preferred"`, which explicitly selects the monitor's preferred mode (often 60 Hz even on a high-refresh display). A bare `mode =` line is invalid TOML and rejects the whole reload.

For an explicit high-refresh request, use the actual connector name:

```toml
[outputs."DP-2"]
mode = "1920x1080@165.003"
scale = 1.0
x = 0
y = 0
```

Only advertised hardware modes are selected. Mode, scale, and rotation reloads now render a buffer for the requested state, test it with the backend, then commit the state and buffer together. Rendering, test, or commit rejection keeps the existing output state and logs the failure stage and requested/current rates. Repaint is scheduled afterward, including after rejected changes and backend resize requests. A successful backend commit does not guarantee that a physical display accepts a signal; physical NVIDIA/multi-monitor verification is still required.

Mode parsing and selection tests cover exact 165.003 Hz, rounded 165 Hz, preserving an active high-refresh mode when `mode` is absent, explicit preferred-mode selection, and rejected render/test/commit paths. Mock transaction checks cannot substitute for physical DRM testing.

### Multi-color borders

`[decoration] active_border_colors` accepts **2 to 8** hex colors, for example:

```toml
[decoration]
gradient = "horizontal" # or "vertical"
active_border_colors = ["#80ADF7", "#77D4C1", "#C88FFF", "#F3A6B4"]
```

For moving colors and a soft brightness pulse, add:

```toml
gradient_animate = true
gradient_cycle_ms = 3000
gradient_pulse = 0.12
```

`gradient_animate` defaults to `false`; `gradient = "horizontal"` or `"vertical"` and a visible `border_size` are required. The animation cycles the focused border through the color list, wrapping smoothly from the last color to the first. `gradient_cycle_ms` controls speed (500–30000 ms while animation is enabled; ignored when disabled), and `gradient_pulse` controls brightness variation (0–0.5). Set pulse to `0` for flowing colors without pulsing. Only the focused border animates, at up to 30 updates per second. Unfocused borders remain static. Settings reload with **Super+Shift+R**.

The colors are evenly spaced across the focused border. Without this setting, the existing `active_border` to `active_border_end` gradient works as before. Unfocused borders still use `inactive_border` and `inactive_border_end`. `gradient = "none"` draws a solid border and does not use color stops. Hex strings accept `#RRGGBB` or `#RRGGBBAA`. Changing the list reloads live when `general.reload_on_save` is enabled.

For wallpaper selection without changing configured colors, see the [wallpaper guide](wallpaper.md).
