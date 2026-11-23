# Architecture

opossumWM uses C17 and the wlroots 0.20 API. This keeps access to the compositor and renderer APIs direct. Wayland provides the protocol and event loop. xkbcommon supplies the keyboard keymap and resolves shortcuts. Meson generates the XDG shell declarations from the installed Wayland protocol definitions.

| Module | Responsibility |
| --- | --- |
| `src/main.c` | Select the backend, initialize rendering and allocation, open the Wayland socket, launch children and shut down |
| `src/config.c` | Load defaults, parse and validate TOML, and resolve bindings and application rules |
| `src/output.c` | Enable and arrange outputs, apply parent resize requests, handle output loss and present frames |
| `src/input.c` | Manage devices and the seat, route pointer events and keyboard focus, and dispatch compositor shortcuts |
| `src/view.c` | Manage XDG lifecycles, workspace membership, focus, fullscreen, floating geometry, scratchpad and layout application |
| `src/layout.c` | Calculate tile rectangles from an output rectangle, layout type, tile count and split percentage |
| `src/layer.c` | Arrange panels and overlays, reserve output space, and focus layer-shell clients |
| `src/workspace.c` | Publish one workspace group per output and handle workspace activation from clients |
| `src/lock.c` | Route lock surfaces and wait for a presented locked frame on each output |
| `src/animation.c` | Sample monotonic animation timelines and interpolate visual geometry and opacity |
| `src/effects.c` | Maintain decoration nodes, shadow textures, SceneFX effect nodes and retained window frames |
| `src/server.h` | Hold the shared compositor state and interfaces between modules |

The nested backend connects to an existing Wayland desktop and creates a host window. The direct backend uses DRM and libinput and requires an active seat. wlroots selects the renderer and allocator. The Arch package can use the GLES renderer on compatible hardware or Pixman for software rendering.

Configuration is parsed into a new value and swapped by the Wayland event loop after validation. The input, output, and view modules then apply its settings. The project vendors the MIT-licensed tomlc17 parser.

The output frame handler presents through `wlr_scene_output_commit()`. Client commits and scene changes damage the relevant outputs. wlroots can skip a render when there is no pending damage. Frame callbacks use a monotonic clock. Hit-testing uses the same scene coordinates as rendering, including popup and subsurface offsets.

The desktop scene stacks background, bottom-layer clients, views, top-layer clients, fullscreen windows, and overlays. Layer-shell exclusive zones reduce the area available for tiling and maximizing. While locked, the compositor disables the desktop scene and routes input only to mapped lock surfaces.

Layout calculation is independent of the scene graph. The view controller immediately sends the target size through XDG configure and samples the visual position and clipping rectangle on output frames. Pointer hit-testing follows the scene during transitions. Live dragging bypasses the geometry timeline. Client-driven buffer size changes still follow the XDG configure and acknowledgement sequence.

Workspace switching changes input focus immediately. A fading copy of the outgoing window is built from scene buffers and stays outside input routing. Closing and scratchpad hiding use the same mechanism. Retained frames have limits on buffer count and pixel area, and they are dropped when the animation ends or the output closes. The output handler requests another frame only while an animation remains active.

The standard executable uses wlroots for scene composition and shares small alpha textures for floating shadows. The SceneFX executable uses the same window manager with the SceneFX scene ABI and GLES renderer. Separate executables keep the two scene ABIs out of the same process. SceneFX handles blur sampling and expands the damage region around blur nodes. Blur nodes are enabled only where the active configuration requests blur. [SceneFX 0.5](https://github.com/wlrfx/scenefx/tree/0.5)

XWayland starts on demand when enabled. Managed X11 windows use the same placement, layout, scene, and input paths as XDG toplevels. Override-redirect surfaces use their X11 coordinates above managed windows. The vendored layer-shell XML comes from wlroots 0.20.2.

[wlroots 0.20.2 headers](https://gitlab.freedesktop.org/wlroots/wlroots/-/tree/0.20.2/include/wlr) · [Arch wlroots0.20 package](https://archlinux.org/packages/extra/x86_64/wlroots0.20/)
