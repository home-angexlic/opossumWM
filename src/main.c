/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <math.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <xf86drm.h>
#include <wlr/backend.h>
#include <wlr/backend/wayland.h>
#include <wlr/config.h>
#include <wlr/render/allocator.h>
#if defined(WLR_HAS_GLES2_RENDERER) && !defined(OPOSSUMWM_SCENEFX)
#include <wlr/render/gles2.h>
#endif
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_ext_data_control_v1.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_linux_drm_syncobj_v1.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/util/log.h>
#include "capture.h"
#include "config-watch.h"
#include "desktop.h"
#include "server.h"

extern char **environ;

bool server_spawn(char *const argv[]) {
	/* Signal event sources block their signals in the compositor. */
	posix_spawnattr_t attributes;
	int error = posix_spawnattr_init(&attributes);
	if (error != 0) {
		wlr_log(WLR_ERROR, "Could not prepare %s: %s", argv[0], strerror(error));
		return false;
	}
	sigset_t mask;
	sigemptyset(&mask);
	error = posix_spawnattr_setsigmask(&attributes, &mask);
	if (error == 0) {
		error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGMASK);
	}
	pid_t pid;
	if (error == 0) {
		error = posix_spawnp(&pid, argv[0], NULL, &attributes, argv, environ);
	}
	posix_spawnattr_destroy(&attributes);
	if (error != 0) {
		wlr_log(WLR_ERROR, "Could not start %s: %s", argv[0], strerror(error));
		return false;
	}
	return true;
}

bool server_shell(const char *command) {
	char *const argv[] = {"/bin/sh", "-c", (char *)command, NULL};
	return server_spawn(argv);
}

void server_reload_config(struct server *server) {
	struct config next;
	if (!config_load(&next, server->config_path, server->config_optional)) {
		wlr_log(WLR_ERROR, "Configuration reload failed. The previous settings are still active.");
		return;
	}
	config_apply_overrides(&next, &server->effect_overrides);
	if (!effects_configure(server, &next.effects)) {
		config_finish(&next);
		return;
	}
	struct config previous = server->config;
	server->config = next;
	input_update_config(server, &previous);
	output_update_config(server, &previous);
	view_update_config(server, &previous);
	config_finish(&previous);
	config_watch_refresh(server);
	wlr_log(WLR_INFO, "Reloaded configuration%s%s", server->config_path == NULL ? "" : " from ",
		server->config_path == NULL ? "" : server->config_path);
}

static int reload(int signal_number, void *data) {
	(void)signal_number;
	server_reload_config(data);
	return 0;
}

static int terminate(int signal_number, void *data) {
	(void)signal_number;
	wl_display_terminate(data);
	return 0;
}

static int reap_children(int signal_number, void *data) {
	(void)signal_number;
	(void)data;
	pid_t pid;
	do {
		pid = waitpid(-1, NULL, WNOHANG);
	} while (pid > 0 || (pid == -1 && errno == EINTR));
	return 0;
}

static void backend_destroyed(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, backend_destroy);
	wl_list_remove(&server->backend_destroy.link);
	if (server->new_output.notify != NULL) {
		wl_list_remove(&server->new_output.link);
		server->new_output.notify = NULL;
	}
	if (server->new_input.notify != NULL) {
		wl_list_remove(&server->new_input.link);
		server->new_input.notify = NULL;
	}
	server->backend = NULL;
	if (!server->stopping) {
		server->backend_lost = true;
		wlr_log(WLR_ERROR, "The display backend disconnected");
		wl_display_terminate(server->display);
	}
}

static bool setup(struct server *server, struct wl_event_loop *loop) {
	if (server->nested) {
		server->backend = wlr_wl_backend_create(loop, NULL);
	} else {
		if (setenv("WLR_BACKENDS", "drm,libinput", 1) != 0) {
			wlr_log_errno(WLR_ERROR, "Could not select the DRM and libinput backends");
			return false;
		}
		server->backend = wlr_backend_autocreate(loop, NULL);
	}
	if (server->backend == NULL) {
		wlr_log(WLR_ERROR, "Could not initialize the %s backend",
			server->nested ? "nested Wayland" : "DRM and libinput");
		return false;
	}
	listen_for(&server->backend->events.destroy,
		&server->backend_destroy, backend_destroyed);

	server->renderer = effects_create_renderer(server->backend);
	if (server->renderer == NULL) {
		wlr_log(WLR_ERROR, "Could not create a renderer");
		return false;
	}
	server->allocator = wlr_allocator_autocreate(server->backend, server->renderer);
	if (server->allocator == NULL) {
		wlr_log(WLR_ERROR, "Could not create a buffer allocator");
		return false;
	}
	if (!wlr_renderer_init_wl_display(server->renderer, server->display) ||
			!(server->compositor = wlr_compositor_create(server->display, 6, server->renderer)) ||
			!wlr_subcompositor_create(server->display) ||
			!wlr_data_device_manager_create(server->display) ||
			!wlr_ext_data_control_manager_v1_create(server->display, 1)) {
		wlr_log(WLR_ERROR, "Could not initialize the Wayland core protocols");
		return false;
	}
	if (!server->nested && getenv("WLR_SCENE_DISABLE_DIRECT_SCANOUT") == NULL) {
		int fd = wlr_backend_get_drm_fd(server->backend);
		drmVersionPtr driver = fd >= 0 ? drmGetVersion(fd) : NULL;
		if (driver != NULL) {
			if (strcmp(driver->name, "nvidia-drm") == 0 &&
					setenv("WLR_SCENE_DISABLE_DIRECT_SCANOUT", "1", 0) == 0) {
				wlr_log(WLR_INFO, "Using composited output frames on NVIDIA");
			}
			drmFreeVersion(driver);
		}
	}
	if (!output_init(server) || !input_init(server) || !view_init(server)) {
		return false;
	}
#if defined(WLR_HAS_GLES2_RENDERER) && !defined(OPOSSUMWM_SCENEFX)
	int drm_fd = wlr_renderer_get_drm_fd(server->renderer);
	if (wlr_renderer_is_gles2(server->renderer) && drm_fd >= 0 &&
			server->renderer->features.timeline && server->backend->features.timeline) {
		server->explicit_sync = wlr_linux_drm_syncobj_manager_v1_create(server->display, 1, drm_fd) != NULL;
		wlr_log(server->explicit_sync ? WLR_INFO : WLR_ERROR, "%s explicit DRM synchronization",
			server->explicit_sync ? "Enabled" : "Could not enable");
	} else if (!server->nested) {
		wlr_log(WLR_INFO, "Explicit DRM sync unavailable: GLES2=%d render_fd=%d renderer_timeline=%d backend_timeline=%d",
			wlr_renderer_is_gles2(server->renderer), drm_fd >= 0,
			server->renderer->features.timeline, server->backend->features.timeline);
	}
#endif
	server->idle_notifier = wlr_idle_notifier_v1_create(server->display);
	if (server->idle_notifier == NULL || !layer_init(server) || !workspaces_init(server) ||
			!lock_init(server) || !capture_init(server) ||
			!wlr_xdg_output_manager_v1_create(server->display, server->output_layout) ||
			!wlr_viewporter_create(server->display) ||
			!wlr_fractional_scale_manager_v1_create(server->display, 1) ||
			!wlr_ext_output_image_capture_source_manager_v1_create(server->display, 1) ||
			!wlr_ext_image_copy_capture_manager_v1_create(server->display, 1) ||
			!wlr_screencopy_manager_v1_create(server->display)) {
		wlr_log(WLR_ERROR, "Could not initialize desktop shell protocols");
		return false;
	}
	return true;
}

static bool open_frame_trace(struct server *server, const char *path) {
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	if (fd < 0) {
		wlr_log_errno(WLR_ERROR, "Could not create frame trace %s", path);
		return false;
	}
	server->frame_trace = fdopen(fd, "w");
	if (server->frame_trace == NULL) {
		wlr_log_errno(WLR_ERROR, "Could not open frame trace %s", path);
		close(fd);
		return false;
	}
	fputs("event\toutput\tcommit_seq\tmonotonic_ns\twork_ns\tresult\n", server->frame_trace);
	return true;
}

static void finish(struct server *server) {
	server->stopping = true;
	config_watch_finish(server);
	view_stop_xwayland(server);
	wl_display_destroy_clients(server->display);
	capture_finish(server);
	if (server->backend != NULL) {
		wlr_backend_destroy(server->backend);
	}
	view_finish(server);
	layer_finish(server);
	workspaces_finish(server);
	lock_finish(server);
	input_finish(server);
	output_finish(server);
	wl_display_destroy(server->display);
	if (server->allocator != NULL) {
		wlr_allocator_destroy(server->allocator);
	}
	if (server->renderer != NULL) {
		wlr_renderer_destroy(server->renderer);
	}
}

static int parse_range(const char *value, int minimum, int maximum) {
	char *end;
	errno = 0;
	long number = strtol(value, &end, 10);
	return errno == 0 && end != value && *end == '\0' &&
		number >= minimum && number <= maximum ? (int)number : -1;
}

static float parse_opacity(const char *value) {
	char *end;
	errno = 0;
	float number = strtof(value, &end);
	return errno == 0 && end != value && *end == '\0' &&
		isfinite(number) && number >= 0 && number <= 1 ? number : -1;
}

enum effect_option {
	OPT_ANIMATION_MS = 256,
	OPT_NO_ANIMATIONS,
	OPT_ANIMATION_CURVE,
	OPT_WINDOW_ANIMATION,
	OPT_NO_DECORATIONS,
	OPT_NO_SHADOWS,
	OPT_INACTIVE_OPACITY,
	OPT_BLUR,
	OPT_BLUR_RADIUS,
	OPT_BLUR_PASSES,
	OPT_BLUR_STRENGTH,
	OPT_CONFIG,
	OPT_CHECK_CONFIG,
	OPT_XWAYLAND,
	OPT_FRAME_TRACE,
	OPT_DESKTOP,
	OPT_DOCTOR,
	OPT_LAUNCHER,
	OPT_TERMINAL,
	OPT_LIST_OUTPUTS,
};

static void usage(FILE *stream, const char *program) {
	fprintf(stream, "Usage: %s [--nested | --tty] [--outputs N] [--startup COMMAND] [OPTIONS]\n", program);
	fputs("  --nested, -n       Run inside an existing Wayland session\n"
		"  --tty, -t          Start a direct DRM/libinput session from a Linux VT\n"
		"                    With no mode flag, use the Wayland parent or a local Linux VT\n"
		"  --desktop         Start the packaged desktop (automatic on a local VT)\n"
		"  --outputs N        Open 1 to 8 nested output windows\n"
		"  --xwayland         Enable the optional X11 application server\n"
		"  --frame-trace FILE Write output frame and presentation timings to a new TSV file\n"
		"  --startup, -s      Run a shell command on the new Wayland display\n"
		"  --config PATH      Use a specific TOML configuration file\n"
		"  --check-config     Validate configuration and exit without a display\n"
		"  --doctor           Check configuration and desktop dependencies\n"
		"  --list-outputs     List connected monitors and copyable TOML settings\n"
		"  --launcher         Open the application menu on the current Wayland display\n"
		"  --terminal         Open the default terminal on the current Wayland display\n"
		"  --animation-ms N   Duration from 0 to 2000 ms (default 180)\n"
		"  --no-animations   Disable animations\n"
		"  --animation-curve ease-out|ease-in-out|linear|spring|bounce\n"
		"  --window-animation STYLE  slide, fade, zoom, pop, scale, slide-fade, slide-zoom, expand\n"
		"  --no-decorations  Disable borders and rounded corners\n"
		"  --no-shadows      Disable shadows on floating windows\n"
		"  --inactive-opacity P  Set opacity of unfocused windows (0 to 1)\n"
#ifdef OPOSSUMWM_SCENEFX
		"  --blur            Enable blur behind floating windows\n"
		"  --blur-radius N   Blur sampling radius from 1 to 30\n"
		"  --blur-passes N   Blur passes from 1 to 4\n"
		"  --blur-strength P Set blur strength (0 to 1)\n"
#endif
		"  --verbose, -v      Enable debug logging\n"
		"  --help, -h         Show this help\n"
		"  --version, -V      Print the version\n", stream);
}

int main(int argc, char **argv) {
	const struct option options[] = {
		{"nested", no_argument, NULL, 'n'},
		{"tty", no_argument, NULL, 't'},
		{"desktop", no_argument, NULL, OPT_DESKTOP},
		{"outputs", required_argument, NULL, 'o'},
		{"startup", required_argument, NULL, 's'},
		{"config", required_argument, NULL, OPT_CONFIG},
		{"check-config", no_argument, NULL, OPT_CHECK_CONFIG},
		{"doctor", no_argument, NULL, OPT_DOCTOR},
		{"launcher", no_argument, NULL, OPT_LAUNCHER},
		{"terminal", no_argument, NULL, OPT_TERMINAL},
		{"list-outputs", no_argument, NULL, OPT_LIST_OUTPUTS},
		{"xwayland", no_argument, NULL, OPT_XWAYLAND},
		{"frame-trace", required_argument, NULL, OPT_FRAME_TRACE},
		{"animation-ms", required_argument, NULL, OPT_ANIMATION_MS},
		{"no-animations", no_argument, NULL, OPT_NO_ANIMATIONS},
		{"animation-curve", required_argument, NULL, OPT_ANIMATION_CURVE},
		{"window-animation", required_argument, NULL, OPT_WINDOW_ANIMATION},
		{"no-decorations", no_argument, NULL, OPT_NO_DECORATIONS},
		{"no-shadows", no_argument, NULL, OPT_NO_SHADOWS},
		{"inactive-opacity", required_argument, NULL, OPT_INACTIVE_OPACITY},
		{"blur", no_argument, NULL, OPT_BLUR},
		{"blur-radius", required_argument, NULL, OPT_BLUR_RADIUS},
		{"blur-passes", required_argument, NULL, OPT_BLUR_PASSES},
		{"blur-strength", required_argument, NULL, OPT_BLUR_STRENGTH},
		{"verbose", no_argument, NULL, 'v'},
		{"help", no_argument, NULL, 'h'},
		{"version", no_argument, NULL, 'V'},
		{0},
	};
	bool nested = false, tty = false, desktop = false;
	char *startup = NULL;
	const char *explicit_config = NULL;
	const char *trace_path = NULL;
	bool check_config = false, xwayland = false;
	bool doctor = false, launcher = false, terminal = false, list_outputs = false;
	int outputs = 1;
	bool outputs_set = false;
	enum wlr_log_importance verbosity = WLR_INFO;
	struct effect_overrides overrides = {0};
	int option, index = 0;
	while ((option = getopt_long(argc, argv, "nto:s:vhV", options, &index)) != -1) {
#ifndef OPOSSUMWM_SCENEFX
		if (option >= OPT_BLUR && option <= OPT_BLUR_STRENGTH) {
			fputs("Blur options require opossumwm-fx.\n", stderr);
			return EXIT_FAILURE;
		}
#endif
		int number;
		switch (option) {
		case 'n': nested = true; break;
		case 't': tty = true; break;
		case OPT_DESKTOP: desktop = true; break;
		case 'o':
			if (optarg[0] < '1' || optarg[0] > '8' || optarg[1] != '\0') {
				fputs("--outputs expects a number from 1 to 8.\n", stderr);
				return EXIT_FAILURE;
			}
			outputs = optarg[0] - '0';
			outputs_set = true;
			break;
		case 's': startup = optarg; break;
		case OPT_CONFIG: explicit_config = optarg; break;
		case OPT_CHECK_CONFIG: check_config = true; break;
		case OPT_DOCTOR: doctor = true; break;
		case OPT_LAUNCHER: launcher = true; break;
		case OPT_TERMINAL: terminal = true; break;
		case OPT_LIST_OUTPUTS: list_outputs = true; break;
		case OPT_XWAYLAND: xwayland = true; break;
		case OPT_FRAME_TRACE: trace_path = optarg; break;
		case OPT_ANIMATION_MS:
			number = parse_range(optarg, 0, 2000);
			if (number < 0) {
				goto invalid_effect;
			}
			overrides.fields |= OVERRIDE_DURATION;
			overrides.duration_ms = (unsigned int)number;
			break;
		case OPT_NO_ANIMATIONS:
			overrides.fields |= OVERRIDE_DURATION;
			overrides.duration_ms = 0;
			break;
		case OPT_ANIMATION_CURVE:
			if (!animation_parse_curve(optarg, &overrides.curve)) {
				goto invalid_effect;
			}
			overrides.fields |= OVERRIDE_CURVE;
			break;
		case OPT_WINDOW_ANIMATION:
			if (!animation_parse_style(optarg, &overrides.style)) {
				goto invalid_effect;
			}
			overrides.fields |= OVERRIDE_WINDOW_STYLE;
			break;
		case OPT_NO_DECORATIONS: overrides.fields |= OVERRIDE_DECORATIONS; break;
		case OPT_NO_SHADOWS: overrides.fields |= OVERRIDE_SHADOWS; break;
		case OPT_INACTIVE_OPACITY:
			overrides.inactive_opacity = parse_opacity(optarg);
			if (overrides.inactive_opacity < 0) {
				goto invalid_effect;
			}
			overrides.fields |= OVERRIDE_OPACITY;
			break;
		case OPT_BLUR: overrides.fields |= OVERRIDE_BLUR; break;
		case OPT_BLUR_RADIUS:
			overrides.blur_radius = parse_range(optarg, 1, 30);
			if (overrides.blur_radius < 0) {
				goto invalid_effect;
			}
			overrides.fields |= OVERRIDE_BLUR_RADIUS;
			break;
		case OPT_BLUR_PASSES:
			overrides.blur_passes = parse_range(optarg, 1, 4);
			if (overrides.blur_passes < 0) {
				goto invalid_effect;
			}
			overrides.fields |= OVERRIDE_BLUR_PASSES;
			break;
		case OPT_BLUR_STRENGTH:
			overrides.blur_strength = parse_opacity(optarg);
			if (overrides.blur_strength < 0) {
				goto invalid_effect;
			}
			overrides.fields |= OVERRIDE_BLUR_STRENGTH;
			break;
		case 'v': verbosity = WLR_DEBUG; break;
		case 'h': usage(stdout, argv[0]); return EXIT_SUCCESS;
		case 'V': puts("opossumWM " OPOSSUMWM_VERSION); return EXIT_SUCCESS;
		default: usage(stderr, argv[0]); return EXIT_FAILURE;
		}
	}
	if (optind < argc || (tty && (nested || outputs_set)) ||
			check_config + doctor + launcher + terminal + list_outputs > 1) {
		usage(stderr, argv[0]);
		return EXIT_FAILURE;
	}
	wlr_log_init(verbosity, NULL);
	if (list_outputs) {
		execl(OPOSSUMWM_LIBEXECDIR "/opossumwm-outputs", "opossumwm-outputs", (char *)NULL);
		wlr_log_errno(WLR_ERROR, "Could not start monitor discovery. Reinstall the opossumwm package");
		return EXIT_FAILURE;
	}
	if (launcher || terminal) {
		return (launcher ? desktop_launcher(NULL, true) : desktop_terminal(NULL, true)) ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	const char *parent = getenv("WAYLAND_DISPLAY");
	bool wayland_parent = (parent != NULL && *parent != '\0') || getenv("WAYLAND_SOCKET") != NULL;
	const char *x11_display = getenv("DISPLAY");
	bool x11_parent = x11_display != NULL && *x11_display != '\0';
	if (!check_config && !doctor) {
		if (!tty && !nested && !outputs_set && !wayland_parent && !x11_parent && desktop_on_vt()) {
			tty = true;
			desktop = true;
		}
		if (!tty && !wayland_parent) {
			fputs("A nested session needs a Wayland desktop. For direct login, run opossumwm-session from a local Linux VT.\n", stderr);
			return EXIT_FAILURE;
		}
		if (tty && (wayland_parent || x11_parent)) {
			fputs("Run --tty from an active Linux virtual terminal outside a graphical session.\n", stderr);
			return EXIT_FAILURE;
		}
	}

	char *default_path = explicit_config == NULL ? config_user_path("opossumwm/config.toml") : NULL;
	struct server server = {
		.nested = !tty,
		.config_path = explicit_config != NULL ? explicit_config : default_path,
		.config_optional = explicit_config == NULL,
		.effect_overrides = overrides,
	};
	if (server.config_optional && !check_config && !doctor) {
		config_write_example(default_path);
	}
	bool valid = config_load(&server.config, server.config_path, server.config_optional);
	if (doctor) {
		bool ready = desktop_doctor(server.config_path, valid ? &server.config : NULL);
		if (valid) {
			config_finish(&server.config);
		}
		free(default_path);
		return ready ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (!valid) {
		free(default_path);
		return EXIT_FAILURE;
	}
	if (check_config) {
		puts("Configuration is valid.");
		config_finish(&server.config);
		free(default_path);
		return EXIT_SUCCESS;
	}
	config_apply_overrides(&server.config, &overrides);
	server.display = wl_display_create();
	if (server.display == NULL) {
		wlr_log(WLR_ERROR, "Could not create the Wayland server");
		config_finish(&server.config);
		free(default_path);
		return EXIT_FAILURE;
	}
	struct wl_event_loop *loop = wl_display_get_event_loop(server.display);
	struct wl_event_source *signals[] = {
		wl_event_loop_add_signal(loop, SIGINT, terminate, server.display),
		wl_event_loop_add_signal(loop, SIGTERM, terminate, server.display),
		wl_event_loop_add_signal(loop, SIGCHLD, reap_children, NULL),
		wl_event_loop_add_signal(loop, SIGHUP, reload, &server),
	};

	int result = EXIT_FAILURE;
	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); ++i) {
		if (signals[i] == NULL) {
			wlr_log_errno(WLR_ERROR, "Could not register signal handlers");
			goto cleanup;
		}
	}
	if (!setup(&server, loop)) {
		goto cleanup;
	}
	config_watch_refresh(&server);
	if (trace_path != NULL && !open_frame_trace(&server, trace_path)) {
		goto cleanup;
	}
	const char *socket = wl_display_add_socket_auto(server.display);
	if (socket == NULL) {
		wlr_log_errno(WLR_ERROR, "Could not create a Wayland socket; check XDG_RUNTIME_DIR");
		goto cleanup;
	}
	if (!wlr_backend_start(server.backend)) {
		wlr_log(WLR_ERROR, "Could not start the display backend");
		goto cleanup;
	}
	if (server.nested) {
		for (int i = 0; i < outputs; i++) {
			if (wlr_wl_output_create(server.backend) == NULL ||
					wl_list_length(&server.outputs) != i + 1) {
				wlr_log(WLR_ERROR, "Could not open nested output %d", i + 1);
				goto cleanup;
			}
		}
	}
	if (setenv("WAYLAND_DISPLAY", socket, 1) != 0 ||
			unsetenv("WAYLAND_SOCKET") != 0 || unsetenv("DISPLAY") != 0 ||
			setenv("XDG_SESSION_TYPE", "wayland", 1) != 0 ||
			setenv("XDG_CURRENT_DESKTOP", "opossumwm", 1) != 0) {
		wlr_log_errno(WLR_ERROR, "Could not set the client environment");
		goto cleanup;
	}
	if (xwayland && !view_enable_xwayland(&server)) {
		goto cleanup;
	}
	if (!xwayland && tty && desktop) {
		if (!desktop_has_xwayland()) {
			wlr_log(WLR_ERROR, "XWayland is missing; Steam cannot connect to X. Install xorg-xwayland.");
		} else if (!view_enable_xwayland(&server)) {
			wlr_log(WLR_ERROR, "Could not start XWayland; Steam cannot connect to X. Run opossumwm --doctor.");
		}
	}

	printf("WAYLAND_DISPLAY=%s\n", socket);
	fflush(stdout);
	if (startup != NULL) {
		server_shell(startup);
	} else if (desktop && !desktop_start(&server.config, server.nested)) {
		goto cleanup;
	}
	wl_display_run(server.display);
	result = server.backend_lost ? EXIT_FAILURE : EXIT_SUCCESS;

cleanup:
	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); ++i) {
		if (signals[i] != NULL) {
			wl_event_source_remove(signals[i]);
		}
	}
	finish(&server);
	if (server.frame_trace != NULL) {
		bool write_failed = ferror(server.frame_trace) != 0;
		if (fclose(server.frame_trace) != 0 || write_failed) {
			wlr_log(WLR_ERROR, "Could not finish writing frame trace %s", trace_path);
			result = EXIT_FAILURE;
		}
	}
	config_finish(&server.config);
	free(default_path);
	return result;

invalid_effect:
	fprintf(stderr, "Invalid value for --%s. See --help.\n", options[index].name);
	return EXIT_FAILURE;
}
