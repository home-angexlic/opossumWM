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
- Add minimize and restore transitions once minimization is implemented. Add compositor theme integration and blur for shell surfaces.

## Phase 5 follow-up

- Test Steam and Vesktop directly and expand XWayland coverage to games and more X11 toolkits.
- Verify the display-manager session, Swaylock authentication, suspend and resume, and multi-display sharing on physical hardware.
- Add individual-window sharing, idle inhibition, and output power management.
- Add window list and taskbar integration, plus support for blur and theme accents on panel surfaces.

## Phase 6

- Use the nested benchmark and frame tracing workflow to profile idle CPU, RAM, frame pacing, and latency on physical GPUs. Test the low-effects and GPU presets under load.
- Investigate sustained PipeWire output sharing on Pixman and repeat full-session capture on physical GPUs and multiple monitors. Nested tests reproduced a capture disconnect with xdg-desktop-portal-wlr 0.8.4 and a later buffer stall on some runs with 0.9.0.
