# Wallpapers

opossumWM uses Swaybg to display wallpapers. Wallpaper selection is **independent of application and compositor colors**. Changing an image never runs Pywal, modifies your opossumWM TOML, recolors borders, or edits Kitty, Waybar, or Rofi settings.

## Install the wallpaper picker on Arch Linux

Install an up-to-date opossumWM, then:

```sh
sudo pacman -S --needed git base-devel chafa swaybg
git clone https://github.com/home-angexlic/possumwall.git
cd possumwall/packaging/arch
makepkg -si
```

If already cloned, update it with `git pull --ff-only` from the repository root, then rebuild from `packaging/arch`.

## Choose a wallpaper

Inside your opossumWM session, run:

```sh
possumwall ~/Pictures/Wallpapers
```

Use your own image directory. Press **j/k** or the arrow keys to browse, **/** to search, **r** to pick a random image, **Enter** to apply, and **q** to quit. The picker previews images using Chafa (Kitty graphics when available).

To apply an image directly:

```sh
opossumwm-wallpaper ~/Pictures/Wallpapers/my-image.jpg
```

Both methods set the wallpaper on all monitors. The selected image path is saved in `~/.local/state/opossumwm/wallpaper` (or `$XDG_STATE_HOME/opossumwm/wallpaper`) and restored when the next opossumWM desktop session starts. Keep the image at that path. They do not change app settings or your compositor's manually configured borders. If you also start `swaybg` from an autostart command, remove that redundant startup command to avoid leaving an extra wallpaper layer.

## Clean up older color-changing versions

If you still have an **older possumwall installed**, run `possumwall setup remove` once **before upgrading** the picker. This old command removes previously injected app-theme imports, generated stylesheets, and active Waybar overrides. The new wallpaper-only release no longer includes a color setup or removal command.

If you already upgraded, remove old generated-color imports from your own configuration:

- Kitty: remove `include ~/.cache/possumwall/kitty.conf` and any old `colors-kitty.conf` import.
- Rofi: remove imports of `~/.cache/possumwall/rofi.rasi` or `~/.config/possumwall/rofi-colors.rasi`.
- Waybar: remove old `colors-waybar.css` imports and stop launching it with `-s ~/.cache/possumwall/waybar.css`. Restart Waybar with your own stylesheet.

These imports may have been inserted automatically by older versions or added manually. Once imports are removed, generated caches under `~/.cache/possumwall` and `~/.cache/opossumwm/colors-*` can be deleted if you no longer need them.

Older Pywal integration may also have **overwritten values** in `~/.config/opossumwm/config.toml`, including `[theme] background` and `[decoration] active_border_colors`. Restore your preferred colors manually or from a backup. Removing the integration does not automatically reconstruct your previous palette.

## Troubleshooting

If the wallpaper does not apply, run `opossumwm-wallpaper /full/path/to/image` from a terminal inside opossumWM and inspect its error. Make sure `swaybg` is installed and the image exists. To use the updated helper, reinstall/update **opossumWM** as well as possumwall; upgrading the picker alone does not replace an older `opossumwm-wallpaper` executable.

## Border gradient colors

Edit `~/.config/opossumwm/config.toml`:

```toml
[decoration]
border_size = 3
gradient = "horizontal" # or "vertical"
active_border_colors = ["#80ADF7", "#77D4C1", "#C88FFF", "#F3A6B4"]
```

Use 2 to 8 colors in `active_border_colors`. The first and last colors are the ends of the focused border gradient. `gradient = "none"` draws a solid color instead. The unfocused border uses `inactive_border` and `inactive_border_end` separately. Save the file; if changes do not reload automatically, press **Super+Shift+R**. Possumwall now changes only the wallpaper, so choose the gradient colors yourself.
