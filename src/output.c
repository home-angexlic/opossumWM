/* SPDX-License-Identifier: MIT */
#include <inttypes.h>
#include <stdlib.h>
#include <time.h>
#include <wlr/backend.h>
#include <wlr/backend/wayland.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include "scene.h"
#include <wlr/util/log.h>
#include "output.h"

void output_begin_lock(struct server *server) {
	struct output *output;
	wl_list_for_each(output, &server->outputs, link) {
		output->lock_waiting = true;
		output->lock_submitted = false;
		effects_schedule(output->device);
	}
}

bool output_lock_presented(struct server *server) {
	struct output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->device->enabled && output->lock_waiting) {
			return false;
		}
	}
	return true;
}

static void handle_present(struct wl_listener *listener, void *data) {
	struct output *output = wl_container_of(listener, output, present);
	const struct wlr_output_event_present *event = data;
	if (output->server->frame_trace != NULL) {
		uint64_t timestamp = event->presented ? animation_time(&event->when) : animation_now();
		fprintf(output->server->frame_trace, "present\t%s\t%" PRIu32 "\t%" PRIu64 "\t0\t%s\n",
			output->device->name, event->commit_seq, timestamp,
			event->presented ? "presented" : "discarded");
	}
	if (!output->server->locked || !output->lock_waiting || !output->lock_submitted ||
			(uint32_t)(event->commit_seq - output->lock_commit_seq) >= UINT32_C(0x80000000)) {
		return;
	}
	if (event->presented) {
		output->lock_waiting = false;
		lock_maybe_ack(output->server);
	} else {
		output->lock_submitted = false;
		effects_schedule(output->device);
	}
}

struct output *output_find(struct server *server, struct wlr_output *device) {
	struct output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->device == device) {
			return output;
		}
	}
	return NULL;
}

void output_usable_box(struct server *server, struct wlr_output *device, struct wlr_box *box) {
	struct output *output = output_find(server, device);
	if (output != NULL && output->usable_set) {
		*box = output->usable;
	} else {
		wlr_output_layout_get_box(server->output_layout, device, box);
	}
}

void output_set_usable_box(struct server *server, struct wlr_output *device, struct wlr_box box) {
	struct output *output = output_find(server, device);
	if (output != NULL) {
		output->usable = box;
		output->usable_set = true;
	}
}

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

static void size_output_rect(struct output *output, struct wlr_scene_rect *rect) {
	if (rect != NULL) {
		int width, height;
		wlr_output_effective_resolution(output->device, &width, &height);
		wlr_scene_rect_set_size(rect, width, height);
		wlr_scene_node_set_position(&rect->node, output->scene_output->x, output->scene_output->y);
	}
}

static void handle_frame(struct wl_listener *listener, void *data) {
	(void)data;
	struct output *output = wl_container_of(listener, output, frame);
	struct server *server = output->server;
	struct timespec now;
	bool have_time = clock_gettime(CLOCK_MONOTONIC, &now) == 0;
	uint64_t timestamp = have_time ? animation_time(&now) : 0;
	uint32_t previous_commit = output->device->commit_seq;
	size_output_rect(output, output->background);
	bool active = false;
	if (server->locked) {
		size_output_rect(output, output->lock_blank);
		if (output->lock_waiting && !output->lock_submitted) {
			output->lock_commit_seq = output->device->commit_seq + 1;
			output->lock_submitted = true;
		}
	} else {
		view_apply_split_drag(output);
		active = view_effects_frame(server, output->device, timestamp);
		active |= layer_effects_frame(server, output->device, timestamp);
		active |= effects_frame(server, output->device, timestamp);
	}

	bool committed = wlr_scene_output_commit(output->scene_output, NULL);
	if (!committed) {
		wlr_log(WLR_ERROR, "Unable to commit a frame on %s", output->device->name);
		if (server->locked && output->lock_waiting) {
			output->lock_submitted = false;
		}
	} else if (have_time) {
		wlr_scene_output_send_frame_done(output->scene_output, &now);
	}
	if (active) {
		effects_schedule(output->device);
	}
	if (server->frame_trace != NULL && have_time) {
		uint64_t end = animation_now();
		if (end >= timestamp) {
			const char *result = !committed ? "error" :
				output->device->commit_seq != previous_commit ? "submitted" : "idle";
			fprintf(server->frame_trace, "frame\t%s\t%" PRIu32 "\t%" PRIu64 "\t%" PRIu64 "\t%s\n",
				output->device->name, output->device->commit_seq, timestamp, end - timestamp, result);
		}
	}
}

static void handle_request_state(struct wl_listener *listener, void *data) {
	struct output *output = wl_container_of(listener, output, request_state);
	const struct wlr_output_event_request_state *event = data;
	if (!wlr_output_commit_state(output->device, event->state)) {
		wlr_log(WLR_ERROR, "Unable to apply the requested state on %s", output->device->name);
		return;
	}
	wlr_output_schedule_frame(output->device);
	input_refresh_pointer(output->server);
}

static void handle_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct output *output = wl_container_of(listener, output, destroy);
	struct server *server = output->server;
	wl_list_remove(&output->frame.link);
	wl_list_remove(&output->present.link);
	wl_list_remove(&output->request_state.link);
	wl_list_remove(&output->destroy.link);
	wl_list_remove(&output->link);
	layer_output_removed(server, output->device);
	workspace_output_removed(output);
	view_output_removed(output);
	if (output->background != NULL) {
		wlr_scene_node_destroy(&output->background->node);
	}
	if (output->lock_blank != NULL) {
		wlr_scene_node_destroy(&output->lock_blank->node);
	}
	free(output);
	lock_maybe_ack(server);
	if (server->nested && !server->stopping && wl_list_empty(&server->outputs)) {
		wl_display_terminate(server->display);
	}
}

struct wlr_output_mode *output_configured_mode(struct wlr_output *device,
		const struct output_rule *rule) {
	struct wlr_output_mode *mode, *best = NULL;
	int tolerance = rule->refresh_rounded ? 500 : 0;
	wl_list_for_each(mode, &device->modes, link) {
		int difference = abs(mode->refresh - rule->refresh_mhz);
		if (mode->width == rule->width && mode->height == rule->height &&
				(rule->refresh_mhz == 0 || difference <= tolerance) &&
				(best == NULL || (rule->refresh_mhz == 0 ? mode->refresh > best->refresh :
					difference < abs(best->refresh - rule->refresh_mhz)))) {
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
		struct wlr_output_mode *selected = output_configured_mode(device, rule);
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
	if (enabled && rule != NULL) {
		if (rule->scale != 0) {
			wlr_output_state_set_scale(&state, rule->scale);
		}
		wlr_output_state_set_transform(&state, rule->transform);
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

void output_reload_mode_and_scale(struct output *output,
		const struct output_rule *before, const struct output_rule *after) {
	struct wlr_output *device = output->device;
	bool mode_changed = before->mode_set != after->mode_set || before->refresh_rounded != after->refresh_rounded ||
		before->width != after->width || before->height != after->height ||
		before->refresh_mhz != after->refresh_mhz;
	if (!device->enabled) {
		return;
	}

	struct wlr_output_state state;
	wlr_output_state_init(&state);
	if (wlr_output_is_wl(device)) {
		if (mode_changed) {
			wlr_log(WLR_INFO, "A nested output's initial size applies when %s is reopened", device->name);
		}
	} else if (after->mode_set) {
		struct wlr_output_mode *mode = after->width == 0 ?
			wlr_output_preferred_mode(device) : output_configured_mode(device, after);
		if (mode == NULL && after->width != 0) {
			wlr_log(WLR_ERROR, "%s does not advertise the requested mode. Keeping its current mode.", device->name);
		} else if (mode != NULL && mode != device->current_mode) {
			wlr_output_state_set_mode(&state, mode);
		}
	}
	float scale = after->scale == 0 ? 1 : after->scale;
	if (scale != device->scale) {
		wlr_output_state_set_scale(&state, scale);
	}
	if (after->transform != device->transform) {
		wlr_output_state_set_transform(&state, after->transform);
	}
	if (state.committed != 0) {
		/* Commit the new mode together with a rendered buffer. A mode-only
		 * commit can blank the old framebuffer and then leave an idle desktop
		 * without the repaint needed to light it again. Keep the existing
		 * output state if rendering, backend testing, or commit fails. */
		bool ready = wlr_scene_output_build_state(output->scene_output, &state, NULL);
		bool tested = ready && wlr_output_test_state(device, &state);
		bool committed = tested && wlr_output_commit_state(device, &state);
		if (!committed) {
			wlr_damage_ring_add_whole(&output->scene_output->damage_ring);
			wlr_log(WLR_ERROR, "Monitor update failed on %s (%s). Requested %dx%d@%.3f; keeping %dx%d@%.3f.",
				device->name, !ready ? "render" : !tested ? "backend test" : "commit",
				after->width, after->height, after->refresh_mhz / 1000.0,
				device->width, device->height, device->refresh / 1000.0);
		} else {
			wlr_log(WLR_INFO, "Applied monitor settings on %s: %dx%d@%.3f, scale %.3f",
				device->name, device->width, device->height, device->refresh / 1000.0, device->scale);
		}
		/* Also retry repaint after a failed transaction; the scene may have
		 * consumed damage while preparing a buffer for the rejected state. */
		wlr_output_schedule_frame(device);
	}
	wlr_output_state_finish(&state);
}

void output_update_config(struct server *server, const struct config *previous) {
	static const struct output_rule defaults = {0};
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
		output_reload_mode_and_scale(output, before != NULL ? before : &defaults,
			after != NULL ? after : &defaults);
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
	output->background = wlr_scene_rect_create(server->desktop_layer, 0, 0, transparent);
	if (output->background != NULL) {
		wlr_scene_node_lower_to_bottom(&output->background->node);
		update_background(output);
	}
	const float black[4] = {0, 0, 0, 1};
	output->lock_blank = wlr_scene_rect_create(server->lock_layer, 0, 0, black);
	if (output->lock_blank != NULL) {
		wlr_scene_node_lower_to_bottom(&output->lock_blank->node);
		size_output_rect(output, output->lock_blank);
	}
	output->lock_waiting = server->locked;
	wl_list_insert(&server->outputs, &output->link);
	workspace_output_added(output);
	view_schedule_layout(server);
	listen_for(&device->events.frame, &output->frame, handle_frame);
	listen_for(&device->events.present, &output->present, handle_present);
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
	server->desktop_layer = wlr_scene_tree_create(&server->scene->tree);
	if (server->desktop_layer == NULL) {
		return false;
	}
	server->shell_layers[0] = wlr_scene_tree_create(server->desktop_layer);
	server->shell_layers[1] = wlr_scene_tree_create(server->desktop_layer);
	if (server->shell_layers[0] == NULL || server->shell_layers[1] == NULL || !effects_init(server)) {
		return false;
	}
	server->shell_layers[2] = wlr_scene_tree_create(server->desktop_layer);
	server->fullscreen_layer = wlr_scene_tree_create(server->desktop_layer);
	server->shell_layers[3] = wlr_scene_tree_create(server->desktop_layer);
	if (server->shell_layers[2] == NULL || server->fullscreen_layer == NULL || server->shell_layers[3] == NULL) {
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
