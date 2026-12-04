# Wallpapers and optional Pywal colors

opossumWM does not require Pywal or possumwall. Your existing wallpaper, borders, and app themes work without either tool. **possumwall** is an optional terminal wallpaper picker. **Pywal** is an optional AUR program that generates colors from an image.

## 1. Install possumwall on Arch

Install or update opossumWM first using its [normal Arch instructions](../README.md#install). Install the official dependencies and build possumwall:

```sh
sudo pacman -S --needed git base-devel chafa swaybg
git clone https://github.com/home-angexlic/possumwall.git
cd possumwall/packaging/arch
makepkg -si
```

If you already cloned possumwall, use `cd ~/possumwall && git pull --ff-only` instead of cloning again, then run `makepkg -si` from `packaging/arch`. possumwall calls `opossumwm-wallpaper`, which is included in opossumWM 0.7.0-36 or later.

## 2. Choose a wallpaper

From a terminal inside opossumWM:

```sh
possumwall ~/Pictures/Wallpapers
```

Use the path to **your** image folder. Press **j/k** or the arrow keys to browse, **/** to search, **r** for a random choice, **Enter** to apply, and **q** to quit. Kitty displays sharp image previews; other terminals use Chafa's color-symbol preview. possumwall currently applies the chosen image to all monitors. The wallpaper changes without Pywal; the compositor and app colors stay as they were.

You can also skip possumwall and apply a single image directly:

```sh
opossumwm-wallpaper ~/Pictures/Wallpapers/my-image.jpg
```

If you already start `swaybg` separately in your session config, remove that startup command when you switch to this workflow so it does not leave an old wallpaper layer behind the new one.

## 3. Optional: install Pywal for automatic colors

`python-pywal` is in the **AUR**, not the official Arch repositories. `sudo pacman -S python-pywal` will not work. With an AUR helper:

```sh
yay -S python-pywal
command -v wal
```

Or use the normal `makepkg -si` flow for the AUR package:

```sh
git clone https://aur.archlinux.org/python-pywal.git
cd python-pywal
makepkg -si
command -v wal
```

`command -v wal` should print a path. Now apply another image in possumwall. It runs Pywal without sending temporary terminal color sequences, then writes Pywal's background and active-border colors to `~/.config/opossumwm/config.toml`. opossumWM reloads saved changes when `[general] reload_on_save = true`; otherwise press **Super+Shift+R**. The generated gradient uses three Pywal colors at different brightness levels. An existing nonzero border width is preserved. To choose exact palette positions yourself, start possumwall with, for example, `OPOSSUMWM_PYWAL_BORDER_COLORS=1,3,5,7 possumwall ~/Pictures/Wallpapers`.

To keep Pywal installed but **disable automatic color changes** for a run:

```sh
OPOSSUMWM_PYWAL=0 possumwall ~/Pictures/Wallpapers
```

To stop using Pywal permanently, remove it or set that environment variable in your possumwall launcher. Restore your preferred colors in opossumWM's config; installing or removing possumwall never resets your config automatically.

## 4. Optional: app colors

The opossumWM Pywal helper generates `~/.cache/opossumwm/colors-kitty.conf`, `colors-rofi.rasi`, and `colors-waybar.css`. When you apply a wallpaper in possumwall with Pywal installed, it connects Kitty, Waybar, and Rofi colors automatically. No separate setup command is needed. It adds only color imports and color rules; fonts, layout, spacing, and shortcuts stay as they were. Later wallpaper changes update the colors and reload Waybar. New Kitty windows read the updated colors; already open Kitty windows keep their current colors until reopened. Use `possumwall setup remove` to undo the imports. To keep Pywal installed without changing app or compositor colors, start the picker with `OPOSSUMWM_PYWAL=0 possumwall ~/Pictures/Wallpapers`. Removing the Arch possumwall package also runs this cleanup for standard `~/.config` accounts; if you use a custom `XDG_CONFIG_HOME`, run the remove command before uninstalling. Firefox needs a separate theme extension or custom CSS; no Firefox settings are changed here.

## Troubleshooting

If `makepkg` rejects the opossumWM PKGBUILD, update the release branch before rebuilding. If the wallpaper does not apply, run `opossumwm-wallpaper /full/path/to/image` in a terminal inside opossumWM to see its error. If colors do not change, check `command -v wal`, `opossumwm --check-config`, and `grep active_border_colors ~/.config/opossumwm/config.toml`. When `wal` is missing, wallpaper changes still work and the command prints a notice.
