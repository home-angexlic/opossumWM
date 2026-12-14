# Performance checks

## Check a physical session

Run `opossumwm-health` inside opossumWM. It prints current and advertised monitor modes, desktop service checks, and a five-second CPU/RAM sample of the running compositor. Run it once while the desktop is idle and once while moving windows or changing workspaces. Use `--seconds 10` for a longer sample. CPU is expressed as a percentage of one core; RSS and PSS report only the compositor process. This report does not measure GPU memory or input latency.

On a mixed-refresh setup, confirm that DP-2 shows 1920×1080 at 165 Hz and HDMI-A-1 shows 1920×1080 at 75 Hz. If either remains at 60 Hz, compare its `current` mode with the corresponding `[outputs."..."]` entry in your personal config. Use the `--frame-trace` instructions below to investigate frame pacing on each output. Physical NVIDIA results must be measured on the machine with that GPU.

## Nested Arch Linux results

Measurements used Arch Linux x86_64, wlroots 0.20.2, Weston 15.0.1 on Xvfb, and the Pixman renderer at 1100×740. Both binaries were Meson release builds on a Xeon Platinum 8573C with a two-CPU quota. The Phase 5 baseline is commit `56f8950`, which adds the same frame trace used by the optimized build.

Each run measures the compositor with an empty output and then with 24 Foot windows spread across two workspaces. Both workspaces are shown before measuring idle memory. The script sends 14 workspace switches after the idle samples. Values below are medians of three independent runs per build.

| Metric | Phase 5 baseline | Phase 6 |
| --- | ---: | ---: |
| Empty idle RAM, PSS | 9.6 MiB | 9.7 MiB |
| Tiled idle RAM, PSS | 14.1 MiB | 14.0 MiB |
| Tiled idle RAM, RSS | 26.2 MiB | 26.2 MiB |
| Compositor CPU ticks during each four-second idle sample | 0 | 0 |
| Output submissions during idle | 0 | 0 |
| Median presentation interval during switches | 16.58 ms | 16.54 ms |
| 95th-percentile presentation interval during switches | 17.14 ms | 17.05 ms |
| Median frame handler wall time during switches | 2.32 ms | 2.32 ms |

PSS counts the compositor's proportional share of shared pages. RSS counts all resident mappings. App and Weston processes are outside both figures. The kernel samples CPU time at 100 ticks per second. Sub-tick work can occur even when the reported delta is zero. Presentation intervals are calculated within each switch so intentional pauses between switches stay out of the timing. This is Weston presentation timing on a virtual output. Direct DRM timing and input-to-display latency require hardware.

Tiled windows now skip allocating the scene nodes for floating shadows. Borders and blur also allocate on demand. Live config changes can release and restore these effects. The measured RAM and frame timing differences between builds were small relative to run-to-run variation. On the low-effects preset, which disables animations, the same 14 switches submitted 28 frames compared with a median of 178 on the default preset.

## Reproduce the benchmark

Run from a checkout after installing the Arch nested-test dependencies and Foot. Use a fresh results directory for each run.

```sh
meson setup build-perf --buildtype=release -Dscenefx=disabled
meson compile -C build-perf

xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  python tools/benchmark-nested.py ./build-perf/opossumwm ./perf-default

xvfb-run -a -s '-screen 0 1100x740x24 -nolisten tcp' \
  python tools/benchmark-nested.py ./build-perf/opossumwm ./perf-low --preset low-effects
```

The script saves the raw frame trace and process logs for each run alongside a `results.json` summary. Keep the resolution, number of windows, renderer, and options consistent when comparing builds. Run a single benchmark at a time to limit contention from other sessions.

## The 0.7 desktop update

Three nested Pixman runs per build used 24 Foot windows and the dark preset. The panel and other desktop helpers were outside these compositor-only measurements.

| Metric | 0.6.0-3 | 0.7.0-1 |
| --- | ---: | ---: |
| Tiled idle PSS | 14.1 MiB | 14.1 MiB |
| Output submissions during the four-second idle sample | 0 | 0 |
| Median frame-handler time during workspace switches | 2.42 ms | 2.31 ms |
| 95th-percentile presentation interval during workspace switches | 17.38 ms | 17.76 ms |

For windows with a single Wayland surface, capture reuses the last rendered buffer until the application commits another frame. The portal still receives a copy in its requested buffer. In a nested Pixman test, a 642×416 XTerm window changed its text every 450 ms. The compositor rendered 3 frames and reused 28 while the PipeWire client verified 30 changing frames. A window with independent subsurfaces is rendered from its full surface tree.

## Collect a trace on a physical output

The compositor's optional trace works with either build and backend. Start with a nested test. From an existing Wayland session, use a new output filename.

```sh
opossumwm --nested --frame-trace "$HOME/opossumwm-nested.tsv" --startup foot
```

From an active virtual terminal, use the direct session wrapper.

```sh
opossumwm-session --frame-trace "$HOME/opossumwm-drm.tsv"
```

The TSV records timed frame callbacks and backend presentation events for each output. In a `frame` row, `work_ns` measures the handler's elapsed wall time. The result is `submitted`, `idle`, or `error`. In a `present` row, the timestamp comes from the backend for successful presentation and the result is `presented` or `discarded`. Output names and commit sequences relate the two kinds of rows. Quit the compositor normally to flush the trace.

For a physical comparison, collect traces at each monitor's reported refresh rate and include the GPU, driver, renderer, resolution, refresh rate, and active effects. Repeat workspace switches, fullscreen transitions, monitor unplug and reconnect, and a lock after resizing. Use the same workload with the default and low-effects presets. The SceneFX build also needs checks of blur and rounded borders on a supported render device.

## Animation controls update, 0.7.0-22

A single nested Pixman check with eight Foot windows measured 24.1 MiB RSS and 12.5 MiB PSS after visiting both workspaces. Both two-second idle samples recorded zero CPU ticks and zero frame callbacks or output submissions. Four workspace switches presented 65 frames with no failed or discarded frames. Median frame-handler work was 0.83 ms. This is a short regression check, not a physical GPU or mixed-refresh benchmark, and excludes desktop helpers.

Per-app animation settings allocate storage only for rules that contain animation overrides. Bézier inversion uses a bounded search during active animation frames. Clipboard persistence runs in a separate event-driven `wl-clip-persist` process during desktop sessions, without a history database. Its limit is 16 MiB of selection data per selection, plus process and protocol overhead.
