# Architecture

opossumWM uses C17 and the wlroots 0.20 API. This keeps access to the compositor and renderer APIs direct. Wayland provides the protocol and event loop. xkbcommon supplies the keyboard keymap and resolves shortcuts. Meson generates the XDG shell declarations from the installed Wayland protocol definitions.

| Module | Responsibility |
| --- | --- |
| `src/main.c` | Select the backend, initialize rendering and allocation, open the Wayland socket, launch children and shut down |
| `src/output.c` | Enable and arrange outputs, apply parent resize requests, handle output loss and present frames |
| `src/input.c` | Manage devices and the seat, route pointer events and keyboard focus, and dispatch compositor shortcuts |
| `src/view.c` | Manage XDG lifecycles, workspace membership, focus, fullscreen, floating geometry, scratchpad and layout application |
| `src/layout.c` | Calculate tile rectangles from an output rectangle, layout type, tile count and split percentage |
| `src/server.h` | Hold the shared compositor state and interfaces between modules |

The nested backend connects to an existing Wayland desktop and creates a host window. The direct backend uses DRM and libinput and requires an active seat. wlroots selects the renderer and allocator. The Arch package can use the GLES renderer on compatible hardware or Pixman for software rendering.

The output frame handler presents through `wlr_scene_output_commit()`. Client commits and scene changes damage the relevant outputs. wlroots can skip a render when there is no pending damage. Frame callbacks use a monotonic clock. Hit-testing uses the same scene coordinates as rendering, including popup and subsurface offsets.

Layout calculation is independent of the scene graph. The view controller applies each rectangle through an XDG configure and scene position change, and disables scene nodes for other workspaces. Output changes reflow the workspace and move views off removed outputs. The animation increment can use monotonic time and per-output frame events to interpolate visible rectangles toward their targets. It would damage both the previous and current bounds and request additional frames while an animation is active. Resize transitions must preserve the XDG configure and acknowledgement sequence while a client prepares a new buffer. An optional GPU blur pass would expand the affected background region by its sampling radius and cache the result only while the sources behind it remain valid.

[wlroots 0.20.2 headers](https://gitlab.freedesktop.org/wlroots/wlroots/-/tree/0.20.2/include/wlr) · [Arch wlroots0.20 package](https://archlinux.org/packages/extra/x86_64/wlroots0.20/)
