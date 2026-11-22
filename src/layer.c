/* SPDX-License-Identifier: MIT */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include "scene.h"
#include "server.h"

struct layer_surface {
	struct server *server;
	struct wlr_layer_surface_v1 *surface;
	struct wlr_scene_tree *tree, *content;
	struct wl_list link;
	int width, height;
	int x, y, open_dx, open_dy, offset_x, offset_y;
	bool launcher;
	struct animation opening;
	float opacity;
	struct wl_listener map, unmap, commit, destroy, new_popup;
};

static int clamp(int64_t value, int minimum, int maximum) {
	return value < minimum ? minimum : value > maximum ? maximum : (int)value;
}

static void arrange_axis(int start, int length, int full_start, int full_length,
		uint32_t requested, bool near, bool far, int near_margin, int far_margin,
		int *position, int *size) {
	int full_end = full_start + full_length;
	int first = clamp((int64_t)start + (near ? near_margin : 0), full_start, full_end - 1);
	int last = clamp((int64_t)start + length - (far ? far_margin : 0), first + 1, full_end);
	int available = last - first;
	*size = requested == 0 ? available : clamp(requested, 1, available);
	if (near == far) {
		*position = first + (available - *size) / 2;
	} else {
		*position = near ? first : last - *size;
	}
}

static void reserve_edge(struct wlr_layer_surface_v1 *surface, struct wlr_box *usable) {
	const struct wlr_layer_surface_v1_state *state = &surface->current;
	int64_t zone = state->exclusive_zone;
	int space;
	switch (wlr_layer_surface_v1_get_exclusive_edge(surface)) {
	case WLR_EDGE_TOP:
		space = clamp(zone + state->margin.top, 0, usable->height - 1);
		usable->y += space;
		usable->height -= space;
		break;
	case WLR_EDGE_BOTTOM:
		usable->height -= clamp(zone + state->margin.bottom, 0, usable->height - 1);
		break;
	case WLR_EDGE_LEFT:
		space = clamp(zone + state->margin.left, 0, usable->width - 1);
		usable->x += space;
		usable->width -= space;
		break;
	case WLR_EDGE_RIGHT:
		usable->width -= clamp(zone + state->margin.right, 0, usable->width - 1);
		break;
	case WLR_EDGE_NONE:
		break;
	}
}

static void arrange_surface(struct layer_surface *layer, struct wlr_box full, struct wlr_box *usable) {
	struct wlr_layer_surface_v1 *surface = layer->surface;
	const struct wlr_layer_surface_v1_state *state = &surface->current;
	struct wlr_box bounds = state->exclusive_zone == -1 ? full : *usable;
	struct wlr_box box;
	arrange_axis(bounds.x, bounds.width, full.x, full.width, state->desired_width,
		state->anchor & WLR_EDGE_LEFT, state->anchor & WLR_EDGE_RIGHT,
		state->margin.left, state->margin.right, &box.x, &box.width);
	arrange_axis(bounds.y, bounds.height, full.y, full.height, state->desired_height,
		state->anchor & WLR_EDGE_TOP, state->anchor & WLR_EDGE_BOTTOM,
		state->margin.top, state->margin.bottom, &box.y, &box.height);
	layer->x = box.x;
	layer->y = box.y;
	wlr_scene_node_set_position(&layer->tree->node, box.x + layer->offset_x, box.y + layer->offset_y);
	if (box.width != layer->width || box.height != layer->height) {
		layer->width = box.width;
		layer->height = box.height;
		wlr_scene_subsurface_tree_set_clip(&layer->content->node,
			&(struct wlr_box){0, 0, box.width, box.height});
		wlr_layer_surface_v1_configure(surface, box.width, box.height);
	}
	if (surface->surface->mapped && state->exclusive_zone > 0) {
		reserve_edge(surface, usable);
	}
}

void layer_arrange(struct server *server) {
	if (server->new_layer_surface.notify == NULL) {
		return;
	}
	struct wlr_output_layout_output *layout_output;
	wl_list_for_each(layout_output, &server->output_layout->outputs, link) {
		struct wlr_output *output = layout_output->output;
		struct wlr_box full;
		wlr_output_layout_get_box(server->output_layout, output, &full);
		if (!output->enabled || wlr_box_empty(&full)) {
			continue;
		}
		struct wlr_box usable = full;
		/* Reserve space before positioning nonexclusive surfaces. */
		for (int exclusive = 1; exclusive >= 0; --exclusive) {
			for (int level = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY; level >= 0; --level) {
				struct layer_surface *layer;
				wl_list_for_each_reverse(layer, &server->layers, link) {
					struct wlr_layer_surface_v1 *surface = layer->surface;
					if (surface->output == output && surface->initialized &&
							(int)surface->current.layer == level &&
							(surface->current.exclusive_zone > 0) == (exclusive != 0)) {
						arrange_surface(layer, full, &usable);
					}
				}
			}
		}
		output_set_usable_box(server, output, usable);
	}
	layer_refresh_focus(server);
}

static struct wlr_layer_surface_v1 *layer_root(struct wlr_surface *surface) {
	while (surface != NULL) {
		surface = wlr_surface_get_root_surface(surface);
		struct wlr_xdg_surface *xdg = wlr_xdg_surface_try_from_wlr_surface(surface);
		if (xdg == NULL || xdg->role != WLR_XDG_SURFACE_ROLE_POPUP || xdg->popup == NULL) {
			return wlr_layer_surface_v1_try_from_wlr_surface(surface);
		}
		surface = xdg->popup->parent;
	}
	return NULL;
}

bool layer_popup_box(struct server *server, struct wlr_surface *surface, struct wlr_box *box) {
	struct wlr_layer_surface_v1 *root = layer_root(surface);
	if (root == NULL || root->data == NULL || root->output == NULL) {
		return false;
	}
	struct layer_surface *layer = root->data;
	int x, y;
	wlr_scene_node_coords(&layer->tree->node, &x, &y);
	wlr_output_layout_get_box(server->output_layout, root->output, box);
	box->x -= x;
	box->y -= y;
	return !wlr_box_empty(box);
}

static bool layer_can_focus(struct layer_surface *layer) {
	return layer != NULL && layer->surface->surface->mapped && layer->surface->output->enabled &&
		layer->surface->current.keyboard_interactive != ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE;
}

struct wlr_surface *layer_keyboard_surface(struct server *server) {
	return layer_can_focus(server->focused_layer) ? server->focused_layer->surface->surface : NULL;
}

static struct layer_surface *exclusive_layer(struct server *server) {
	struct layer_surface *layer, *best = NULL;
	wl_list_for_each(layer, &server->layers, link) {
		if (layer_can_focus(layer) && layer->surface->current.layer >= ZWLR_LAYER_SHELL_V1_LAYER_TOP &&
				layer->surface->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE &&
				(best == NULL || layer->surface->current.layer > best->surface->current.layer)) {
			best = layer;
		}
	}
	return best;
}

static void focus_layer(struct server *server, struct layer_surface *layer) {
	if (server->stopping || layer == server->focused_layer) {
		return;
	}
	if (layer != NULL && server->overview_selected != NULL) {
		view_overview_finish(server, false);
	}
	if (server->focused_layer == NULL) {
		view_focus(server, NULL);
	} else if (wlr_seat_keyboard_has_grab(server->seat)) {
		wlr_seat_keyboard_end_grab(server->seat);
	}
	server->focused_layer = layer;
	if (layer != NULL) {
		input_focus_surface(server, layer->surface->surface);
	} else if (!view_activate_pending(server)) {
		view_restore_focus(server);
	}
}

void layer_pointer_focus(struct server *server, struct wlr_surface *surface) {
	if (server->locked) {
		return;
	}
	struct layer_surface *exclusive = exclusive_layer(server);
	if (exclusive != NULL) {
		return;
	}
	struct wlr_layer_surface_v1 *root = layer_root(surface);
	if (root == NULL) {
		focus_layer(server, NULL);
	} else if (layer_can_focus(root->data)) {
		focus_layer(server, root->data);
	}
}

void layer_refresh_focus(struct server *server) {
	if (server->locked) {
		return;
	}
	struct layer_surface *exclusive = exclusive_layer(server);
	if (exclusive != NULL) {
		focus_layer(server, exclusive);
	} else if (!layer_can_focus(server->focused_layer)) {
		focus_layer(server, NULL);
	}
}

static void launcher_buffer_opacity(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
	(void)x;
	(void)y;
	wlr_scene_buffer_set_opacity(buffer, *(float *)data);
}

bool layer_effects_frame(struct server *server, struct wlr_output *output, uint64_t now) {
	bool active = false;
	struct layer_surface *layer;
	wl_list_for_each(layer, &server->layers, link) {
		if (layer->surface->output != output || layer->opening.duration == 0) {
			continue;
		}
		double progress = animation_progress(&layer->opening, now);
		layer->opacity = opacity_mix(0.18f, 1, progress);
		layer->offset_x = lround(layer->open_dx * (1 - progress));
		layer->offset_y = lround(layer->open_dy * (1 - progress));
		wlr_scene_node_set_position(&layer->tree->node, layer->x + layer->offset_x, layer->y + layer->offset_y);
		wlr_scene_node_for_each_buffer(&layer->content->node, launcher_buffer_opacity, &layer->opacity);
		active |= layer->opening.duration != 0;
	}
	return active;
}

static void handle_map(struct wl_listener *listener, void *data) {
	(void)data;
	struct layer_surface *layer = wl_container_of(listener, layer, map);
	if (layer->launcher) {
		const struct effect_options *effects = &layer->server->config.effects;
		const struct animation_settings *settings = effects_animation(effects, ANIM_LAUNCHER_OPEN);
		animation_start(&layer->opening, animation_now(), settings);
		layer->open_dx = layer->open_dy = 0;
		if (effects->launcher_open_custom && layer->opening.duration != 0) {
			animation_offset(settings, 0, 48, &layer->open_dx, &layer->open_dy);
		}
		layer->offset_x = layer->open_dx;
		layer->offset_y = layer->open_dy;
		wlr_scene_node_set_position(&layer->tree->node, layer->x + layer->offset_x, layer->y + layer->offset_y);
		layer->opacity = layer->opening.duration != 0 ? 0.18f : 1;
		wlr_scene_node_for_each_buffer(&layer->content->node, launcher_buffer_opacity, &layer->opacity);
		effects_schedule(layer->surface->output);
	}
	view_schedule_layout(layer->server);
}

static void handle_unmap(struct wl_listener *listener, void *data) {
	(void)data;
	struct layer_surface *layer = wl_container_of(listener, layer, unmap);
	if (layer->launcher && layer->width > 0 && layer->height > 0) {
		const struct animation_settings *settings = effects_animation(&layer->server->config.effects, ANIM_LAUNCHER_CLOSE);
		int dx, dy;
		animation_offset(settings, 0, 48, &dx, &dy);
		struct appearance from = {
			.box = {layer->tree->node.x, layer->tree->node.y, layer->width, layer->height},
			.opacity = layer->opacity,
			.scale = 1,
		};
		effects_snapshot(layer->server, layer->surface->output, layer->content,
			from, -dx, -dy, ANIM_LAUNCHER_CLOSE, layer->tree->node.parent);
	}
	layer->opening.duration = 0;
	layer->offset_x = layer->offset_y = 0;
	layer->width = layer->height = 0;
	layer_refresh_focus(layer->server);
	view_schedule_layout(layer->server);
}

static void handle_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct layer_surface *layer = wl_container_of(listener, layer, commit);
	struct wlr_layer_surface_v1 *surface = layer->surface;
	if (!surface->initialized) {
		return;
	}
	struct wlr_scene_tree *parent = layer->server->shell_layers[surface->current.layer];
	if (layer->tree->node.parent != parent) {
		wlr_scene_node_reparent(&layer->tree->node, parent);
	}
	if (layer->opening.duration != 0) {
		wlr_scene_node_for_each_buffer(&layer->content->node, launcher_buffer_opacity, &layer->opacity);
	}
	if (surface->initial_commit || surface->current.committed != 0) {
		view_schedule_layout(layer->server);
	}
}

static void handle_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct layer_surface *layer = wl_container_of(listener, layer, destroy);
	struct server *server = layer->server;
	wl_list_remove(&layer->link);
	wl_list_remove(&layer->map.link);
	wl_list_remove(&layer->unmap.link);
	wl_list_remove(&layer->commit.link);
	wl_list_remove(&layer->destroy.link);
	wl_list_remove(&layer->new_popup.link);
	layer->surface->data = NULL;
	if (server->focused_layer == layer) {
		focus_layer(server, NULL);
		server->focused_layer = NULL;
	}
	wlr_scene_node_destroy(&layer->tree->node);
	free(layer);
	view_schedule_layout(server);
}

static void handle_new_popup(struct wl_listener *listener, void *data) {
	struct layer_surface *layer = wl_container_of(listener, layer, new_popup);
	view_add_popup(layer->server, data, layer->tree);
}

static void handle_new_surface(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, new_layer_surface);
	struct wlr_layer_surface_v1 *surface = data;
	if (surface->output == NULL) {
		surface->output = view_placement_output(server);
	}
	if (surface->output == NULL || wlr_output_layout_get(server->output_layout, surface->output) == NULL) {
		wlr_layer_surface_v1_destroy(surface);
		return;
	}
	struct layer_surface *layer = calloc(1, sizeof(*layer));
	if (layer == NULL) {
		wl_resource_post_no_memory(surface->resource);
		return;
	}
	layer->server = server;
	layer->surface = surface;
	layer->launcher = strcmp(surface->namespace, "rofi") == 0;
	layer->tree = wlr_scene_tree_create(server->shell_layers[surface->pending.layer]);
	if (layer->tree != NULL) {
		/* Copy the launcher's buffer before its scene unmap listener hides it. */
		listen_for(&surface->surface->events.unmap, &layer->unmap, handle_unmap);
		layer->content = wlr_scene_subsurface_tree_create(layer->tree, surface->surface);
	}
	if (layer->content == NULL) {
		if (layer->tree != NULL) {
			wl_list_remove(&layer->unmap.link);
			wlr_scene_node_destroy(&layer->tree->node);
		}
		free(layer);
		wl_resource_post_no_memory(surface->resource);
		return;
	}
	surface->data = layer;
	wl_list_insert(&server->layers, &layer->link);
	listen_for(&surface->surface->events.map, &layer->map, handle_map);
	listen_for(&surface->surface->events.commit, &layer->commit, handle_commit);
	listen_for(&surface->events.destroy, &layer->destroy, handle_destroy);
	listen_for(&surface->events.new_popup, &layer->new_popup, handle_new_popup);
	wlr_log(WLR_DEBUG, "New layer surface %s on %s", surface->namespace, surface->output->name);
}

void layer_output_removed(struct server *server, struct wlr_output *output) {
	if (server->new_layer_surface.notify == NULL) {
		return;
	}
	struct layer_surface *layer, *next;
	wl_list_for_each_safe(layer, next, &server->layers, link) {
		if (layer->surface->output == output) {
			wlr_layer_surface_v1_destroy(layer->surface);
		}
	}
}

bool layer_init(struct server *server) {
	wl_list_init(&server->layers);
	struct wlr_layer_shell_v1 *shell = wlr_layer_shell_v1_create(server->display, 5);
	if (shell == NULL) {
		return false;
	}
	listen_for(&shell->events.new_surface, &server->new_layer_surface, handle_new_surface);
	return true;
}

void layer_finish(struct server *server) {
	if (server->new_layer_surface.notify != NULL) {
		wl_list_remove(&server->new_layer_surface.link);
	}
}
