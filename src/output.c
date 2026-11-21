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

static void update_background(struct output *output) {
	if (output->background == NULL) {
		return;
	}
	const struct effect_options *options = &output->server->config.effects;
	const float *color = options->background;
	wlr_scene_rect_set_color(output->background, (float[4]){
		color[0] * color[3], color[1] * color[3], color[2] * color[3], color[3],
	});
	wlr_scene_node_set_enabled(&output->background->node, options->background_enabled);
}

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

static struct wlr_output_mode *configured_mode(struct wlr_output *device,
		const struct output_rule *rule) {
	struct wlr_output_mode *mode, *best = NULL;
	wl_list_for_each(mode, &device->modes, link) {
		if (mode->width == rule->width && mode->height == rule->height &&
				(rule->refresh_mhz == 0 || mode->refresh == rule->refresh_mhz) &&
				(best == NULL || mode->refresh > best->refresh)) {
			best = mode;
		}
	}
	return best;
}

static bool set_enabled(struct wlr_output *device, bool enabled, const struct output_rule *rule) {
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, enabled);
	struct wlr_output_mode *mode = enabled ? wlr_output_preferred_mode(device) : NULL;
	bool custom = enabled && wlr_output_is_wl(device);
	if (enabled && rule != NULL && rule->width != 0 && !custom) {
		struct wlr_output_mode *selected = configured_mode(device, rule);
		if (selected != NULL) {
			mode = selected;
		} else {
			wlr_log(WLR_ERROR, "%s does not advertise the configured mode. Using its preferred mode.",
				device->name);
		}
	}
	if (custom) {
		/* A nested output can start at the requested size. The parent controls timing. */
		int width = rule != NULL && rule->width != 0 ? rule->width : 800;
		int height = rule != NULL && rule->height != 0 ? rule->height : 560;
		wlr_output_state_set_custom_mode(&state, width, height, 0);
	} else if (mode != NULL) {
		wlr_output_state_set_mode(&state, mode);
	}
	if (enabled && rule != NULL && rule->scale != 0) {
		wlr_output_state_set_scale(&state, rule->scale);
	}
	bool committed = wlr_output_commit_state(device, &state);
	wlr_output_state_finish(&state);
	return committed;
}

static struct wlr_output_layout_output *place_output(struct server *server,
		struct wlr_output *device, const struct output_rule *rule) {
	if (rule != NULL && rule->positioned) {
		return wlr_output_layout_add(server->output_layout, device, rule->x, rule->y);
	}
	return wlr_output_layout_add_auto(server->output_layout, device);
}

void output_update_config(struct server *server, const struct config *previous) {
	struct output *output;
	wl_list_for_each(output, &server->outputs, link) {
		const char *name = output->device->name;
		const struct output_rule *before = config_output(previous, name);
		const struct output_rule *after = config_output(&server->config, name);
		bool old_positioned = before != NULL && before->positioned;
		bool new_positioned = after != NULL && after->positioned;
		if (old_positioned != new_positioned || (new_positioned &&
				(before->x != after->x || before->y != after->y))) {
			place_output(server, output->device, after);
		}
		struct output_rule empty = {0};
		before = before != NULL ? before : &empty;
		after = after != NULL ? after : &empty;
		if (before->width != after->width || before->height != after->height ||
				before->refresh_mhz != after->refresh_mhz || before->scale != after->scale) {
			wlr_log(WLR_INFO, "New mode and scale settings for %s will apply when it is reopened", name);
		}
		update_background(output);
	}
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
	if (!wlr_output_init_render(device, server->allocator, server->renderer)) {
		wlr_log(WLR_ERROR, "Could not initialize rendering on %s", device->name);
		free(output);
		return;
	}
	const struct output_rule *rule = config_output(&server->config, device->name);
	if (!set_enabled(device, true, rule) &&
			(rule == NULL || !set_enabled(device, true, NULL))) {
		wlr_log(WLR_ERROR, "Could not enable output %s", device->name);
		free(output);
		return;
	}

	output->scene_output = wlr_scene_output_create(server->scene, device);
	struct wlr_output_layout_output *layout_output = output->scene_output == NULL ?
		NULL : place_output(server, device, rule);
	if (layout_output == NULL) {
		wlr_log(WLR_ERROR, "Could not add output %s to the scene", device->name);
		if (output->scene_output != NULL) {
			wlr_scene_output_destroy(output->scene_output);
		}
		if (!set_enabled(device, false, NULL)) {
			wlr_log(WLR_ERROR, "Could not disable output %s after setup failed", device->name);
		}
		free(output);
		return;
	}
	wlr_scene_output_layout_add_output(server->scene_layout, layout_output, output->scene_output);
	const float transparent[4] = {0};
	output->background = wlr_scene_rect_create(&server->scene->tree, 0, 0, transparent);
	if (output->background != NULL) {
		wlr_scene_node_lower_to_bottom(&output->background->node);
		update_background(output);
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
