# Architecture

opossumWM uses C17 and the wlroots 0.20 API. This keeps access to the compositor and renderer APIs direct. Wayland provides the protocol and event loop. xkbcommon supplies the keyboard keymap and resolves shortcuts. Meson generates the XDG shell declarations from the installed Wayland protocol definitions.

| Module | Phase 1 responsibility |
| --- | --- |
| `src/main.c` | Select the backend, initialize the renderer and allocator, open the Wayland socket, launch children and shut down |
| `src/output.c` | Enable and arrange outputs, track their lifetimes, apply parent resize requests and present frames |
| `src/input.c` | Manage devices and the seat, route pointer events and keyboard focus, and handle compositor shortcuts |
| `src/view.c` | Configure and map XDG toplevels and popups, place views, handle stacking and request window close |
| `src/server.h` | Hold the shared compositor state and the interfaces between modules |

The nested backend connects to an existing Wayland desktop and creates a host window. The direct backend uses DRM and libinput and requires an active seat. wlroots selects the renderer and allocator. The Arch package can use the GLES renderer on compatible hardware or Pixman for software rendering.

The output frame handler presents through `wlr_scene_output_commit()`. Client commits and scene changes damage the relevant outputs. wlroots can skip a render when there is no pending damage. Frame callbacks use a monotonic clock. Hit-testing uses the same scene coordinates as rendering, including popup and subsurface offsets.

The next window-management increment can calculate target rectangles from layout and workspace state, then apply them to the scene. The animation increment can use monotonic time and per-output frame events to interpolate visible rectangles toward those targets. It would damage both the previous and current bounds and request additional frames while an animation is active. Resize transitions must preserve the XDG configure and acknowledgement sequence while a client prepares a new buffer. An optional GPU blur pass would expand the affected background region by its sampling radius and cache the result only while the sources behind it remain valid.

[wlroots 0.20.2 headers](https://gitlab.freedesktop.org/wlroots/wlroots/-/tree/0.20.2/include/wlr) · [Arch wlroots0.20 package](https://archlinux.org/packages/extra/x86_64/wlroots0.20/)
