/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <getopt.h>
#include <math.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <wlr/backend.h>
#include <wlr/backend/wayland.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/util/log.h>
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
			!wlr_compositor_create(server->display, 6, server->renderer) ||
			!wlr_subcompositor_create(server->display) ||
			!wlr_data_device_manager_create(server->display)) {
		wlr_log(WLR_ERROR, "Could not initialize the Wayland core protocols");
		return false;
	}
	return output_init(server) && input_init(server) && view_init(server);
}

static void finish(struct server *server) {
	server->stopping = true;
	wl_display_destroy_clients(server->display);
	if (server->backend != NULL) {
		wlr_backend_destroy(server->backend);
	}
	view_finish(server);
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

static bool parse_curve(const char *value, enum animation_curve *curve) {
	static const char *const names[] = {"ease-out", "linear", "spring", "bounce"};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
		if (strcmp(names[i], value) == 0) {
			*curve = (enum animation_curve)i;
			return true;
		}
	}
	return false;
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
};

static void usage(FILE *stream, const char *program) {
	fprintf(stream, "Usage: %s [--nested | --tty] [--outputs N] [--startup COMMAND] [OPTIONS]\n", program);
	fputs("  --nested, -n       Run inside an existing Wayland session (default)\n"
		"  --tty, -t          Start a direct DRM/libinput session from a Linux VT\n"
		"  --outputs N        Open 1 to 8 nested output windows\n"
		"  --startup, -s      Run a shell command on the new Wayland display\n"
		"  --animation-ms N   Duration from 0 to 2000 ms (default 180)\n"
		"  --no-animations   Disable animations\n"
		"  --animation-curve ease-out|linear|spring|bounce\n"
		"  --window-animation slide|fade  Opening and closing style\n"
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
		{"outputs", required_argument, NULL, 'o'},
		{"startup", required_argument, NULL, 's'},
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
	bool nested = false, tty = false;
	char *startup = NULL;
	int outputs = 1;
	bool outputs_set = false;
	enum wlr_log_importance verbosity = WLR_INFO;
	struct effect_options effects = effects_default_options();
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
		case 'o':
			if (optarg[0] < '1' || optarg[0] > '8' || optarg[1] != '\0') {
				fputs("--outputs expects a number from 1 to 8.\n", stderr);
				return EXIT_FAILURE;
			}
			outputs = optarg[0] - '0';
			outputs_set = true;
			break;
		case 's': startup = optarg; break;
		case OPT_ANIMATION_MS:
			number = parse_range(optarg, 0, 2000);
			if (number < 0) {
				goto invalid_effect;
			}
			effects.milliseconds = (unsigned int)number;
			break;
		case OPT_NO_ANIMATIONS: effects.milliseconds = 0; break;
		case OPT_ANIMATION_CURVE:
			if (!parse_curve(optarg, &effects.curve)) {
				goto invalid_effect;
			}
			break;
		case OPT_WINDOW_ANIMATION:
			if (strcmp(optarg, "slide") != 0 && strcmp(optarg, "fade") != 0) {
				goto invalid_effect;
			}
			effects.slide = strcmp(optarg, "slide") == 0;
			break;
		case OPT_NO_DECORATIONS: effects.decorations = false; break;
		case OPT_NO_SHADOWS: effects.shadows = false; break;
		case OPT_INACTIVE_OPACITY:
			effects.inactive_opacity = parse_opacity(optarg);
			if (effects.inactive_opacity < 0) {
				goto invalid_effect;
			}
			break;
		case OPT_BLUR: effects.blur = true; break;
		case OPT_BLUR_RADIUS:
			effects.blur_radius = parse_range(optarg, 1, 30);
			if (effects.blur_radius < 0) {
				goto invalid_effect;
			}
			break;
		case OPT_BLUR_PASSES:
			effects.blur_passes = parse_range(optarg, 1, 4);
			if (effects.blur_passes < 0) {
				goto invalid_effect;
			}
			break;
		case OPT_BLUR_STRENGTH:
			effects.blur_strength = parse_opacity(optarg);
			if (effects.blur_strength < 0) {
				goto invalid_effect;
			}
			break;
		case 'v': verbosity = WLR_DEBUG; break;
		case 'h': usage(stdout, argv[0]); return EXIT_SUCCESS;
		case 'V': puts("opossumWM " OPOSSUMWM_VERSION); return EXIT_SUCCESS;
		default: usage(stderr, argv[0]); return EXIT_FAILURE;
		}
	}
	if (optind < argc || (tty && (nested || outputs_set))) {
		usage(stderr, argv[0]);
		return EXIT_FAILURE;
	}
	const char *parent = getenv("WAYLAND_DISPLAY");
	if (!tty && (parent == NULL || parent[0] == '\0') && getenv("WAYLAND_SOCKET") == NULL) {
		fputs("opossumWM needs a parent Wayland session. Use --tty for a direct session.\n",
			stderr);
		return EXIT_FAILURE;
	}
	if (tty && ((parent != NULL && parent[0] != '\0') || getenv("WAYLAND_SOCKET") != NULL ||
			getenv("DISPLAY") != NULL)) {
		fputs("Run --tty from an active Linux virtual terminal outside a graphical session.\n",
			stderr);
		return EXIT_FAILURE;
	}

	wlr_log_init(verbosity, NULL);
	struct server server = {
		.nested = !tty,
		.display = wl_display_create(),
		.effects = effects,
	};
	if (server.display == NULL) {
		wlr_log(WLR_ERROR, "Could not create the Wayland server");
		return EXIT_FAILURE;
	}
	struct wl_event_loop *loop = wl_display_get_event_loop(server.display);
	struct wl_event_source *signals[] = {
		wl_event_loop_add_signal(loop, SIGINT, terminate, server.display),
		wl_event_loop_add_signal(loop, SIGTERM, terminate, server.display),
		wl_event_loop_add_signal(loop, SIGCHLD, reap_children, NULL),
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
			setenv("XDG_SESSION_TYPE", "wayland", 1) != 0) {
		wlr_log_errno(WLR_ERROR, "Could not set the client environment");
		goto cleanup;
	}

	printf("WAYLAND_DISPLAY=%s\n", socket);
	fflush(stdout);
	if (startup != NULL) {
		char *const command[] = {"/bin/sh", "-c", startup, NULL};
		server_spawn(command);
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
	return result;

invalid_effect:
	fprintf(stderr, "Invalid value for --%s. See --help.\n", options[index].name);
	return EXIT_FAILURE;
}
