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
  'src/config-watch.c',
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
install_data('examples/desktop/waybar.jsonc',
  install_dir: desktop_dir)
install_data('examples/desktop/autostart', install_dir: desktop_dir,
  install_mode: 'rwxr-xr-x')
install_data('packaging/session/opossumwm-session', install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
install_data('tools/opossumwm-wallpaper', install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
install_data('tools/opossumwm-health', install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
install_data('packaging/session/opossumwm.desktop', install_dir: get_option('datadir') / 'wayland-sessions')
install_data('packaging/session/opossumwm-portals.conf',
  install_dir: get_option('datadir') / 'xdg-desktop-portal')
install_data('packaging/session/opossumwm-wlr.conf', rename: 'opossumwm',
  install_dir: get_option('sysconfdir') / 'xdg' / 'xdg-desktop-portal-wlr')

# Kept separate from the server to avoid Wayland client/server symbol collisions.
xdg_output_xml = protocols.get_variable(pkgconfig: 'pkgdatadir') / 'unstable/xdg-output/xdg-output-unstable-v1.xml'
xdg_output_client = custom_target('xdg output client header', input: xdg_output_xml,
  output: 'xdg-output-client-protocol.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
xdg_output_code = custom_target('xdg output client code', input: xdg_output_xml,
  output: 'xdg-output-protocol.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
executable('opossumwm-outputs', ['src/outputs-client.c', xdg_output_client, xdg_output_code],
  dependencies: dependency('wayland-client'), c_args: ['-D_POSIX_C_SOURCE=200809L'],
  install: true, install_dir: get_option('libexecdir'))

animation_unit = executable('animation-unit', ['tests/animation-unit.c', 'src/animation.c'],
  include_directories: include_directories('src'),
  dependencies: [wlroots, cc.find_library('m')], c_args: ['-D_POSIX_C_SOURCE=200809L'])
test('animation easing and styles', animation_unit)
test('wallpaper only, no palette changes', find_program('python3'),
  args: files('tests/test_wallpaper_only.py'))

xdg_shell_client_header = custom_target('test xdg shell client header', input: xdg_shell_xml,
  output: 'xdg-shell-client.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
xdg_shell_client_code = custom_target('test xdg shell client code', input: xdg_shell_xml,
  output: 'xdg-shell-client.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
pointer_xml = protocols.get_variable(pkgconfig: 'pkgdatadir') / 'unstable/pointer-constraints/pointer-constraints-unstable-v1.xml'
pointer_client_header = custom_target('test pointer client header', input: pointer_xml,
  output: 'pointer-client.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
pointer_client_code = custom_target('test pointer client code', input: pointer_xml,
  output: 'pointer-client.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
relative_xml = protocols.get_variable(pkgconfig: 'pkgdatadir') / 'unstable/relative-pointer/relative-pointer-unstable-v1.xml'
relative_client_header = custom_target('test relative pointer header', input: relative_xml,
  output: 'relative-client.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
relative_client_code = custom_target('test relative pointer code', input: relative_xml,
  output: 'relative-client.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
executable('pointer-test', ['tests/pointer-client.c', xdg_shell_client_header, xdg_shell_client_code,
    pointer_client_header, pointer_client_code, relative_client_header, relative_client_code],
  dependencies: dependency('wayland-client'),
  c_args: ['-D_POSIX_C_SOURCE=200809L', '-Wno-unused-parameter'])

config_animation_unit = executable('config-animation-unit',
  ['tests/config-animation-unit.c', 'src/config.c', 'src/animation.c', 'src/effects.c'],
  include_directories: include_directories('src'), dependencies: common_deps,
  c_args: flags + ['-ffunction-sections', '-fdata-sections'], link_args: ['-Wl,--gc-sections'])
test('animation configuration inheritance', config_animation_unit)

# Catch the silent empty-executable failure without starting a compositor.
test('session launcher diagnostics', find_program('bash'),
  args: files('tests/session-launcher.sh', 'packaging/session/opossumwm-session'))

output_mode_unit = executable('output-mode-unit', ['tests/output-mode-unit.c', 'src/output.c'],
  include_directories: include_directories('src'), dependencies: common_deps,
  c_args: flags + ['-ffunction-sections', '-fdata-sections'],
  link_args: ['-Wl,--gc-sections', '-Wl,--wrap=wlr_scene_output_build_state',
    '-Wl,--wrap=wlr_output_test_state', '-Wl,--wrap=wlr_output_commit_state',
    '-Wl,--wrap=wlr_output_schedule_frame'])
test('monitor mode preservation and failed transactions', output_mode_unit)
