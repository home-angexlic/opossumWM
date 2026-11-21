/* SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_output.h>
#include <wlr/util/edges.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_output_layout.h>
#include "scene.h"
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include "server.h"

enum view_mode {
	VIEW_NORMAL,
	VIEW_FULLSCREEN,
	VIEW_MAXIMIZED,
};

struct view {
	struct wl_list link;
	struct server *server;
	struct wlr_xdg_toplevel *toplevel;
	struct wlr_scene_tree *tree;
	struct wlr_scene_tree *content;
	struct window_style style;
	struct animation motion, focus_motion;
	struct appearance visual, from;
	float focus_mix, focus_start, focus_target, opacity;
	bool revealing;
	enum animation_event reveal_event;
	struct wlr_output *output;
	unsigned int workspace;
	bool mapped, floating, scratch_hidden;
	enum view_mode mode;
	struct wlr_box box, float_box;
	struct wl_listener request_move;
	struct wl_listener request_resize;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener commit;
	struct wl_listener destroy;
	struct wl_listener request_maximize;
	struct wl_listener request_fullscreen;
};

struct popup {
	struct wlr_xdg_popup *xdg;
	struct wlr_scene_tree *tree;
	struct wl_listener tree_destroy;
	struct wl_listener commit;
	struct wl_listener reposition;
	struct wl_listener destroy;
};

static bool visible(struct view *view) {
	return view != NULL && view->mapped && view->tree->node.enabled;
}

static struct wlr_box content_geometry(struct view *view) {
	struct wlr_box geometry = view->toplevel->base->geometry;
	if (geometry.width > view->visual.box.width) {
		geometry.width = view->visual.box.width;
	}
	if (geometry.height > view->visual.box.height) {
		geometry.height = view->visual.box.height;
	}
	return geometry;
}

static void style_view(struct view *view) {
	struct wlr_box geometry = content_geometry(view);
	effects_window_update(view->server, &view->style, view->content, geometry,
		view->visual.opacity, view->focus_mix, view->opacity, view->mode == VIEW_NORMAL, view->floating);
}

static void apply_visual(struct view *view, struct appearance visual) {
	struct server *server = view->server;
	int dx = visual.box.x - view->tree->node.x, dy = visual.box.y - view->tree->node.y;
	view->visual = visual;
	wlr_scene_node_set_position(&view->tree->node, visual.box.x, visual.box.y);
	if (server->pointer_view == view) {
		server->pointer_origin_x += dx;
		server->pointer_origin_y += dy;
	}
	style_view(view);
	if (dx != 0 || dy != 0) {
		input_refresh_pointer(server);
	}
}

static void animate_focus(struct view *view, bool focused) {
	struct animation_settings settings = view->server->config.effects.animations[ANIM_FOCUS];
	view->focus_start = view->focus_mix;
	view->focus_target = focused ? 1 : 0;
	if (!visible(view)) {
		settings.duration_ms = 0;
	}
	animation_start(&view->focus_motion, animation_now(), &settings);
	if (view->focus_motion.duration == 0) {
		view->focus_mix = view->focus_target;
		style_view(view);
	} else {
		effects_schedule(view->output);
	}
}

static void set_shown(struct view *view, bool shown) {
	if (!shown) {
		view->motion.duration = 0;
		view->focus_motion.duration = 0;
		view->focus_mix = view->focus_target;
	}
	wlr_scene_node_set_enabled(&view->tree->node, shown);
}

static void animate_geometry(struct view *view, struct wlr_box box, bool changed,
		enum animation_event event) {
	struct server *server = view->server;
	struct appearance target = {.box = box, .opacity = 1};
	bool revealing = view->revealing || view->visual.box.width == 0;
	if (revealing) {
		event = view->reveal_event;
	}
	const struct animation_settings *settings = &server->config.effects.animations[event];
	if (!visible(view) || !changed || server->drag_view == view || settings->duration_ms == 0) {
		if (view->motion.duration == 0 || !visible(view) || server->drag_view == view || changed) {
			view->motion.duration = 0;
			apply_visual(view, target);
		}
		if (visible(view)) {
			view->revealing = false;
		}
		return;
	}

	view->from = view->visual;
	if (revealing) {
		view->from = target;
		view->from.opacity = 0.18f;
		int dx, dy;
		if (event == ANIM_WORKSPACE) {
			dx = server->workspace_slide_x;
			dy = server->workspace_slide_y;
		} else {
			animation_offset(settings, 0, 24, &dx, &dy);
		}
		view->from.box.x += dx;
		view->from.box.y += dy;
	}
	view->revealing = false;
	animation_start(&view->motion, animation_now(), settings);
	apply_visual(view, view->motion.duration != 0 ? view->from : target);
	if (view->motion.duration != 0) {
		effects_schedule(view->output);
	}
}

bool view_effects_frame(struct server *server, struct wlr_output *output, uint64_t now) {
	const struct effect_options *effects = &server->config.effects;
	bool more = false;
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		if (output != view->output || !visible(view)) {
			continue;
		}
		bool focus_changed = view->focus_motion.duration != 0;
		if (focus_changed) {
			double progress = animation_progress(&view->focus_motion, now);
			view->focus_mix = opacity_mix(view->focus_start, view->focus_target, progress);
		}
		if (view->motion.duration != 0) {
			double progress = animation_progress(&view->motion, now);
			struct appearance target = {.box = view->box, .opacity = 1};
			apply_visual(view, appearance_mix(view->from, target, progress));
		} else if (focus_changed) {
			style_view(view);
		} else {
			/* Scene-surface commits can restore their own opacity between frames. */
			bool framed = view->mode == VIEW_NORMAL;
			bool active_style = view->opacity < 1 || (framed &&
				(effects->active_opacity < 1 || (view->focus_mix < 1 && effects->inactive_opacity < 1)));
#ifdef OPOSSUMWM_SCENEFX
			active_style |= framed && (effects->decorations || (effects->blur && view->floating));
#endif
			if (active_style) {
				effects_window_buffers(effects, view->content, content_geometry(view),
					view->visual.opacity, view->focus_mix, view->opacity, framed, view->floating);
			}
		}
		more |= view->motion.duration != 0 || view->focus_motion.duration != 0;
	}
	return more;
}

void view_focus(struct server *server, struct view *view) {
	if (server->stopping || (view != NULL && !visible(view))) {
		return;
	}
	if (server->focused_view != view) {
		if (wlr_seat_keyboard_has_grab(server->seat)) {
			wlr_seat_keyboard_end_grab(server->seat);
		}
		if (server->focused_view != NULL && server->focused_view->toplevel->base->initialized) {
			wlr_xdg_toplevel_set_activated(server->focused_view->toplevel, false);
			animate_focus(server->focused_view, false);
		}
		server->focused_view = view;
		if (view != NULL) {
			server->workspaces[server->workspace].focused = view;
			wlr_scene_node_raise_to_top(&view->tree->node);
			wlr_xdg_toplevel_set_activated(view->toplevel, true);
			animate_focus(view, true);
		}
	}
	input_focus_surface(server, view != NULL ? view->toplevel->base->surface : NULL);
}

void view_focus_next(struct server *server) {
	struct wl_list *start = server->focused_view == NULL ? &server->views : &server->focused_view->link;
	struct wl_list *link = start;
	do {
		link = link->next;
		if (link == &server->views) {
			continue;
		}
		struct view *view = wl_container_of(link, view, link);
		if (visible(view)) {
			view_focus(server, view);
			input_refresh_pointer(server);
			return;
		}
	} while (link != start);
}

void view_close_focused(struct server *server) {
	if (server->focused_view != NULL) {
		wlr_xdg_toplevel_send_close(server->focused_view->toplevel);
	}
}

struct view *view_at(struct server *server, double x, double y,
		struct wlr_surface **surface, double *sx, double *sy) {
	*surface = NULL;
	struct wlr_scene_node *node = wlr_scene_node_at(&server->scene->tree.node, x, y, sx, sy);
	if (node == NULL || node->type != WLR_SCENE_NODE_BUFFER) {
		return NULL;
	}
	struct wlr_scene_surface *scene_surface =
		wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
	if (scene_surface == NULL) {
		return NULL;
	}
	*surface = scene_surface->surface;

	for (struct wlr_scene_tree *tree = node->parent; tree != NULL; tree = tree->node.parent) {
		if (tree->node.data != NULL) {
			return tree->node.data;
		}
	}
	return NULL;
}

static struct wlr_output *placement_output(struct server *server) {
	struct wlr_output *output = wlr_output_layout_output_at(server->output_layout,
		server->cursor->x, server->cursor->y);
	return output != NULL ? output : wlr_output_layout_get_center_output(server->output_layout);
}

static bool on_workspace(struct view *view, struct server *server, struct wlr_output *output) {
	return !view->scratch_hidden && view->workspace == server->workspace && view->output == output;
}

static int clamp(int value, int low, int high) {
	return value < low ? low : value > high ? high : value;
}

static void keep_on_output(struct wlr_box *box, struct wlr_box area) {
	box->width = clamp(box->width, 1, area.width);
	box->height = clamp(box->height, 1, area.height);
	box->x = clamp(box->x, area.x, area.x + area.width - box->width);
	box->y = clamp(box->y, area.y, area.y + area.height - box->height);
}

static void present(struct view *view, struct wlr_box box, enum animation_event event) {
	struct wlr_xdg_toplevel *xdg = view->toplevel;
	uint32_t tiled = view->mode == VIEW_NORMAL && !view->floating ?
		WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT : 0;
	bool changed = view->revealing || !wlr_box_equal(&view->box, &box);
	if (event == ANIM_EVENT_COUNT) {
		event = view->box.width != box.width || view->box.height != box.height ? ANIM_RESIZE : ANIM_MOVE;
	}
	if (xdg->scheduled.tiled != tiled) {
		wlr_xdg_toplevel_set_tiled(xdg, tiled);
	}
	if (xdg->scheduled.fullscreen != (view->mode == VIEW_FULLSCREEN)) {
		wlr_xdg_toplevel_set_fullscreen(xdg, view->mode == VIEW_FULLSCREEN);
	}
	if (xdg->scheduled.maximized != (view->mode == VIEW_MAXIMIZED)) {
		wlr_xdg_toplevel_set_maximized(xdg, view->mode == VIEW_MAXIMIZED);
	}
	if (xdg->scheduled.width != box.width || xdg->scheduled.height != box.height) {
		wlr_xdg_toplevel_set_size(xdg, box.width, box.height);
	}
	view->box = box;
	animate_geometry(view, box, changed, event);
}

static struct view *first_visible(struct server *server) {
	struct workspace *workspace = &server->workspaces[server->workspace];
	if (visible(workspace->focused)) {
		return workspace->focused;
	}
	struct view *view;
	wl_list_for_each_reverse(view, &server->views, link) {
		if (visible(view)) {
			return view;
		}
	}
	return NULL;
}

static void reflow_output(struct server *server, struct wlr_output *output, enum animation_event event) {
	struct view *view, *fullscreen = NULL;
	size_t tiled = 0;
	wl_list_for_each(view, &server->views, link) {
		if (!on_workspace(view, server, output)) {
			continue;
		}
		if (view->mode == VIEW_FULLSCREEN) {
			fullscreen = view;
		} else if (view->mode == VIEW_NORMAL && !view->floating) {
			tiled++;
		}
	}

	struct wlr_box area;
	wlr_output_layout_get_box(server->output_layout, output, &area);
	if (area.width == 0 || area.height == 0) {
		return;
	}
	struct workspace *ws = &server->workspaces[server->workspace];
	struct layout layout;
	layout_begin(&layout, area, ws->layout, tiled, ws->split,
		server->config.gaps_inner, server->config.gaps_outer);
	wl_list_for_each(view, &server->views, link) {
		if (!on_workspace(view, server, output)) {
			continue;
		}
		bool shown = fullscreen == NULL || view == fullscreen;
		if (shown && !visible(view) && event == ANIM_WORKSPACE) {
			view->revealing = true;
			view->reveal_event = ANIM_WORKSPACE;
		}
		set_shown(view, shown);
		if (view->mode != VIEW_NORMAL) {
			present(view, area, event);
		} else if (view->floating) {
			if (server->drag_view != view) {
				keep_on_output(&view->float_box, area);
			}
			present(view, view->float_box, event);
		} else {
			present(view, layout_next(&layout), event);
		}
	}
}

static void reflow(struct server *server, enum animation_event event) {
	if (server->stopping) {
		return;
	}
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		if (view->output == NULL) {
			view->output = placement_output(server);
		}
		if (view->output == NULL || !view->output->enabled ||
				!on_workspace(view, server, view->output)) {
			set_shown(view, false);
		}
	}
	struct wlr_output_layout_output *output;
	wl_list_for_each(output, &server->output_layout->outputs, link) {
		if (output->output->enabled) {
			reflow_output(server, output->output, event);
		}
	}
	if (server->pointer_view != NULL && !visible(server->pointer_view)) {
		input_cancel_pointer_grab(server);
	}
	if (!visible(server->focused_view)) {
		view_focus(server, first_visible(server));
	}
	input_refresh_pointer(server);
}

void view_update_config(struct server *server, const struct config *previous) {
	for (size_t i = 0; i < WORKSPACE_COUNT; ++i) {
		if (server->config.layouts[i] != previous->layouts[i]) {
			struct workspace *workspace = &server->workspaces[i];
			workspace->layout = server->config.layouts[i];
			workspace->split = workspace->layout == LAYOUT_MASTER ? 55 : 50;
		}
	}
	effects_clear_snapshots(server, NULL);
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		view->opacity = config_placement(&server->config, view->toplevel->app_id,
			view->toplevel->title).opacity;
		view->motion.duration = 0;
		view->focus_motion.duration = 0;
		view->focus_mix = view->focus_target;
		if (visible(view)) {
			apply_visual(view, (struct appearance){.box = view->box, .opacity = 1});
		}
	}
	reflow(server, ANIM_EVENT_COUNT);
}

static void layout_idle(void *data) {
	struct server *server = data;
	server->layout_idle = NULL;
	reflow(server, ANIM_EVENT_COUNT);
}

static void handle_layout_change(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, layout_change);
	if (!server->stopping && server->layout_idle == NULL) {
		server->layout_idle = wl_event_loop_add_idle(
			wl_display_get_event_loop(server->display), layout_idle, server);
		if (server->layout_idle == NULL) {
			reflow(server, ANIM_EVENT_COUNT);
		}
	}
}

void view_output_removed(struct server *server, struct wlr_output *output) {
	effects_clear_snapshots(server, output);
	if (server->shell == NULL || server->stopping) {
		return;
	}
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		if (view->output == output) {
			if (server->drag_view == view) {
				view_end_drag(server, false);
			}
			view->output = NULL;
		}
	}
	handle_layout_change(&server->layout_change, NULL);
}

static void forget_focus(struct view *view) {
	struct workspace *ws = &view->server->workspaces[view->workspace];
	if (ws->focused == view) {
		ws->focused = NULL;
	}
}

void view_switch_workspace(struct server *server, unsigned int index) {
	if (index == server->workspace || index >= WORKSPACE_COUNT) {
		return;
	}
	view_end_drag(server, false);
	const struct animation_settings *settings = &server->config.effects.animations[ANIM_WORKSPACE];
	animation_offset(settings, index > server->workspace ? 96 : -96, 0,
		&server->workspace_slide_x, &server->workspace_slide_y);
	effects_clear_snapshots(server, NULL);
	if (settings->duration_ms != 0) {
		struct view *view;
		wl_list_for_each_reverse(view, &server->views, link) {
			if (visible(view)) {
				effects_snapshot(server, view->output, view->content, view->visual,
					-server->workspace_slide_x, -server->workspace_slide_y, ANIM_WORKSPACE);
			}
		}
	}
	server->workspace = index;
	reflow(server, ANIM_WORKSPACE);
}

void view_send_to_workspace(struct server *server, unsigned int index) {
	struct view *view = server->focused_view;
	if (view == NULL || index >= WORKSPACE_COUNT || view->workspace == index) {
		return;
	}
	view_end_drag(server, false);
	forget_focus(view);
	if (server->scratchpad == view) {
		server->scratchpad = NULL;
	}
	view->workspace = index;
	server->workspaces[index].focused = view;
	reflow(server, ANIM_EVENT_COUNT);
}

void view_cycle_layout(struct server *server) {
	struct workspace *ws = &server->workspaces[server->workspace];
	ws->layout = (ws->layout + 1) % LAYOUT_COUNT;
	ws->split = ws->layout == LAYOUT_MASTER ? 55 : 50;
	reflow(server, ANIM_EVENT_COUNT);
}

static void center_floating(struct view *view) {
	if (view->output == NULL) {
		return;
	}
	struct wlr_box area;
	wlr_output_layout_get_box(view->server->output_layout, view->output, &area);
	view->float_box.x = area.x + (area.width - view->float_box.width) / 2;
	view->float_box.y = area.y + (area.height - view->float_box.height) / 2;
	keep_on_output(&view->float_box, area);
}

void view_toggle_floating(struct server *server) {
	struct view *view = server->focused_view;
	if (view != NULL && view->mode == VIEW_NORMAL) {
		view_end_drag(server, false);
		view->floating = !view->floating;
		if (view->floating) {
			center_floating(view);
		}
		reflow(server, ANIM_FLOAT);
	}
}

static void set_mode(struct view *view, enum view_mode mode) {
	struct server *server = view->server;
	enum animation_event event = ANIM_EVENT_COUNT;
	if (view->mode != mode) {
		event = view->mode == VIEW_FULLSCREEN || mode == VIEW_FULLSCREEN ? ANIM_FULLSCREEN : ANIM_MAXIMIZE;
	}
	if (server->drag_view == view) {
		view_end_drag(server, false);
	}
	if (mode == VIEW_FULLSCREEN && view->output != NULL) {
		struct view *other;
		wl_list_for_each(other, &server->views, link) {
			if (other != view && other->output == view->output &&
					other->workspace == view->workspace && other->mode == VIEW_FULLSCREEN) {
				other->mode = VIEW_NORMAL;
			}
		}
	}
	view->mode = mode;
	reflow(server, event);
	if (visible(view) && mode != VIEW_NORMAL) {
		view_focus(server, view);
		wlr_scene_node_raise_to_top(&view->tree->node);
	}
}

void view_toggle_fullscreen(struct server *server) {
	struct view *view = server->focused_view;
	if (view != NULL) {
		set_mode(view, view->mode == VIEW_FULLSCREEN ? VIEW_NORMAL : VIEW_FULLSCREEN);
	}
}

void view_toggle_maximized(struct server *server) {
	struct view *view = server->focused_view;
	if (view != NULL) {
		set_mode(view, view->mode == VIEW_MAXIMIZED ? VIEW_NORMAL : VIEW_MAXIMIZED);
	}
}

static void animate_hide(struct view *view, enum animation_event event) {
	if (visible(view)) {
		struct server *server = view->server;
		const struct animation_settings *settings = &server->config.effects.animations[event];
		int dx, dy;
		animation_offset(settings, 0, 24, &dx, &dy);
		effects_snapshot(server, view->output, view->content, view->visual, -dx, -dy, event);
	}
}

static void hide_scratchpad(struct view *view) {
	struct server *server = view->server;
	if (server->drag_view == view) {
		view_end_drag(server, false);
	}
	animate_hide(view, ANIM_SCRATCHPAD);
	view->mode = VIEW_NORMAL;
	view->floating = true;
	view->scratch_hidden = true;
	forget_focus(view);
	server->scratchpad = view;
	reflow(server, ANIM_EVENT_COUNT);
}

void view_store_scratchpad(struct server *server) {
	struct view *view = server->focused_view;
	if (view != NULL && (server->scratchpad == NULL || server->scratchpad == view)) {
		hide_scratchpad(view);
	}
}

void view_toggle_scratchpad(struct server *server) {
	struct view *view = server->scratchpad;
	if (view == NULL) {
		return;
	}
	if (!view->scratch_hidden && view->workspace == server->workspace) {
		hide_scratchpad(view);
		return;
	}
	forget_focus(view);
	view->workspace = server->workspace;
	view->output = placement_output(server);
	view->scratch_hidden = false;
	view->revealing = true;
	view->reveal_event = ANIM_SCRATCHPAD;
	center_floating(view);
	reflow(server, ANIM_SCRATCHPAD);
	view_focus(server, view);
}

static struct view *neighbor(struct view *from, int dx, int dy, bool tiled_only) {
	struct view *view, *best = NULL;
	double nearest = 0;
	wl_list_for_each(view, &from->server->views, link) {
		if (!visible(view) || view == from ||
				(tiled_only && (view->floating || view->mode != VIEW_NORMAL))) {
			continue;
		}
		double x = (double)view->box.x - from->box.x + (view->box.width - from->box.width) / 2.0;
		double y = (double)view->box.y - from->box.y + (view->box.height - from->box.height) / 2.0;
		double forward = x * dx + y * dy;
		if (forward <= 0) {
			continue;
		}
		double cross = x * dy + y * dx;
		double distance = forward * forward + 4 * cross * cross;
		if (best == NULL || distance < nearest) {
			best = view;
			nearest = distance;
		}
	}
	return best;
}

static void resize_floating(struct view *view, struct wlr_box *box, int width, int height) {
	struct wlr_xdg_toplevel_state *state = &view->toplevel->current;
	int min_width = state->min_width > 1 ? state->min_width : 1;
	int min_height = state->min_height > 1 ? state->min_height : 1;
	box->width = clamp(width, min_width, state->max_width > 0 ? state->max_width : 16384);
	box->height = clamp(height, min_height, state->max_height > 0 ? state->max_height : 16384);
}

void view_direction(struct server *server, int dx, int dy, bool move, bool resize) {
	struct view *view = server->focused_view;
	if (view == NULL) {
		return;
	}
	if (!move && !resize) {
		struct view *next = neighbor(view, dx, dy, false);
		if (next != NULL) {
			view_focus(server, next);
		}
		return;
	}
	if (view->mode != VIEW_NORMAL || server->drag_view != NULL) {
		return;
	}
	if (view->floating) {
		if (resize) {
			resize_floating(view, &view->float_box,
				view->float_box.width + dx * 24, view->float_box.height + dy * 24);
		} else {
			view->float_box.x += dx * 24;
			view->float_box.y += dy * 24;
			struct wlr_output *target = wlr_output_layout_output_at(server->output_layout,
				view->float_box.x + view->float_box.width / 2.0,
				view->float_box.y + view->float_box.height / 2.0);
			if (target != NULL) {
				view->output = target;
			}
		}
	} else if (resize) {
		struct workspace *ws = &server->workspaces[server->workspace];
		ws->split = clamp(ws->split + (dx + dy) * 5, 20, 80);
	} else {
		struct view *target = neighbor(view, dx, dy, true);
		if (target == NULL) {
			return;
		}
		if (target->output != view->output) {
			struct wlr_output *output = target->output;
			target->output = view->output;
			view->output = output;
		} else {
			struct wl_list marker;
			wl_list_insert(&view->link, &marker);
			wl_list_remove(&view->link);
			wl_list_insert(&target->link, &view->link);
			wl_list_remove(&target->link);
			wl_list_insert(&marker, &target->link);
			wl_list_remove(&marker);
		}
	}
	reflow(server, resize ? ANIM_RESIZE : ANIM_MOVE);
}

bool view_start_drag(struct view *view, uint32_t edges) {
	struct server *server = view->server;
	if (!visible(view) || !view->floating || view->mode != VIEW_NORMAL || server->drag_view != NULL) {
		return false;
	}
	view_focus(server, view);
	server->drag_view = view;
	view->motion.duration = 0;
	view->float_box = view->visual.box;
	server->drag_box = view->float_box;
	server->drag_x = server->cursor->x;
	server->drag_y = server->cursor->y;
	server->drag_edges = edges;
	if (edges != 0) {
		wlr_xdg_toplevel_set_resizing(view->toplevel, true);
	}
	return true;
}

void view_drag_motion(struct server *server) {
	struct view *view = server->drag_view;
	struct wlr_box box = server->drag_box;
	int dx = server->cursor->x - server->drag_x, dy = server->cursor->y - server->drag_y;
	uint32_t edges = server->drag_edges;
	if (edges == 0) {
		box.x += dx;
		box.y += dy;
	} else {
		int width = box.width, height = box.height;
		width += edges & WLR_EDGE_LEFT ? -dx : edges & WLR_EDGE_RIGHT ? dx : 0;
		height += edges & WLR_EDGE_TOP ? -dy : edges & WLR_EDGE_BOTTOM ? dy : 0;
		resize_floating(view, &box, width, height);
		if (edges & WLR_EDGE_LEFT) {
			box.x += server->drag_box.width - box.width;
		}
		if (edges & WLR_EDGE_TOP) {
			box.y += server->drag_box.height - box.height;
		}
	}
	view->float_box = box;
	present(view, box, edges != 0 ? ANIM_RESIZE : ANIM_MOVE);
}

void view_end_drag(struct server *server, bool relocate) {
	struct view *view = server->drag_view;
	if (view == NULL) {
		return;
	}
	server->drag_view = NULL;
	if (server->drag_edges != 0 && view->toplevel->base->initialized && !server->stopping) {
		wlr_xdg_toplevel_set_resizing(view->toplevel, false);
	}
	if (relocate) {
		struct wlr_output *output = placement_output(server);
		if (output != NULL) {
			view->output = output;
		}
		reflow(server, ANIM_EVENT_COUNT);
	}
}

static void handle_map(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, map);
	struct server *server = view->server;
	const struct wlr_box *geometry = &view->toplevel->base->geometry;
	view->mapped = true;
	view->revealing = true;
	view->reveal_event = ANIM_OPEN;
	view->workspace = server->workspace;
	view->output = placement_output(server);
	struct wlr_xdg_toplevel *parent = view->toplevel->parent;
	if (parent != NULL && parent->base->data != NULL) {
		struct wlr_scene_tree *tree = parent->base->data;
		struct view *owner = tree->node.data;
		if (owner->mapped) {
			view->output = owner->output;
			view->workspace = owner->workspace;
		}
	}
	if (view->toplevel->requested.fullscreen_output != NULL &&
			wlr_output_layout_get(server->output_layout, view->toplevel->requested.fullscreen_output) != NULL) {
		view->output = view->toplevel->requested.fullscreen_output;
	}
	view->float_box = (struct wlr_box){0, 0, geometry->width, geometry->height};
	struct placement place = config_placement(&server->config, view->toplevel->app_id, view->toplevel->title);
	unsigned int geometry_fields = RULE_WIDTH | RULE_HEIGHT | RULE_X | RULE_Y;
	view->floating = (place.fields & RULE_FLOATING) != 0 ? place.floating :
		parent != NULL || (place.fields & geometry_fields) != 0;
	if ((place.fields & RULE_WORKSPACE) != 0) {
		view->workspace = place.workspace;
	}
	view->opacity = place.opacity;
	if (view->floating && (place.fields & (RULE_WIDTH | RULE_HEIGHT)) != 0) {
		resize_floating(view, &view->float_box,
			(place.fields & RULE_WIDTH) != 0 ? place.width : view->float_box.width,
			(place.fields & RULE_HEIGHT) != 0 ? place.height : view->float_box.height);
	}
	view->scratch_hidden = false;
	center_floating(view);
	if (view->floating && view->output != NULL && (place.fields & (RULE_X | RULE_Y)) != 0) {
		struct wlr_box area;
		wlr_output_layout_get_box(server->output_layout, view->output, &area);
		if ((place.fields & RULE_X) != 0) {
			view->float_box.x = area.x + place.x;
		}
		if ((place.fields & RULE_Y) != 0) {
			view->float_box.y = area.y + place.y;
		}
		keep_on_output(&view->float_box, area);
	}
	wl_list_insert(server->views.prev, &view->link);
	enum view_mode mode = view->toplevel->requested.fullscreen ? VIEW_FULLSCREEN :
		view->toplevel->requested.maximized ? VIEW_MAXIMIZED : VIEW_NORMAL;
	set_mode(view, mode);
	view_focus(server, view);
	wlr_log(WLR_DEBUG, "Mapped %s", view->toplevel->app_id != NULL ? view->toplevel->app_id : "a window");
}

static void handle_unmap(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, unmap);
	struct server *server = view->server;
	if (server->drag_view == view) {
		view_end_drag(server, false);
	}
	animate_hide(view, ANIM_CLOSE);
	set_shown(view, false);
	view->mapped = false;
	if (server->pointer_view == view) {
		if (server->stopping) {
			server->pointer_view = NULL;
		} else {
			input_cancel_pointer_grab(server);
		}
	}
	forget_focus(view);
	if (server->scratchpad == view) {
		server->scratchpad = NULL;
	}
	wl_list_remove(&view->link);
	wl_list_init(&view->link);
	if (server->focused_view == view) {
		if (!server->stopping && wlr_seat_keyboard_has_grab(server->seat)) {
			wlr_seat_keyboard_end_grab(server->seat);
		}
		server->focused_view = NULL;
	}
	reflow(server, ANIM_EVENT_COUNT);
}

static void handle_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, commit);
	struct wlr_xdg_toplevel *toplevel = view->toplevel;
	if (!toplevel->base->initial_commit) {
		if (visible(view)) {
			style_view(view);
		}
		return;
	}
	struct wlr_output *output = placement_output(view->server);
	if (output != NULL) {
		struct wlr_box bounds;
		wlr_output_layout_get_box(view->server->output_layout, output, &bounds);
		wlr_xdg_toplevel_set_bounds(toplevel, bounds.width, bounds.height);
	}
	wlr_xdg_toplevel_set_wm_capabilities(toplevel,
		WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE | WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN);
	wlr_xdg_toplevel_set_size(toplevel, 0, 0);
}

static void handle_request_maximize(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, request_maximize);
	if (view->mapped) {
		set_mode(view, view->toplevel->requested.maximized ? VIEW_MAXIMIZED :
			view->mode == VIEW_MAXIMIZED ? VIEW_NORMAL : view->mode);
	}
	if (view->toplevel->base->initialized) {
		wlr_xdg_surface_schedule_configure(view->toplevel->base);
	}
}

static void handle_request_fullscreen(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, request_fullscreen);
	if (view->mapped) {
		struct wlr_output *output = view->toplevel->requested.fullscreen_output;
		if (output != NULL && wlr_output_layout_get(view->server->output_layout, output) != NULL) {
			view->output = output;
		}
		set_mode(view, view->toplevel->requested.fullscreen ? VIEW_FULLSCREEN :
			view->mode == VIEW_FULLSCREEN ? VIEW_NORMAL : view->mode);
	}
	if (view->toplevel->base->initialized) {
		wlr_xdg_surface_schedule_configure(view->toplevel->base);
	}
}

static bool client_can_drag(struct view *view, struct wlr_seat_client *client, uint32_t serial) {
	struct wlr_seat *seat = view->server->seat;
	struct wlr_surface *surface = seat->pointer_state.focused_surface;
	return client == seat->pointer_state.focused_client && surface != NULL &&
		wlr_surface_get_root_surface(surface) == view->toplevel->base->surface &&
		wlr_seat_validate_pointer_grab_serial(seat, surface, serial);
}

static void handle_request_move(struct wl_listener *listener, void *data) {
	struct view *view = wl_container_of(listener, view, request_move);
	const struct wlr_xdg_toplevel_move_event *event = data;
	if (client_can_drag(view, event->seat, event->serial)) {
		view_start_drag(view, 0);
	}
}

static void handle_request_resize(struct wl_listener *listener, void *data) {
	struct view *view = wl_container_of(listener, view, request_resize);
	const struct wlr_xdg_toplevel_resize_event *event = data;
	if (client_can_drag(view, event->seat, event->serial)) {
		view_start_drag(view, event->edges);
	}
}

static void handle_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, destroy);
	wl_list_remove(&view->request_move.link);
	wl_list_remove(&view->request_resize.link);
	wl_list_remove(&view->map.link);
	wl_list_remove(&view->unmap.link);
	wl_list_remove(&view->commit.link);
	wl_list_remove(&view->destroy.link);
	wl_list_remove(&view->request_maximize.link);
	wl_list_remove(&view->request_fullscreen.link);
	view->toplevel->base->data = NULL;
	wlr_scene_node_destroy(&view->tree->node);
	free(view);
}

static void handle_new_toplevel(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, new_toplevel);
	struct wlr_xdg_toplevel *toplevel = data;
	struct view *view = calloc(1, sizeof(*view));
	if (view == NULL) {
		wl_resource_post_no_memory(toplevel->resource);
		return;
	}
	view->server = server;
	view->toplevel = toplevel;
	view->tree = wlr_scene_tree_create(server->view_layer);
	if (view->tree == NULL) {
		wl_resource_post_no_memory(toplevel->resource);
		free(view);
		return;
	}
	set_shown(view, false);
	effects_window_init(&view->style, view->tree);
	/* Snapshot the last buffer before the scene's unmap listener hides it. */
	listen_for(&toplevel->base->surface->events.unmap, &view->unmap, handle_unmap);
	view->content = wlr_scene_xdg_surface_create(view->tree, toplevel->base);
	if (view->content == NULL) {
		wl_list_remove(&view->unmap.link);
		wlr_scene_node_destroy(&view->tree->node);
		wl_resource_post_no_memory(toplevel->resource);
		free(view);
		return;
	}
	view->tree->node.data = view;
	toplevel->base->data = view->tree;

	wl_list_init(&view->link);
	listen_for(&toplevel->base->surface->events.map, &view->map, handle_map);
	listen_for(&toplevel->base->surface->events.commit, &view->commit, handle_commit);
	listen_for(&toplevel->events.destroy, &view->destroy, handle_destroy);
	listen_for(&toplevel->events.request_move, &view->request_move, handle_request_move);
	listen_for(&toplevel->events.request_resize, &view->request_resize, handle_request_resize);
	listen_for(&toplevel->events.request_maximize, &view->request_maximize, handle_request_maximize);
	listen_for(&toplevel->events.request_fullscreen, &view->request_fullscreen, handle_request_fullscreen);
}

static void configure_popup(struct popup *popup) {
	for (struct wlr_scene_tree *tree = popup->tree; tree != NULL; tree = tree->node.parent) {
		struct view *view = tree->node.data;
		if (view == NULL) {
			continue;
		}

		int lx, ly;
		wlr_scene_node_coords(&tree->node, &lx, &ly);
		struct wlr_output_layout *layout = view->server->output_layout;
		struct wlr_output *output = wlr_output_layout_output_at(layout, lx, ly);
		if (output == NULL) {
			output = placement_output(view->server);
		}
		if (output == NULL) {
			break;
		}

		struct wlr_box bounds;
		wlr_output_layout_get_box(layout, output, &bounds);
		/* The helper expects the bounds in toplevel surface coordinates. */
		bounds.x += view->toplevel->base->geometry.x - lx;
		bounds.y += view->toplevel->base->geometry.y - ly;
		wlr_xdg_popup_unconstrain_from_box(popup->xdg, &bounds);
		return;
	}
	wlr_xdg_surface_schedule_configure(popup->xdg->base);
}

static void handle_popup_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct popup *popup = wl_container_of(listener, popup, commit);
	if (popup->xdg->base->initial_commit) {
		configure_popup(popup);
	}
}

static void handle_popup_reposition(struct wl_listener *listener, void *data) {
	(void)data;
	struct popup *popup = wl_container_of(listener, popup, reposition);
	configure_popup(popup);
}

static void handle_popup_tree_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct popup *popup = wl_container_of(listener, popup, tree_destroy);
	wl_list_remove(&popup->tree_destroy.link);
	popup->xdg->base->data = NULL;
	popup->tree = NULL;
}

static void handle_popup_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct popup *popup = wl_container_of(listener, popup, destroy);
	wl_list_remove(&popup->commit.link);
	wl_list_remove(&popup->reposition.link);
	wl_list_remove(&popup->destroy.link);
	if (popup->tree != NULL) {
		wlr_scene_node_destroy(&popup->tree->node);
	}
	free(popup);
}

static void handle_new_popup(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_xdg_popup *xdg = data;
	struct wlr_xdg_surface *parent = xdg->parent == NULL ? NULL :
		wlr_xdg_surface_try_from_wlr_surface(xdg->parent);
	if (parent == NULL || parent->data == NULL) {
		wlr_xdg_popup_destroy(xdg);
		return;
	}
	struct popup *popup = calloc(1, sizeof(*popup));
	if (popup == NULL) {
		wl_resource_post_no_memory(xdg->resource);
		return;
	}
	popup->xdg = xdg;
	popup->tree = wlr_scene_xdg_surface_create(parent->data, xdg->base);
	if (popup->tree == NULL) {
		wl_resource_post_no_memory(xdg->resource);
		free(popup);
		return;
	}
	xdg->base->data = popup->tree;
	listen_for(&popup->tree->node.events.destroy, &popup->tree_destroy, handle_popup_tree_destroy);
	listen_for(&xdg->base->surface->events.commit, &popup->commit, handle_popup_commit);
	listen_for(&xdg->events.reposition, &popup->reposition, handle_popup_reposition);
	listen_for(&xdg->events.destroy, &popup->destroy, handle_popup_destroy);
}

bool view_init(struct server *server) {
	wl_list_init(&server->views);
	server->shell = wlr_xdg_shell_create(server->display, 5);
	if (server->shell == NULL) {
		wlr_log(WLR_ERROR, "Could not create xdg-shell");
		return false;
	}
	listen_for(&server->shell->events.new_toplevel, &server->new_toplevel, handle_new_toplevel);
	listen_for(&server->shell->events.new_popup, &server->new_popup, handle_new_popup);
	listen_for(&server->output_layout->events.change, &server->layout_change, handle_layout_change);
	for (unsigned int i = 0; i < WORKSPACE_COUNT; i++) {
		server->workspaces[i].layout = server->config.layouts[i];
		server->workspaces[i].split = server->config.layouts[i] == LAYOUT_MASTER ? 55 : 50;
	}
	return true;
}

void view_finish(struct server *server) {
	if (server->layout_idle != NULL) {
		wl_event_source_remove(server->layout_idle);
	}
	if (server->shell != NULL) {
		wl_list_remove(&server->layout_change.link);
		wl_list_remove(&server->new_toplevel.link);
		wl_list_remove(&server->new_popup.link);
	}
}
