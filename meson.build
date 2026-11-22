project(
  'opossumWM',
  'c',
  version: '0.7.0',
  meson_version: '>=1.2.0',
  default_options: ['c_std=c17', 'warning_level=2'],
)

wlroots = dependency('wlroots-0.20', version: ['>=0.20.2', '<0.21'])
wayland_server = dependency('wayland-server', version: '>=1.23')
xkbcommon = dependency('xkbcommon')
protocols = dependency('wayland-protocols', version: '>=1.44')
scanner = find_program('wayland-scanner', native: true)
cc = meson.get_compiler('c')
common_deps = [wlroots, wayland_server, xkbcommon, dependency('libdrm'),
  dependency('pixman-1'), cc.find_library('m')]
if cc.get_define('WLR_HAS_LIBINPUT_BACKEND', prefix: '#include <wlr/config.h>',
    dependencies: wlroots) != ''
  common_deps += [dependency('libinput')]
endif
scenefx = dependency('scenefx-0.5', version: ['>=0.5.0', '<0.6'],
  required: get_option('scenefx'))

xdg_shell_xml = protocols.get_variable(pkgconfig: 'pkgdatadir') / 'stable/xdg-shell/xdg-shell.xml'
xdg_shell_header = custom_target(
  'xdg-shell server header',
  input: xdg_shell_xml,
  output: 'xdg-shell-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
layer_shell_header = custom_target(
  'wlr layer shell server header',
  input: 'protocol/wlr-layer-shell-unstable-v1.xml',
  output: 'wlr-layer-shell-unstable-v1-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

fs = import('fs')
example = fs.read('examples/config.toml').replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n')
example_config = configuration_data()
example_config.set('OPOSSUMWM_EXAMPLE_CONFIG', '"' + example + '"')
configure_file(output: 'config-example.h', configuration: example_config)
toml = static_library('tomlc17', 'vendor/tomlc17/tomlc17.c')
toml_dep = declare_dependency(link_with: toml, include_directories: include_directories('vendor/tomlc17'))
common_deps += [toml_dep]

sources = [
  'src/main.c',
  'src/desktop.c',
  'src/capture.c',
  'src/animation.c',
  'src/config.c',
  'src/effects.c',
  'src/layer.c',
  'src/layout.c',
  'src/lock.c',
  'src/output.c',
  'src/input.c',
  'src/view.c',
  'src/workspace.c',
  xdg_shell_header,
  layer_shell_header,
]

desktop_dir = get_option('datadir') / 'opossumwm' / 'desktop'
flags = [
  '-D_POSIX_C_SOURCE=200809L',
  '-DWLR_USE_UNSTABLE',
  '-DOPOSSUMWM_VERSION="' + meson.project_version() + '"',
  '-DOPOSSUMWM_DESKTOP_DIR="' + (get_option('prefix') / desktop_dir) + '"',
  '-DOPOSSUMWM_LIBEXECDIR="' + (get_option('prefix') / get_option('libexecdir')) + '"',
]

executable('opossumwm', sources,
  dependencies: common_deps,
  c_args: flags,
  install: true,
)

if scenefx.found()
  # SceneFX overrides wlroots' scene symbols and must come first in the link.
  executable('opossumwm-fx', sources,
    dependencies: [scenefx] + common_deps,
    c_args: flags + ['-DOPOSSUMWM_SCENEFX'],
    install: true,
  )
endif

install_data('LICENSE', install_dir: get_option('datadir') / 'licenses' / 'opossumwm')
install_data('vendor/tomlc17/LICENSE', rename: 'tomlc17.LICENSE',
  install_dir: get_option('datadir') / 'licenses' / 'opossumwm')
install_data('protocol/wlr-layer-shell-unstable-v1.xml',
  install_dir: get_option('datadir') / 'licenses' / 'opossumwm')
install_data('examples/config.toml', install_dir: get_option('datadir') / 'opossumwm')
install_data('examples/desktop/waybar.jsonc', 'examples/desktop/waybar.css',
  'examples/desktop/fuzzel.ini', 'examples/desktop/wofi.css', 'examples/desktop/foot.ini', 'examples/desktop/mako',
  install_dir: desktop_dir)
install_data('examples/desktop/autostart', install_dir: desktop_dir,
  install_mode: 'rwxr-xr-x')
install_data('packaging/session/opossumwm-session', install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
install_data('packaging/session/opossumwm.desktop', install_dir: get_option('datadir') / 'wayland-sessions')
install_data('packaging/session/opossumwm-portals.conf',
  install_dir: get_option('datadir') / 'xdg-desktop-portal')
install_data('packaging/session/opossumwm-wlr.conf', rename: 'opossumwm',
  install_dir: get_option('sysconfdir') / 'xdg' / 'xdg-desktop-portal-wlr')
