/* SPDX-License-Identifier: MIT */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>
#include "xdg-output-client-protocol.h"

enum { MAX_OUTPUTS = 32, MAX_MODES = 128 };
struct mode { int width, height, refresh; uint32_t flags; };
struct output {
	struct wl_output *proxy;
	struct zxdg_output_v1 *logical;
	char *name, *description;
	int x, y, width, height, scale, transform;
	struct mode modes[MAX_MODES];
	size_t count;
};
struct state {
	struct zxdg_output_manager_v1 *manager;
	struct output outputs[MAX_OUTPUTS];
	size_t count;
};

static void geometry(void *data, struct wl_output *proxy, int32_t x, int32_t y,
		int32_t mmw, int32_t mmh, int32_t subpixel, const char *make, const char *model, int32_t transform) {
	(void)proxy; (void)mmw; (void)mmh; (void)subpixel; (void)make; (void)model;
	struct output *out = data;
	out->x = x; out->y = y; out->transform = transform;
}
static void mode(void *data, struct wl_output *proxy, uint32_t flags, int32_t w, int32_t h, int32_t refresh) {
	(void)proxy;
	struct output *out = data;
	if (out->count < MAX_MODES) { out->modes[out->count++] = (struct mode){w, h, refresh, flags}; }
}
static void done(void *data, struct wl_output *proxy) { (void)data; (void)proxy; }
static void scale(void *data, struct wl_output *proxy, int32_t value) {
	(void)proxy; ((struct output *)data)->scale = value;
}
static void name(void *data, struct wl_output *proxy, const char *value) {
	(void)proxy; struct output *out = data; free(out->name); out->name = strdup(value);
}
static void description(void *data, struct wl_output *proxy, const char *value) {
	(void)proxy; struct output *out = data; free(out->description); out->description = strdup(value);
}
static const struct wl_output_listener output_listener = {
	.geometry = geometry, .mode = mode, .done = done, .scale = scale, .name = name, .description = description,
};
static void position(void *data, struct zxdg_output_v1 *proxy, int32_t x, int32_t y) {
	(void)proxy; struct output *out = data; out->x = x; out->y = y;
}
static void size(void *data, struct zxdg_output_v1 *proxy, int32_t w, int32_t h) {
	(void)proxy; struct output *out = data; out->width = w; out->height = h;
}
static void logical_done(void *data, struct zxdg_output_v1 *proxy) { (void)data; (void)proxy; }
static void logical_name(void *data, struct zxdg_output_v1 *proxy, const char *value) {
	(void)proxy; name(data, NULL, value);
}
static void logical_description(void *data, struct zxdg_output_v1 *proxy, const char *value) {
	(void)proxy; description(data, NULL, value);
}
static const struct zxdg_output_v1_listener logical_listener = {
	.logical_position = position, .logical_size = size, .done = logical_done,
	.name = logical_name, .description = logical_description,
};
static void global(void *data, struct wl_registry *registry, uint32_t id, const char *interface, uint32_t version) {
	struct state *state = data;
	if (strcmp(interface, wl_output_interface.name) == 0 && state->count < MAX_OUTPUTS) {
		struct output *out = &state->outputs[state->count++];
		out->scale = 1;
		out->proxy = wl_registry_bind(registry, id, &wl_output_interface, version < 4 ? version : 4);
		wl_output_add_listener(out->proxy, &output_listener, out);
	} else if (strcmp(interface, zxdg_output_manager_v1_interface.name) == 0) {
		state->manager = wl_registry_bind(registry, id, &zxdg_output_manager_v1_interface, version < 3 ? version : 3);
	}
}
static void removed(void *data, struct wl_registry *registry, uint32_t id) { (void)data; (void)registry; (void)id; }
static const struct wl_registry_listener registry_listener = {.global = global, .global_remove = removed};

static void quoted(const char *text) {
	putchar('"');
	for (const unsigned char *c = (const unsigned char *)text; *c; ++c) {
		if (*c == '"' || *c == '\\') { putchar('\\'); }
		if (*c >= 32 && *c != 127) { putchar(*c); }
	}
	putchar('"');
}
int main(void) {
	struct wl_display *display = wl_display_connect(NULL);
	if (display == NULL) { fputs("Cannot connect to Wayland. Run --list-outputs inside opossumWM.\n", stderr); return EXIT_FAILURE; }
	struct state state = {0};
	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &registry_listener, &state);
	bool ok = wl_display_roundtrip(display) >= 0;
	for (size_t i = 0; ok && state.manager != NULL && i < state.count; ++i) {
		struct output *out = &state.outputs[i];
		out->logical = zxdg_output_manager_v1_get_xdg_output(state.manager, out->proxy);
		zxdg_output_v1_add_listener(out->logical, &logical_listener, out);
	}
	ok = ok && wl_display_roundtrip(display) >= 0 && wl_display_roundtrip(display) >= 0;
	if (ok) {
		puts("# Connected monitors. Copy the desired sections into config.toml.");
		for (size_t i = 0; i < state.count; ++i) {
			struct output *out = &state.outputs[i];
			if (out->name == NULL) { continue; }
			printf("\n# "); quoted(out->description != NULL ? out->description : out->name); putchar('\n');
			const struct mode *current = NULL;
			for (size_t j = 0; j < out->count; ++j) {
				const struct mode *m = &out->modes[j];
				printf("# %dx%d@%.3f%s%s\n", m->width, m->height, m->refresh / 1000.0,
					(m->flags & WL_OUTPUT_MODE_CURRENT) ? " current" : "",
					(m->flags & WL_OUTPUT_MODE_PREFERRED) ? " preferred" : "");
				if (m->flags & WL_OUTPUT_MODE_CURRENT) { current = m; }
			}
			printf("[outputs."); quoted(out->name); puts("]");
			if (current != NULL && current->refresh > 0) {
				printf("mode = \"%dx%d@%.3f\"\n", current->width, current->height, current->refresh / 1000.0);
			} else { puts("mode = \"preferred\""); }
			double factor = out->scale;
			if (current != NULL && out->width > 0) {
				int pixels = out->transform % 2 ? current->height : current->width;
				factor = (double)pixels / out->width;
			}
			printf("scale = %.3f\nx = %d\ny = %d\n", factor, out->x, out->y);
			if (out->transform > 0 && out->transform < 4) { printf("rotation = %d\n", out->transform * 90); }
			else if (out->transform >= 4) { puts("# Reflected outputs cannot be represented in this config."); }
		}
	}
	for (size_t i = 0; i < state.count; ++i) {
		struct output *out = &state.outputs[i];
		if (out->logical != NULL) { zxdg_output_v1_destroy(out->logical); }
		wl_output_destroy(out->proxy); free(out->name); free(out->description);
	}
	if (state.manager != NULL) { zxdg_output_manager_v1_destroy(state.manager); }
	wl_registry_destroy(registry); wl_display_disconnect(display);
	return ok && state.count > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
