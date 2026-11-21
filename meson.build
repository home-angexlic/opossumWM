project(
  'opossumWM',
  'c',
  version: '0.2.0',
  meson_version: '>=1.2.0',
  default_options: ['c_std=c17', 'warning_level=2'],
)

wlroots = dependency('wlroots-0.20', version: ['>=0.20.2', '<0.21'])
wayland_server = dependency('wayland-server', version: '>=1.23')
xkbcommon = dependency('xkbcommon')
protocols = dependency('wayland-protocols', version: '>=1.44')
scanner = find_program('wayland-scanner', native: true)

xdg_shell_xml = protocols.get_variable(pkgconfig: 'pkgdatadir') / 'stable/xdg-shell/xdg-shell.xml'
xdg_shell_header = custom_target(
  'xdg-shell server header',
  input: xdg_shell_xml,
  output: 'xdg-shell-protocol.h',
  command: [scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

executable(
  'opossumwm',
  [
    'src/main.c',
    'src/layout.c',
    'src/output.c',
    'src/input.c',
    'src/view.c',
    xdg_shell_header,
  ],
  dependencies: [wlroots, wayland_server, xkbcommon],
  c_args: [
    '-D_POSIX_C_SOURCE=200809L',
    '-DWLR_USE_UNSTABLE',
    '-DOPOSSUMWM_VERSION="' + meson.project_version() + '"',
  ],
  install: true,
)

install_data('LICENSE', install_dir: get_option('datadir') / 'licenses' / 'opossumwm')
