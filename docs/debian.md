# Debian testing installation

This package targets **Debian testing on amd64**. It needs wlroots 0.20.2 and SceneFX 0.5. Debian 13 stable ships an older wlroots development package, so use testing for this recipe. Do not mix testing development libraries into a stable installation.

From a Debian testing session:

```sh
sudo apt update
sudo apt install git build-essential debhelper meson ninja-build pkgconf \
  libwlroots-0.20-dev libscenefx-0.5-dev libwayland-dev wayland-protocols \
  libxkbcommon-dev libinput-dev libdrm-dev libpixman-1-dev python3
git clone --branch release/opossumwm-0.1.0 https://github.com/home-angexlic/opossumWM.git
cd opossumWM
dpkg-buildpackage -us -uc -b
sudo apt install ../opossumwm_0.7.0_amd64.deb
```

The build produces both `opossumwm` and `opossumwm-fx`. The `.deb` supplies the login manager session, default configuration, desktop startup, and portal configuration. `apt install` resolves the package's runtime dependencies. Choose **opossumWM** in the login manager or run `opossumwm-session` from a local TTY. To update later, run `git pull --ff-only` from the checkout, then repeat the last two build/install commands. Your `~/.config/opossumwm/config.toml` is preserved.

Run `opossumwm --doctor` after installation. The direct desktop session uses Foot, Rofi, Waybar, PipeWire, XWayland, and a PolicyKit agent from `lxpolkit`. **Mako is optional**. To get notifications, install `mako` or set your preferred daemon in `[desktop] notifications` in `config.toml` and install that daemon. If neither is configured or installed, the session starts without notifications.

## Screen sharing

Debian testing currently packages `xdg-desktop-portal-wlr` 0.8.5. That version does not provide opossumWM's full monitor and individual window sharing support. Those features need `xdg-desktop-portal-wlr` **0.9.0 or newer**, plus PipeWire and a running user portal session. The Debian package installs the available portal backend; check its version with `apt policy xdg-desktop-portal-wlr` before relying on sharing. Once Debian provides 0.9.0 or newer, upgrading that package enables the supported portal path. Do not use packages from another distribution to replace it.

Physical NVIDIA, Steam, Vesktop, and multi-monitor capture still need end-to-end testing on Debian testing hardware. The package build verifies binaries and unit tests; it does not prove those hardware workflows.
