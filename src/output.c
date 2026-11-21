/* SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include <time.h>
#include <wlr/backend.h>
#include <wlr/backend/wayland.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include "scene.h"
#include <wlr/util/log.h>
#include "server.h"

struct output {
	struct wl_list link;
	struct server *server;
	struct wlr_output *device;
	struct wlr_scene_output *scene_output;
	struct wlr_scene_rect *background;
	struct wl_listener frame;
	struct wl_listener request_state;
	struct wl_listener destroy;
};

static void handle_frame(struct wl_listener *listener, void *data) {
	(void)data;
	struct output *output = wl_container_of(listener, output, frame);
	if (output->background != NULL) {
		int width, height;
		wlr_output_effective_resolution(output->device, &width, &height);
		wlr_scene_rect_set_size(output->background, width, height);
		wlr_scene_node_set_position(&output->background->node, output->scene_output->x, output->scene_output->y);
	}

	struct timespec now;
	bool have_time = clock_gettime(CLOCK_MONOTONIC, &now) == 0;
	uint64_t timestamp = have_time ? animation_time(&now) : 0;
	bool active = view_effects_frame(output->server, output->device, timestamp);
	active |= effects_frame(output->server, output->device, timestamp);

	if (!wlr_scene_output_commit(output->scene_output, NULL)) {
		wlr_log(WLR_ERROR, "Unable to commit a frame on %s", output->device->name);
	} else if (have_time) {
		wlr_scene_output_send_frame_done(output->scene_output, &now);
	}
	if (active) {
		effects_schedule(output->device);
	}
}

static void handle_request_state(struct wl_listener *listener, void *data) {
	struct output *output = wl_container_of(listener, output, request_state);
	const struct wlr_output_event_request_state *event = data;
	if (!wlr_output_commit_state(output->device, event->state)) {
		wlr_log(WLR_ERROR, "Unable to apply the requested state on %s", output->device->name);
		return;
	}
	input_refresh_pointer(output->server);
}

static void handle_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct output *output = wl_container_of(listener, output, destroy);
	struct server *server = output->server;
	wl_list_remove(&output->frame.link);
	wl_list_remove(&output->request_state.link);
	wl_list_remove(&output->destroy.link);
	wl_list_remove(&output->link);
	view_output_removed(server, output->device);
	if (output->background != NULL) {
		wlr_scene_node_destroy(&output->background->node);
	}
	free(output);
	if (server->nested && !server->stopping && wl_list_empty(&server->outputs)) {
		wl_display_terminate(server->display);
	}
}

static bool set_enabled(struct wlr_output *device, bool enabled) {
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, enabled);
	struct wlr_output_mode *mode = enabled ? wlr_output_preferred_mode(device) : NULL;
	if (mode != NULL) {
		wlr_output_state_set_mode(&state, mode);
	} else if (enabled && wlr_output_is_wl(device)) {
		/* wlroots uses our first buffer for the initial parent configure. A
		 * modest starting size fits common tiled and kiosk host outputs. */
		wlr_output_state_set_custom_mode(&state, 800, 560, 0);
	}
	bool committed = wlr_output_commit_state(device, &state);
	wlr_output_state_finish(&state);
	return committed;
}

static void handle_new_output(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, new_output);
	struct wlr_output *device = data;
	struct output *output = calloc(1, sizeof(*output));
	if (output == NULL) {
		wlr_log_errno(WLR_ERROR, "Could not allocate output state for %s", device->name);
		return;
	}
	output->server = server;
	output->device = device;

	if (server->nested) {
		wlr_wl_output_set_title(device, "opossumWM");
		wlr_wl_output_set_app_id(device, "opossumwm");
	}
	if (!wlr_output_init_render(device, server->allocator, server->renderer) ||
			!set_enabled(device, true)) {
		wlr_log(WLR_ERROR, "Could not enable output %s", device->name);
		free(output);
		return;
	}

	output->scene_output = wlr_scene_output_create(server->scene, device);
	struct wlr_output_layout_output *layout_output = output->scene_output == NULL ?
		NULL : wlr_output_layout_add_auto(server->output_layout, device);
	if (layout_output == NULL) {
		wlr_log(WLR_ERROR, "Could not add output %s to the scene", device->name);
		if (output->scene_output != NULL) {
			wlr_scene_output_destroy(output->scene_output);
		}
		if (!set_enabled(device, false)) {
			wlr_log(WLR_ERROR, "Could not disable output %s after setup failed", device->name);
		}
		free(output);
		return;
	}
	wlr_scene_output_layout_add_output(server->scene_layout, layout_output, output->scene_output);
	if (server->effects.decorations) {
		const float background[4] = {0.055f, 0.074f, 0.105f, 1};
		output->background = wlr_scene_rect_create(&server->scene->tree, 0, 0, background);
		if (output->background != NULL) {
			wlr_scene_node_lower_to_bottom(&output->background->node);
		}
	}
	wl_list_insert(&server->outputs, &output->link);
	listen_for(&device->events.frame, &output->frame, handle_frame);
	listen_for(&device->events.request_state, &output->request_state, handle_request_state);
	listen_for(&device->events.destroy, &output->destroy, handle_destroy);
	wlr_log(WLR_INFO, "Enabled output %s (%dx%d)", device->name, device->width, device->height);
	wlr_output_schedule_frame(device);
}

bool output_init(struct server *server) {
	wl_list_init(&server->outputs);
	server->output_layout = wlr_output_layout_create(server->display);
	server->scene = wlr_scene_create();
	if (server->output_layout != NULL && server->scene != NULL) {
		server->scene_layout = wlr_scene_attach_output_layout(server->scene, server->output_layout);
	}
	if (server->scene_layout == NULL) {
		wlr_log(WLR_ERROR, "Could not create the output layout and render scene");
		return false;
	}
	if (!effects_init(server)) {
		return false;
	}
	listen_for(&server->backend->events.new_output, &server->new_output, handle_new_output);
	return true;
}

void output_finish(struct server *server) {
	if (server->scene != NULL) {
		effects_finish(server);
		wlr_scene_node_destroy(&server->scene->tree.node);
	}
	if (server->output_layout != NULL) {
		wlr_output_layout_destroy(server->output_layout);
	}
}
