# Remaining work

## Phase 1 and Phase 2 follow-up

- Verify direct DRM and libinput sessions on physical Arch Linux hardware, including monitor unplug and reconnect, multiple connector modes, fractional scales, and suspend/resume. Nested output removal and client migration have a smoke test.
- Add optional scrolling tiling. Dwindle, master-stack, monocle, and manual floating are available today.
- Apply active-output resolution, refresh rate, and scaling changes without reopening the output. Explicit output positions already reload.
- Add keyboard layout and repeat configuration, touchpad settings, natural scrolling, and gestures. The default click and pointer focus modes are now configurable.

## Phase 3 and Phase 4 follow-up

- Implement Zoom, Pop, and Scale for real window surfaces and their input regions. Fade and Slide are available for opening, closing, workspace changes, and the scratchpad. Spring and Bounce are easing curves.
- Evaluate optional 3D-inspired effects after profiling regular transitions on physical GPUs.
- Add gradient borders with rounded-corner support. The current theme system supports solid RGBA borders and configurable shadows.
- Verify SceneFX rounding, blur tuning, damage behavior, and integrated-GPU performance on physical hardware. Build verification and Pixman smoke tests run on Arch.
- Add minimize and restore transitions once minimization is implemented. Add bar indicator colors and blur for shell surfaces once there are compatible shell surfaces.

## Phase 5 and Phase 6

- Add desktop protocols for panels, layer-shell launchers, notifications, wallpapers, screenshots, locking, and idle management. The regular-window Wofi launcher can already be used as an optional dependency.
- Add screen sharing and portal integration, PipeWire session integration, optional XWayland, and a Wayland display-manager session entry. Verify application compatibility after those paths are usable.
- Profile idle CPU, RAM, frame pacing, and latency against repeatable workloads on physical GPUs. Test the low-effects and GPU presets under load.
