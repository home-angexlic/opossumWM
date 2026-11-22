# Configuration

opossumWM reads `$XDG_CONFIG_HOME/opossumwm/config.toml`, or `~/.config/opossumwm/config.toml` when `XDG_CONFIG_HOME` is unset. The first launch creates a commented example at that path if it is missing. You can also start a session with `opossumwm --nested --config /path/to/config.toml`.

```sh
opossumwm --check-config
opossumwm --check-config --config /path/to/config.toml
```

Validation exits without opening a display or running commands. It reports the file, line, and setting when possible. An absent default file uses the built-in defaults. An explicitly selected file must exist.

Save your edits and press **Super+Shift+R** in opossumWM to reload. You can also send `kill -HUP PID` to the opossumWM process from the host. If validation fails, the session keeps its previous settings and reports the error in the terminal that started it. A successful reload settles in-flight animations, then applies the new settings. Effect options supplied on the command line take precedence on startup and reload.

## Splitting files

Place `include` at the top of the main file. Relative paths are resolved from that file's directory. Each fragment uses the same TOML format and can contain any supported section except `include`. Later fragments take precedence, followed by the main file. Window rule arrays are read in order across the files.

```toml
include = ["theme.toml", "keys.toml", "animations.toml", "rules.toml"]

[general]
layout = "dwindle"
gaps_inner = 6
gaps_outer = 10
focus = "click"

[workspaces]
"2" = "master"
"3" = "monocle"
```

Gaps are in logical pixels, from 0 to 256. Set `focus = "pointer"` to focus a window as you move the pointer onto it. The keyboard focus shortcuts work in either mode. A changed configured layout applies to that workspace on reload. A layout you selected with Super+Space is preserved when its configured default is unchanged.

## Colors and effects

```toml
[theme]
preset = "dark"
background = "#1E1E2E"
accent = "#89B4FA"

[decoration]
border_size = 2
rounding = 10
inactive_border = "#45475A"
active_opacity = 1.0
inactive_opacity = 0.95
shadows = true
shadow_size = 14
shadow_softness = 1.0
shadow_color = [0.0, 0.0, 0.0, 0.5]
```

Colors accept `#RRGGBB`, `#RRGGBBAA`, and `[red, green, blue, alpha]` with channels from 0 to 1. The accent supplies the active border color. Set `decoration.active_border` to override it. To switch presets, choose `dark`, `light`, `low-effects`, or `visual-effects` and reload. Explicit settings override presets. `low-effects` disables decorations, shadows, and animations and uses full window opacity. `visual-effects` enables blur on SceneFX.

Use `theme.background_enabled` for the background, `decoration.enabled` for borders and rounding, and `decoration.shadows` for floating-window shadows. Set `border_size` from 0 to 20 and `rounding` and `shadow_size` from 0 to 64. `shadow_softness` ranges from 0.25 to 2.0. Rounding requires `opossumwm-fx`.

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

```toml
[animations]
enabled = true
duration_ms = 180
easing = "ease-out"
window_close = "fade"

[animations.window_open]
style = "slide"
direction = "up"
duration_ms = 220
easing = "spring"
stiffness = 100
damping = 6

[animations.workspace]
style = "slide"
speed = 1.25

[animations.window_resize]
enabled = false
```

| Setting | Values |
| --- | --- |
| `duration_ms` | Integer from 0 to 2000. Focus defaults to half the common duration. |
| `easing` | `ease-out`, `linear`, `spring`, `bounce`. `ease_out_cubic` is an alias for `ease-out`. |
| `speed` | 0.25 to 4. A speed of 2 halves the duration. |
| `stiffness`, `damping` | Spring curve parameters. Stiffness ranges from 1 to 900 and damping from 1 to 30. |
| `enabled` | `true` or `false`. Global `false` disables all events. |

Event tables are `window_open`, `window_close`, `window_move`, `window_resize`, `workspace`, `fullscreen`, `maximize`, `floating`, `focus`, and `scratchpad`. Open, close, workspace, and scratchpad accept a `style` of `slide` or `fade` and a slide `direction` of `auto`, `up`, `down`, `left`, or `right`. The string shorthand such as `window_close = "fade"` sets only the style. Shift/Ctrl plus arrows can animate move and resize. Pointer drags follow the pointer directly.

Window opening, closing, and the scratchpad also accept `zoom`, `pop`, and `scale`. Zoom fades in while growing from 78% of the final size. Pop grows from 69% and overshoots before settling with the default easing. Scale starts at half size and uses the window's configured opacity while growing. All three shrink and fade out when closing. They scale around the center and work with the standard renderer. [Watch the recordings](opossumwm-2d-animations.gif)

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

Use `Super`, `Shift`, `Ctrl`, and `Alt` with XKB key names such as `Return`, `space`, or `Left`. Mouse buttons are `left`, `right`, `middle`, `back`, and `forward`. Unspecified shortcuts retain their defaults. `none` removes an inherited shortcut. `exec:COMMAND` runs through `/bin/sh` on the compositor's Wayland display. The `launcher` action starts Fuzzel. If Fuzzel cannot start, it tries `wofi --normal-window --show drun`.

Other actions are `terminal`, `focus-next`, `close`, `cycle-layout`, `toggle-floating`, `fullscreen`, `maximize`, `scratchpad`, `store-scratchpad`, `quit`, and `reload`. Use `workspace:1` through `workspace:9` to switch, or `send:1` through `send:9` to move the focused window. Use `focus:left`, `move:left`, or `resize:left` with any of the four directions. `drag` and `drag-resize` are mouse actions for floating windows.

## Application rules

```toml
[[rules]]
app_id = "kitty"
floating = true
workspace = 2
width = 720
height = 480
x = 40
y = 60
opacity = 0.94
```

Match an XDG app ID or an XWayland window class with `app_id`. Match a title with `title`. Matches are case-sensitive and accept shell patterns such as `proof.*`. If you set both, both must match. Later matching rules override individual fields. Width, height, `x`, and `y` apply to floating windows; size or position fields imply floating unless a matching rule gives an explicit `floating` setting. Positions are relative to the output's origin and are clamped to the visible area. Placement applies as windows map. Reloading reapplies opacity to existing windows while preserving their placement.

## Outputs

```toml
[outputs."DP-1"]
width = 1920
height = 1080
refresh_mhz = 60000
scale = 1.0
x = 0
y = 0

[outputs."HDMI-A-1"]
scale = 1.0
x = 1920
y = 0
```

Use output names from the startup log or `wayland-info`. `x` and `y` are logical coordinates and reload live. With no position set, opossumWM places the output automatically. Provide both `width` and `height` to select an advertised mode on a physical output. `refresh_mhz` is optional. With no preferred refresh specified, the compositor chooses the fastest available mode at that size. If a configured mode is unavailable, it uses the output's preferred mode. Mode and scale apply when opening an output, including on session startup and hotplug. For nested outputs, the parent compositor can resize the surface and controls refresh timing.
