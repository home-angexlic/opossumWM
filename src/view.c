/* SPDX-License-Identifier: MIT */
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wlr/config.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/util/edges.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_output_layout.h>
#include "scene.h"
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/types/wlr_xdg_dialog_v1.h>
#include <wlr/util/log.h>
#ifdef WLR_HAS_XWAYLAND
#include <wlr/xwayland.h>
#include <wlr/xwayland/shell.h>
#endif
#include "capture.h"
#include "output.h"

enum view_mode {
	VIEW_NORMAL,
	VIEW_FULLSCREEN,
	VIEW_MAXIMIZED,
};

struct view {
	struct wl_list link, focus_link;
	struct server *server;
	struct wlr_xdg_toplevel *toplevel;
	struct wlr_surface *surface;
#ifdef WLR_HAS_XWAYLAND
	struct wlr_xwayland_surface *x11;
	struct wl_listener associate, dissociate, request_configure, set_geometry;
	struct wl_listener set_window_type, set_size_hints;
	bool steam_dialog;
#endif
	bool unmanaged;
	struct wlr_scene_tree *tree;
	struct wlr_scene_tree *content;
	struct wlr_scene_rect *fullscreen_backdrop;
	struct capture_window *capture;
	struct wlr_foreign_toplevel_handle_v1 *foreign_handle;
	struct wl_listener foreign_activate;
	struct window_style style;
	struct animation motion, focus_motion;
	uint64_t workspace_snapshot_until;
	struct appearance visual, from;
	float focus_mix, focus_start, focus_target, opacity;
	bool revealing;
	enum animation_event reveal_event;
	struct wlr_output *output;
	unsigned int workspace;
	bool mapped, floating, scratch_hidden, border, allow_fullscreen;
	bool dialog, saved_float_size, resize_after_animation;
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
	struct wl_listener set_title, set_app_id, set_parent;
	struct wlr_xdg_dialog_v1 *xdg_dialog;
	struct wl_listener dialog_modal, dialog_destroy;
	struct wlr_xdg_toplevel_decoration_v1 *decoration;
	struct wl_listener decoration_request, decoration_destroy;
};

struct popup {
	struct server *server;
	struct wlr_xdg_popup *xdg;
	struct wlr_scene_tree *tree;
	struct wl_listener tree_destroy;
	struct wl_listener commit;
	struct wl_listener reposition;
	struct wl_listener destroy;
};

static bool visible(struct view *view) {
	return view != NULL && view->mapped && (view->tree->node.enabled || view->workspace_snapshot_until != 0);
}

#ifdef WLR_HAS_XWAYLAND
enum { STEAM_DIALOG_WIDTH = 960, STEAM_DIALOG_HEIGHT = 720 };

static bool steam_class(const char *name) {
	return name != NULL && (strcasecmp(name, "steam") == 0 || strcasecmp(name, "steamwebhelper") == 0);
}

static bool steam_client(struct wlr_xwayland_surface *surface) {
	return steam_class(surface->class) || steam_class(surface->instance);
}

static bool steam_dialog_window(struct wlr_xwayland_surface *surface) {
	bool steam = steam_client(surface);
	if (steam && (surface->modal ||
			wlr_xwayland_surface_has_window_type(surface, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DIALOG) ||
			wlr_xwayland_surface_has_window_type(surface, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_SPLASH))) {
		return true;
	}
	const char *title = surface->title;
	if (title == NULL) {
		return false;
	}
	if ((steam && (strncasecmp(title, "Steam Update", 12) == 0 || strncasecmp(title, "Updating Steam", 14) == 0)) || strcasecmp(title, "Updating Steam") == 0 || strcasecmp(title, "Steam Update") == 0 ||
			strcasecmp(title, "Steam - Self Updater") == 0 || strcasecmp(title, "Installing Steam") == 0) {
		return true;
	}
	if (!steam) {
		return false;
	}
	if (strcasecmp(title, "Steam Settings") == 0 || strcasecmp(title, "Settings") == 0 ||
			strcasecmp(title, "Steam Login") == 0 || strcasecmp(title, "Sign in to Steam") == 0) {
		return true;
	}
	const xcb_size_hints_t *hints = surface->size_hints;
	if (steam && hints != NULL &&
			(hints->flags & (XCB_ICCCM_SIZE_HINT_P_MIN_SIZE | XCB_ICCCM_SIZE_HINT_P_MAX_SIZE)) ==
			(XCB_ICCCM_SIZE_HINT_P_MIN_SIZE | XCB_ICCCM_SIZE_HINT_P_MAX_SIZE) &&
			hints->min_width > 0 && hints->min_height > 0 &&
			hints->min_width == hints->max_width && hints->min_height == hints->max_height) { return true; }

	return strcasecmp(title, "Steam") == 0 && hints != NULL &&
		(hints->flags & XCB_ICCCM_SIZE_HINT_P_MAX_SIZE) &&
		hints->max_width > 0 && hints->max_width <= 640 && hints->max_height > 0 && hints->max_height <= 480;
}

static bool x11_is_dialog(struct view *view) {
	struct wlr_xwayland_surface *surface = view->x11;
	return view->steam_dialog || surface->parent != NULL || surface->modal ||
		wlr_xwayland_surface_has_window_type(surface, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_DIALOG) ||
		wlr_xwayland_surface_has_window_type(surface, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_UTILITY) ||
		wlr_xwayland_surface_has_window_type(surface, WLR_XWAYLAND_NET_WM_WINDOW_TYPE_SPLASH);
}

static struct view *steam_dialog_parent(struct view *view) {
	struct view *candidate;
	wl_list_for_each_reverse(candidate, &view->server->views, link) {
		if (candidate != view && candidate->x11 != NULL && candidate->x11->parent == NULL &&
				!candidate->dialog && steam_client(candidate->x11) &&
				candidate->x11->title != NULL && strcasecmp(candidate->x11->title, "Steam") == 0 &&
				(!view->mapped || (candidate->output == view->output && candidate->workspace == view->workspace))) {
			return candidate;
		}
	}
	return NULL;
}

static void x11_refresh_dialog(struct view *view);
#endif

static bool dialog_same_app(struct view *view, struct view *candidate) {
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		if (candidate->x11 == NULL) {
			return false;
		}
		struct wlr_xwayland_surface *a = view->x11, *b = candidate->x11;
		return (a->pid > 0 && a->pid == b->pid) ||
			(a->class != NULL && *a->class != '\0' && b->class != NULL &&
			 strcasecmp(a->class, b->class) == 0);
	}
#endif
	return candidate->toplevel != NULL &&
		wl_resource_get_client(view->toplevel->resource) == wl_resource_get_client(candidate->toplevel->resource);
}

static struct view *view_parent(struct view *view) {
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		if (view->x11->parent != NULL) {
			return view->x11->parent->data;
		}
		if (view->steam_dialog) {
			struct view *steam = steam_dialog_parent(view);
			if (steam != NULL) {
				return steam;
			}
		}
	} else
#endif
	if (view->toplevel->parent != NULL) {
		struct wlr_scene_tree *tree = view->toplevel->parent->base->data;
		return tree != NULL ? tree->node.data : NULL;
	}
	if (view->dialog) {
		struct view *candidate;
		wl_list_for_each(candidate, &view->server->focus_order, focus_link) {
			if (candidate != view && !candidate->dialog && !candidate->scratch_hidden &&
					(!view->mapped || (candidate->output == view->output &&
					 candidate->workspace == view->workspace)) && dialog_same_app(view, candidate)) {
				return candidate;
			}
		}
	}
	return NULL;
}

static bool view_descends_from(struct view *view, struct view *ancestor) {
	/* Guard against cyclic transient hints from X11 clients. */
	for (unsigned int depth = 0; depth < 32 && view != NULL; ++depth) {
		view = view_parent(view);
		if (view == ancestor) {
			return true;
		}
	}
	return false;
}

static bool view_modal(struct view *view) {
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		return view->x11->modal;
	}
#endif
	struct wlr_xdg_dialog_v1 *dialog =
		wlr_xdg_dialog_v1_try_from_wlr_xdg_toplevel(view->toplevel);
	return dialog != NULL && dialog->modal;
}

static struct view *modal_target(struct view *view) {
	struct view *candidate;
	wl_list_for_each_reverse(candidate, &view->server->views, link) {
		if (candidate != view && visible(candidate) && view_modal(candidate) &&
				view_descends_from(candidate, view)) {
			return candidate;
		}
	}
	return view;
}

bool view_blocks_input(struct view *view) {
	return view != NULL && modal_target(view) != view;
}

static void raise_with_dialogs(struct view *view, unsigned int depth) {
	wlr_scene_node_raise_to_top(&view->tree->node);
	if (depth == 32) {
		return;
	}
	struct view *child;
	wl_list_for_each(child, &view->server->views, link) {
		if (child != view && visible(child) && view_parent(child) == view) {
			raise_with_dialogs(child, depth + 1);
		}
	}
}

static struct wlr_box content_geometry(struct view *view) {
	struct wlr_box geometry = view->toplevel != NULL ? view->toplevel->base->geometry :
		(struct wlr_box){0, 0, view->surface->current.width, view->surface->current.height};
	if (geometry.width > view->visual.box.width) {
		geometry.width = view->visual.box.width;
	}
	if (geometry.height > view->visual.box.height) {
		geometry.height = view->visual.box.height;
	}
	return geometry;
}

static const char *view_app_id(struct view *view) {
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		return view->x11->class;
	}
#endif
	return view->toplevel->app_id;
}

static const char *view_title(struct view *view) {
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		return view->x11->title;
	}
#endif
	return view->toplevel->title;
}

static void update_decoration(struct view *view) {
	if (view->decoration == NULL || !view->toplevel->base->initialized) {
		return;
	}
	const struct config *config = &view->server->config;
	struct placement place = config_placement(config, view_app_id(view), view_title(view));
	bool titlebar = (place.fields & RULE_TITLEBAR) != 0 ? place.titlebar : config->client_titlebars;
	enum wlr_xdg_toplevel_decoration_v1_mode mode = titlebar ?
		WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE : WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
	if (view->decoration->scheduled_mode != mode) {
		wlr_xdg_toplevel_decoration_v1_set_mode(view->decoration, mode);
	}
}

static void handle_decoration_request(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, decoration_request);
	update_decoration(view);
	if (view->toplevel->base->initialized) {
		/* Acknowledge requests even when the configured mode stays the same. */
		wlr_xdg_surface_schedule_configure(view->toplevel->base);
	}
}

static void detach_decoration(struct view *view) {
	if (view->decoration != NULL) {
		wl_list_remove(&view->decoration_request.link);
		wl_list_remove(&view->decoration_destroy.link);
		view->decoration = NULL;
	}
}

static void handle_decoration_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, decoration_destroy);
	detach_decoration(view);
}

static void handle_new_decoration(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_xdg_toplevel_decoration_v1 *decoration = data;
	struct wlr_scene_tree *tree = decoration->toplevel->base->data;
	if (tree == NULL) {
		return;
	}
	struct view *view = tree->node.data;
	view->decoration = decoration;
	listen_for(&decoration->events.request_mode, &view->decoration_request, handle_decoration_request);
	listen_for(&decoration->events.destroy, &view->decoration_destroy, handle_decoration_destroy);
	update_decoration(view);
}

static void foreign_update_identity(struct view *view) {
	if (view->foreign_handle == NULL) {
		return;
	}
	const char *title = view_title(view), *app_id = view_app_id(view);
	wlr_foreign_toplevel_handle_v1_set_title(view->foreign_handle, title != NULL ? title : "");
	wlr_foreign_toplevel_handle_v1_set_app_id(view->foreign_handle, app_id != NULL ? app_id : "");
}

static void handle_set_title(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, set_title);
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		x11_refresh_dialog(view);
	}
#endif
	capture_window_update(view->capture, view_title(view), view_app_id(view));
	foreign_update_identity(view);
	update_decoration(view);
}

static void handle_set_app_id(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, set_app_id);
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		x11_refresh_dialog(view);
	}
#endif
	capture_window_update(view->capture, view_title(view), view_app_id(view));
	foreign_update_identity(view);
	update_decoration(view);
}

static void activate_view(struct view *view, bool active) {
	if (view->foreign_handle != NULL) {
		wlr_foreign_toplevel_handle_v1_set_activated(view->foreign_handle, active);
	}
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		if (active) {
			wlr_xwayland_surface_restack(view->x11, NULL, XCB_STACK_MODE_ABOVE);
		}
		wlr_xwayland_surface_activate(view->x11, active);
		return;
	}
#endif
	if (view->toplevel->base->initialized) {
		wlr_xdg_toplevel_set_activated(view->toplevel, active);
	}
}

static void style_view(struct view *view) {
	struct wlr_box geometry = content_geometry(view);
	double scale = view->visual.scale;
	int x = 0, y = 0;
	if (view->mode == VIEW_FULLSCREEN) {
		geometry = view->toplevel != NULL ? view->toplevel->base->geometry :
			(struct wlr_box){0, 0, view->surface->current.width, view->surface->current.height};
		if (!wlr_box_empty(&geometry)) {
			double fit = fmin((double)view->visual.box.width / geometry.width,
				(double)view->visual.box.height / geometry.height);
			if (fit > 0) {
				x = lround((view->visual.box.width - geometry.width * fit) * scale / 2);
				y = lround((view->visual.box.height - geometry.height * fit) * scale / 2);
				scale *= fit;
			}
		}
	}
	if ((x != 0 || y != 0) && view->fullscreen_backdrop == NULL) {
		view->fullscreen_backdrop = wlr_scene_rect_create(view->tree, 0, 0, (float[4]){0, 0, 0, 1});
		if (view->fullscreen_backdrop != NULL) {
#ifdef OPOSSUMWM_SCENEFX
			view->fullscreen_backdrop->accepts_input = false;
#endif
			wlr_scene_node_place_below(&view->fullscreen_backdrop->node, &view->content->node);
		}
	}
	if (view->fullscreen_backdrop != NULL) {
		if (x == 0 && y == 0) {
			wlr_scene_node_destroy(&view->fullscreen_backdrop->node);
			view->fullscreen_backdrop = NULL;
		} else {
			wlr_scene_rect_set_size(view->fullscreen_backdrop,
				lround(view->visual.box.width * view->visual.scale),
				lround(view->visual.box.height * view->visual.scale));
		}
	}
	wlr_scene_node_set_position(&view->content->node, x, y);
	effects_window_update(view->server, &view->style, view->content, geometry,
		scale, view->visual.opacity, view->focus_mix, view->opacity,
		view->mode != VIEW_FULLSCREEN, view->mode == VIEW_NORMAL && view->floating, view->border,
		view->mode == VIEW_NORMAL && !view->floating);
}

static void apply_visual(struct view *view, struct appearance visual) {
	struct server *server = view->server;
	int dx = visual.box.x - view->tree->node.x, dy = visual.box.y - view->tree->node.y;
	bool scale_changed = view->visual.scale != visual.scale;
	view->visual = visual;
	wlr_scene_node_set_position(&view->tree->node, visual.box.x, visual.box.y);
	if (server->pointer_view == view) {
		server->pointer_origin_x += dx;
		server->pointer_origin_y += dy;
	}
	style_view(view);
	if (scale_changed || dx != 0 || dy != 0) {
		input_refresh_pointer(server);
	}
}

static struct animation_settings view_animation(struct view *view, enum animation_event event) {
	return config_animation(&view->server->config, view_app_id(view), view_title(view), view->dialog, event);
}

static void animate_focus(struct view *view, bool focused) {
	struct animation_settings settings = view_animation(view, ANIM_FOCUS);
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
		view->workspace_snapshot_until = 0;
		view->motion.duration = 0;
		view->focus_motion.duration = 0;
		view->focus_mix = view->focus_target;
	}
	wlr_scene_node_set_enabled(&view->tree->node, shown && view->workspace_snapshot_until == 0);
}

static int clamp(int value, int low, int high) {
	return value < low ? low : value > high ? high : value;
}

static void configure_view(struct view *view, struct wlr_box box);

static void animate_geometry(struct view *view, struct wlr_box box, bool changed,
		enum animation_event event) {
	struct server *server = view->server;
	struct appearance target = {.box = box, .opacity = 1, .scale = 1};
	bool revealing = view->revealing || view->visual.box.width == 0;
	if (revealing) {
		event = view->reveal_event;
	}
	struct animation_settings resolved = view_animation(view, event);
	const struct animation_settings *settings = &resolved;
	if (!visible(view) || !changed || server->drag_view == view ||
			server->split_drag_output == view->output || settings->duration_ms == 0) {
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
		view->from = appearance_scaled(target, settings->zoom_ratio > 0 && animation_window_scale(settings->style) != 1 ? settings->zoom_ratio : animation_window_scale(settings->style));
		view->from.opacity = animation_fades(settings->style) ? settings->initial_opacity : 1;
		int dx, dy;
		animation_offset(settings, 0, 48, &dx, &dy);
		view->from.box.x += dx;
		view->from.box.y += dy;
	}
	view->revealing = false;
	animation_start(&view->motion, animation_now(), settings);
	if (revealing && settings->style == STYLE_POP && settings->curve == CURVE_EASE_OUT) {
		view->motion.curve = CURVE_POP;
	}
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
		if (view->workspace_snapshot_until != 0) {
			if (now < view->workspace_snapshot_until) { more = true; continue; }
			view->workspace_snapshot_until = 0;
			wlr_scene_node_set_enabled(&view->tree->node, true);
			style_view(view);
		}
		bool focus_changed = view->focus_motion.duration != 0;
		if (focus_changed) {
			double progress = animation_progress(&view->focus_motion, now);
			view->focus_mix = opacity_mix(view->focus_start, view->focus_target, progress);
		}
		if (view->motion.duration != 0) {
			double opacity_progress = animation_opacity_progress(&view->motion, now);
			double progress = animation_progress(&view->motion, now);
			/* A scale overshoot can cross into another output beside the tile. */
			if (progress > 1 && view->from.scale < 1 && wl_list_length(&server->outputs) > 1) {
				progress = 1;
			}
			struct appearance target = {.box = view->box, .opacity = 1, .scale = 1};
			struct appearance visual = appearance_mix(view->from, target, progress);
			visual.opacity = opacity_mix(view->from.opacity, target.opacity, opacity_progress);
			apply_visual(view, visual);
			if (view->motion.duration == 0 && view->resize_after_animation) {
				view->resize_after_animation = false;
				configure_view(view, view->box);
			}
		} else if (focus_changed) {
			style_view(view);
		} else {
			/* Scene-surface commits can restore their own opacity between frames. */
			bool framed = view->mode != VIEW_FULLSCREEN;
			bool floating = view->mode == VIEW_NORMAL && view->floating;
			bool active_style = view->opacity < 1 || (framed &&
				(effects->active_opacity < 1 || (view->focus_mix < 1 && effects->inactive_opacity < 1)));
#ifdef OPOSSUMWM_SCENEFX
			active_style |= framed && (effects->decorations || (effects->blur && floating));
#endif
			if (active_style) {
				effects_window_buffers(effects, view->content, content_geometry(view),
					view->visual.opacity, view->focus_mix, view->opacity, framed, floating);
			}
		}
		more |= view->motion.duration != 0 || view->focus_motion.duration != 0;
	}
	return more;
}

bool view_gradient_visible(struct server *server) {
	struct view *view = server->focused_view;
	if (view == NULL || !visible(view) || view->mode == VIEW_FULLSCREEN || view->focus_mix < 0.99f) {
		return false;
	}
	for (size_t i = 0; i < 4; ++i) {
		if (view->style.gradient_parts[i] != NULL) {
			return true;
		}
	}
	return false;
}

bool view_animate_gradient(struct server *server, struct wlr_buffer *ramp) {
	struct view *view = server->focused_view;
	if (view == NULL || !visible(view) || view->mode == VIEW_FULLSCREEN) {
		return false;
	}
	bool changed = false;
	for (size_t i = 0; i < 4; ++i) {
		struct wlr_scene_buffer *part = view->style.gradient_parts[i];
		if (part != NULL) {
			wlr_scene_buffer_set_buffer(part, ramp);
			changed = true;
		}
	}
	if (changed) {
		effects_schedule(view->output);
	}
	return changed;
}

void view_focus(struct server *server, struct view *view) {
	if (server->stopping || server->locked ||
			server->focused_layer != NULL || (view != NULL && !visible(view))) {
		return;
	}
	if (view != NULL) {
		view = modal_target(view);
		struct output *output = output_find(server, view->output);
		server->selected_output = view->output;
		if (output != NULL) {
			output->workspaces[view->workspace].focused = view;
		}
	}
	if (server->focused_view != view) {
		if (wlr_seat_keyboard_has_grab(server->seat)) {
			wlr_seat_keyboard_end_grab(server->seat);
		}
		if (server->focused_view != NULL) {
			activate_view(server->focused_view, false);
			animate_focus(server->focused_view, false);
		}
		server->focused_view = view;
		effects_gradient_wake(server);
		if (view != NULL) {
			wl_list_remove(&view->focus_link);
			wl_list_insert(&server->focus_order, &view->focus_link);
			raise_with_dialogs(view, 0);
			activate_view(view, true);
			animate_focus(view, true);
		}
	}
	input_focus_surface(server, view != NULL ? view->surface : NULL);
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
	struct view *view = server->focused_view;
	if (view == NULL) {
		return;
	}
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		wlr_xwayland_surface_close(view->x11);
		return;
	}
#endif
	wlr_xdg_toplevel_send_close(view->toplevel);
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
	if (!lock_allows_surface(server, *surface)) {
		*surface = NULL;
		return NULL;
	}

	for (struct wlr_scene_tree *tree = node->parent; tree != NULL; tree = tree->node.parent) {
		if (tree->node.data != NULL) {
			return tree->node.data;
		}
	}
	return NULL;
}

bool view_surface_coords(struct view *view, struct wlr_surface *surface,
		double x, double y, double *sx, double *sy) {
	return visible(view) && effects_surface_coords(view->content, surface, x, y, sx, sy);
}

struct wlr_output *view_placement_output(struct server *server) {
	struct wlr_output *selected = server->selected_output;
	if (server->keyboard_monitor_selected && output_find(server, selected) != NULL && selected->enabled) {
		return selected;
	}
	struct wlr_output *device = wlr_output_layout_output_at(server->output_layout,
		server->cursor->x, server->cursor->y);
	if (output_find(server, device) != NULL && device->enabled) {
		return device;
	}
	device = selected;
	if (output_find(server, device) != NULL && device->enabled) {
		return device;
	}
	device = wlr_output_layout_get_center_output(server->output_layout);
	if (output_find(server, device) != NULL && device->enabled) {
		return device;
	}
	struct output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->device->enabled) {
			return output->device;
		}
	}
	return NULL;
}

static bool on_workspace(struct view *view, struct output *output) {
	return output != NULL && view->output == output->device &&
		!view->scratch_hidden && view->workspace == output->workspace;
}

static void keep_on_output(struct wlr_box *box, struct wlr_box area) {
	box->width = clamp(box->width, 1, area.width);
	box->height = clamp(box->height, 1, area.height);
	box->x = clamp(box->x, area.x, area.x + area.width - box->width);
	box->y = clamp(box->y, area.y, area.y + area.height - box->height);
}

static void configure_view(struct view *view, struct wlr_box box) {
	if (view->foreign_handle != NULL) {
		wlr_foreign_toplevel_handle_v1_set_maximized(view->foreign_handle, view->mode == VIEW_MAXIMIZED);
		wlr_foreign_toplevel_handle_v1_set_fullscreen(view->foreign_handle, view->mode == VIEW_FULLSCREEN);
	}
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		struct wlr_xwayland_surface *x11 = view->x11;
		bool fullscreen = view->mode == VIEW_FULLSCREEN;
		bool maximized = view->mode == VIEW_MAXIMIZED;
		if (x11->fullscreen != fullscreen) {
			wlr_xwayland_surface_set_fullscreen(x11, fullscreen);
		}
		if (x11->maximized_horz != maximized || x11->maximized_vert != maximized) {
			wlr_xwayland_surface_set_maximized(x11, maximized, maximized);
		}
		int x = clamp(box.x, INT16_MIN, INT16_MAX), y = clamp(box.y, INT16_MIN, INT16_MAX);
		int width = clamp(box.width, 1, UINT16_MAX), height = clamp(box.height, 1, UINT16_MAX);
		if (x11->x != x || x11->y != y || x11->width != width || x11->height != height) {
			wlr_xwayland_surface_configure(x11, x, y, width, height);
		}
		return;
	}
#endif
	struct wlr_xdg_toplevel *xdg = view->toplevel;
	uint32_t tiled = view->mode == VIEW_NORMAL && !view->floating ?
		WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT : 0;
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
}

static void present(struct view *view, struct wlr_box box, enum animation_event event) {
	bool changed = view->revealing || !wlr_box_equal(&view->box, &box);
	if (event == ANIM_EVENT_COUNT) {
		event = view->box.width != box.width || view->box.height != box.height ? ANIM_RESIZE : ANIM_MOVE;
	}
	/* Keep the old buffer while a visible tile shrinks to make room for a new one. */
	if (changed) {
		view->resize_after_animation = event == ANIM_OPEN && !view->revealing &&
			view->mode == VIEW_NORMAL && !view->floating && visible(view) &&
			box.width <= view->box.width && box.height <= view->box.height &&
			(box.width < view->box.width || box.height < view->box.height);
	}
	view->box = box;
	animate_geometry(view, box, changed, event);
	if (!view->resize_after_animation || view->motion.duration == 0) {
		view->resize_after_animation = false;
		configure_view(view, box);
	}
}

static struct view *first_visible(struct server *server) {
	struct output *output = output_find(server, server->selected_output);
	if (output != NULL && output->device->enabled) {
		struct view *focused = output->workspaces[output->workspace].focused;
		if (visible(focused)) {
			return focused;
		}
	} else {
		output = NULL;
	}
	struct view *view;
	wl_list_for_each_reverse(view, &server->views, link) {
		if (visible(view) && (output == NULL || view->output == output->device)) {
			return view;
		}
	}
	return NULL;
}

void view_restore_focus(struct server *server) {
	view_focus(server, first_visible(server));
}

static struct output *selected_output(struct server *server) {
	struct output *output = output_find(server, server->selected_output);
	if (output == NULL || !output->device->enabled) {
		output = output_find(server, view_placement_output(server));
	}
	return output;
}

void view_focus_monitor(struct server *server, bool next) {
	if (server->locked || server->focused_layer != NULL || server->drag_view != NULL) {
		return;
	}
	struct output *current = selected_output(server);
	struct wl_list *head = &server->outputs;
	struct wl_list *start = current != NULL ? &current->link : head;
	for (struct wl_list *link = next ? start->prev : start->next; link != start;
			link = next ? link->prev : link->next) {
		if (link == head) {
			continue;
		}
		struct output *output = wl_container_of(link, output, link);
		if (output->device->enabled) {
			server->selected_output = output->device;
			server->keyboard_monitor_selected = true;
			view_restore_focus(server);
			return;
		}
	}
}

static struct wlr_box view_inset(const struct config *config, struct wlr_box area) {
	int x = config->gaps_outer_x >= 0 ? config->gaps_outer_x : config->gaps_outer;
	int y = config->gaps_outer_y >= 0 ? config->gaps_outer_y : config->gaps_outer;
	if (area.width > 2 * x) { area.x += x; area.width -= 2 * x; }
	if (area.height > 2 * y) { area.y += y; area.height -= 2 * y; }
	return area;
}

static void view_layout_begin(const struct config *config, struct layout *layout, struct wlr_box area,
		enum layout_kind kind, size_t count, size_t masters, int split, int inner, int outer) {
	int ox = config->gaps_outer_x >= 0 ? config->gaps_outer_x : outer;
	int oy = config->gaps_outer_y >= 0 ? config->gaps_outer_y : outer;
	if (count == 1 && config->gaps_single >= 0) { ox = oy = config->gaps_single; }
	if (area.width > 2 * ox) { area.x += ox; area.width -= 2 * ox; }
	if (area.height > 2 * oy) { area.y += oy; area.height -= 2 * oy; }
	int ix = config->gaps_inner_x >= 0 ? config->gaps_inner_x : inner;
	int iy = config->gaps_inner_y >= 0 ? config->gaps_inner_y : inner;
	layout_begin(layout, area, kind, count, masters, split, ix, 0);
	layout->inner_gap_y = iy;
}

static void reflow_output(struct output *output, enum animation_event event) {
	struct server *server = output->server;
	struct view *view, *fullscreen = NULL;
	size_t tiled = 0;
	wl_list_for_each(view, &server->views, link) {
		if (!on_workspace(view, output)) {
			continue;
		}
		if (view->mode == VIEW_FULLSCREEN) {
			fullscreen = view;
		} else if (view->mode == VIEW_NORMAL && !view->floating) {
			tiled++;
		}
	}

	struct wlr_box area;
	output_usable_box(server, output->device, &area);
	if (area.width == 0 || area.height == 0) {
		return;
	}
	struct workspace *ws = &output->workspaces[output->workspace];
	struct layout layout;
	struct wlr_box maximized = view_inset(&server->config, area);
	int tile_gap = tiled == 1 && server->config.gaps_single >= 0 ?
		server->config.gaps_single : server->config.gaps_outer;
	view_layout_begin(&server->config, &layout, area, ws->layout, tiled, (size_t)ws->master_count, ws->split,
		server->config.gaps_inner, tile_gap);
	wl_list_for_each(view, &server->views, link) {
		if (!on_workspace(view, output)) {
			continue;
		}
		bool above_fullscreen = fullscreen != NULL &&
			(view == fullscreen || view->dialog || view_descends_from(view, fullscreen));
		bool shown = fullscreen == NULL || above_fullscreen;
		struct view *parent = view_parent(view);
		for (unsigned int depth = 0; shown && depth < 32 && parent != NULL;
				++depth, parent = view_parent(parent)) {
			if (parent->scratch_hidden) {
				shown = false;
			}
		}
		set_shown(view, shown);
		struct wlr_scene_tree *layer = above_fullscreen ? server->fullscreen_layer :
			view->dialog && view->floating ? server->dialog_layer : server->view_layer;
		if (view->tree->node.parent != layer) {
			wlr_scene_node_reparent(&view->tree->node, layer);
		}
		if (view->mode == VIEW_FULLSCREEN) {
			struct wlr_box full;
			wlr_output_layout_get_box(server->output_layout, output->device, &full);
			present(view, full, event);
		} else if (view->mode == VIEW_MAXIMIZED) {
			present(view, maximized, event);
		} else if (view->floating) {
			if (server->drag_view != view) {
				keep_on_output(&view->float_box, maximized);
			}
			present(view, view->float_box, event);
			if (view->mode == VIEW_NORMAL) {
				view->saved_float_size = true;
			}
		} else {
			present(view, layout_next(&layout), event);
		}
	}
}

static void finish_reflow(struct server *server) {
	if (server->pointer_view != NULL && !visible(server->pointer_view)) {
		input_cancel_pointer_grab(server);
	}
	if (!visible(server->focused_view) ||
			(server->selected_output != NULL && server->focused_view->output != server->selected_output)) {
		view_restore_focus(server);
	}
	input_refresh_pointer(server);
}

static void reflow(struct server *server, enum animation_event event) {
	if (server->stopping) {
		return;
	}
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		if (view->output == NULL) {
			view->output = view_placement_output(server);
		}
		struct output *output = output_find(server, view->output);
		if (!on_workspace(view, output) || !output->device->enabled) {
			set_shown(view, false);
		}
	}
	struct output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->device->enabled) {
			reflow_output(output, event);
		}
	}
	finish_reflow(server);
}

static void finish_workspace_snapshots(struct server *server, struct wlr_output *output) {
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		if (view->workspace_snapshot_until && (output == NULL || view->output == output)) {
			view->workspace_snapshot_until = 0;
			wlr_scene_node_set_enabled(&view->tree->node, true);
		}
	}
}

void view_update_config(struct server *server, const struct config *previous) {
	finish_workspace_snapshots(server, NULL);
	struct output *output;
	wl_list_for_each(output, &server->outputs, link) {
		for (size_t i = 0; i < WORKSPACE_COUNT; ++i) {
			struct workspace *workspace = &output->workspaces[i];
			if (server->config.layouts[i] != previous->layouts[i]) {
				workspace->layout = server->config.layouts[i];
				workspace->split = workspace->layout == LAYOUT_MASTER ? 5500 : SPLIT_HALF;
			}
			if (server->config.master_count != previous->master_count) {
				workspace->master_count = server->config.master_count;
			}
		}
	}
	effects_clear_snapshots(server, NULL);
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		struct placement place = config_placement(&server->config, view_app_id(view), view_title(view));
		view->opacity = place.opacity;
		view->border = place.border;
		view->allow_fullscreen = place.allow_fullscreen && !view->dialog;
		update_decoration(view);
		view->motion.duration = 0;
		view->focus_motion.duration = 0;
		view->focus_mix = view->focus_target;
		if (visible(view)) {
			apply_visual(view, (struct appearance){.box = view->box, .opacity = 1, .scale = 1});
		}
	}
	reflow(server, ANIM_EVENT_COUNT);
}

static void layout_idle(void *data) {
	struct server *server = data;
	server->layout_idle = NULL;
	lock_arrange(server);
	layer_arrange(server);
	reflow(server, ANIM_EVENT_COUNT);
}

void view_schedule_layout(struct server *server) {
	if (!server->stopping && server->shell != NULL && server->layout_idle == NULL) {
		server->layout_idle = wl_event_loop_add_idle(
			wl_display_get_event_loop(server->display), layout_idle, server);
		if (server->layout_idle == NULL) {
			layout_idle(server);
		}
	}
}

static void handle_layout_change(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, layout_change);
	view_schedule_layout(server);
}

void view_output_removed(struct output *output) {
	struct server *server = output->server;
	struct wlr_output *device = output->device;
	effects_clear_snapshots(server, device);
	if (server->split_drag_output == device) {
		view_end_drag(server, false);
	}
	if (server->shell == NULL || server->stopping) {
		return;
	}
	struct wlr_output *replacement = view_placement_output(server);
	struct output *target = output_find(server, replacement);
	if (server->selected_output == device) {
		server->selected_output = replacement;
	}
	bool fullscreen[WORKSPACE_COUNT] = {0};
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		if (view->output == replacement && view->mode == VIEW_FULLSCREEN) {
			fullscreen[view->workspace] = true;
		}
	}
	wl_list_for_each(view, &server->views, link) {
		if (view->output != device) {
			continue;
		}
		if (server->drag_view == view) {
			view_end_drag(server, false);
		}
		set_shown(view, false);
		view->output = replacement;
		if (view->workspace == output->workspace) {
			view->workspace = target != NULL ? target->workspace : 0;
		}
		if (view->mode == VIEW_FULLSCREEN) {
			if (fullscreen[view->workspace]) {
				view->mode = VIEW_NORMAL;
			}
			fullscreen[view->workspace] = true;
		}
		if (view == server->focused_view && target != NULL) {
			target->workspaces[view->workspace].focused = view;
		}
	}
	view_schedule_layout(server);
}

static void forget_focus(struct view *view) {
	struct output *output = output_find(view->server, view->output);
	if (output != NULL && output->workspaces[view->workspace].focused == view) {
		output->workspaces[view->workspace].focused = NULL;
	}
}

static void relocate_one(struct view *view, struct output *output, unsigned int workspace) {
	forget_focus(view);
	view->output = output->device;
	view->workspace = workspace;
	if (view->server->focused_view == view) {
		view->server->selected_output = view->output;
		output->workspaces[workspace].focused = view;
	}
}

static void relocate_view(struct view *view, struct output *output, unsigned int workspace) {
	struct view *child;
	wl_list_for_each(child, &view->server->views, link) {
		if (child != view && child->output == view->output && child->workspace == view->workspace &&
				view_descends_from(child, view)) {
			relocate_one(child, output, workspace);
		}
	}
	relocate_one(view, output, workspace);
}

static void carry_drag_to(struct view *drag, struct output *output, unsigned int workspace) {
	struct view *view;
	wl_list_for_each(view, &drag->server->views, link) {
		if (view->output == output->device && view->workspace == workspace &&
				view->mode == VIEW_FULLSCREEN && !view_descends_from(drag, view)) {
			view->mode = VIEW_NORMAL;
		}
	}
	relocate_view(drag, output, workspace);
}

static void switch_workspace(struct output *output, unsigned int index, bool focus, bool carry_drag) {
	if (output == NULL || index >= WORKSPACE_COUNT || !output->device->enabled) {
		return;
	}
	struct server *server = output->server;
	if (server->locked || server->stopping) {
		return;
	}
	if (focus) {
		server->selected_output = output->device;
	}
	struct view *drag = server->drag_view;
	struct output *source = NULL;
	if (carry_drag && drag != NULL) {
		source = output_find(server, drag->output);
		carry_drag_to(drag, output, index);
	}
	if (source != NULL && source != output && source->device->enabled) {
		reflow_output(source, ANIM_EVENT_COUNT);
	}
	wlr_log(WLR_DEBUG, "%s workspace %u (was %u)%s", output->device->name,
		index + 1, output->workspace + 1, carry_drag && drag != NULL ? " carrying a window" : "");
	if (index == output->workspace) {
		if (carry_drag && drag != NULL) {
			reflow_output(output, ANIM_EVENT_COUNT);
		}
		finish_reflow(server);
		return;
	}
	if (server->split_drag_output == output->device ||
			(!carry_drag && drag != NULL && drag->output == output->device)) {
		view_end_drag(server, false);
	}
	const struct animation_settings *settings = &server->config.effects.animations[ANIM_WORKSPACE];
	finish_workspace_snapshots(server, output->device);
	effects_clear_snapshots(server, output->device);
	uint64_t started = animation_now();
	bool animate = settings->duration_ms != 0 && started != 0 && drag == NULL;
	bool complete = true;
	int dx, dy;
	struct animation_settings travel = *settings;
	bool page = settings->style == STYLE_WORKSPACE_PUSH || settings->style == STYLE_WORKSPACE_COVER;
	if (page) { travel.style = STYLE_SLIDE; travel.distance = 0; }
	struct wlr_box bounds;
	wlr_output_layout_get_box(server->output_layout, output->device, &bounds);
	animation_offset(&travel, index > output->workspace ? (page ? bounds.width : 160) : -(page ? bounds.width : 160), 0, &dx, &dy);
	if (page && dy != 0) dy = dy > 0 ? bounds.height : -bounds.height;
	struct view *view;
	bool incoming_windows = false;
	wl_list_for_each(view, &server->views, link) {
		if (view->mapped && view->output == output->device && !view->scratch_hidden && view->workspace == index) incoming_windows = true;
	}
	/* Preserve the current stacking order. All windows use one clock and one
	 * monitor-relative transform; they never play window-open effects here. */
	wl_list_for_each(view, &server->views, link) {
		if (view->output == output->device && visible(view) && animate) {
			int exit_x = settings->style == STYLE_WORKSPACE_COVER && incoming_windows ? 0 : -dx;
			int exit_y = settings->style == STYLE_WORKSPACE_COVER && incoming_windows ? 0 : -dy;
			complete &= effects_workspace_snapshot(server, view->output, view->tree, view->visual,
				exit_x, exit_y, settings, false, started);
		}
	}
	output->workspace = index;
	wl_list_for_each(view, &server->views, link) {
		if (view->output == output->device && !on_workspace(view, output)) set_shown(view, false);
	}
	workspace_update_active(output);
	/* Settle incoming geometry first. Only the workspace snapshots move. */
	reflow_output(output, ANIM_EVENT_COUNT);
	wl_list_for_each(view, &server->views, link) {
		if (view->output != output->device || !visible(view)) continue;
		view->revealing = false;
		view->motion.duration = 0;
		apply_visual(view, (struct appearance){.box = view->box, .scale = 1, .opacity = 1});
		if (animate && complete && effects_workspace_snapshot(server, view->output, view->tree, view->visual,
				dx, dy, settings, true, started)) {
			view->workspace_snapshot_until = started + (uint64_t)settings->duration_ms * UINT64_C(1000000);
			wlr_scene_node_set_enabled(&view->tree->node, false);
		} else if (animate) {
			complete = false;
		}
	}
	/* Resource limits or an unready client buffer must never leave a blank
	 * desktop or only half a transition. Fall back to the settled workspace. */
	if (!complete) {
		effects_clear_snapshots(server, output->device);
		finish_workspace_snapshots(server, output->device);
	}

	finish_reflow(server);
}

void view_switch_workspace(struct output *output, unsigned int index, bool focus) {
	switch_workspace(output, index, focus, false);
}

void view_switch_workspace_key(struct server *server, unsigned int index) {
	struct output *output = output_find(server, view_placement_output(server));
	switch_workspace(output, index, true, server->blocked_button != 0 && server->drag_edges == 0);
}

void view_send_to_workspace(struct server *server, unsigned int index) {
	struct view *view = server->focused_view;
	if (view == NULL || index >= WORKSPACE_COUNT || view->workspace == index) {
		return;
	}
	view_end_drag(server, false);
	if (server->scratchpad == view) {
		server->scratchpad = NULL;
	}
	struct output *output = output_find(server, view->output);
	if (output != NULL) {
		relocate_view(view, output, index);
	}
	reflow(server, ANIM_EVENT_COUNT);
}

void view_cycle_layout(struct server *server) {
	struct output *output = selected_output(server);
	if (output == NULL) {
		return;
	}
	struct workspace *ws = &output->workspaces[output->workspace];
	ws->layout = (ws->layout + 1) % LAYOUT_COUNT;
	ws->split = ws->layout == LAYOUT_MASTER ? 5500 : SPLIT_HALF;
	reflow(server, ANIM_EVENT_COUNT);
}

void view_promote_to_master(struct server *server) {
	struct view *view = server->focused_view;
	if (!visible(view) || view->floating || view->mode != VIEW_NORMAL) {
		return;
	}
	struct output *output = output_find(server, view->output);
	if (output == NULL || output->workspaces[output->workspace].layout == LAYOUT_MONOCLE) {
		return;
	}
	struct view *first;
	wl_list_for_each(first, &server->views, link) {
		if (on_workspace(first, output) && !first->floating && first->mode == VIEW_NORMAL) {
			if (first != view) {
				wl_list_remove(&view->link);
				wl_list_insert(first->link.prev, &view->link);
				reflow_output(output, ANIM_EVENT_COUNT);
				finish_reflow(server);
			}
			return;
		}
	}
}

void view_adjust_master_count(struct server *server, int amount) {
	struct output *output = selected_output(server);
	if (output == NULL) {
		return;
	}
	struct workspace *ws = &output->workspaces[output->workspace];
	int count = clamp(ws->master_count + amount, 0, MASTER_COUNT_MAX);
	if (ws->layout == LAYOUT_MASTER && count != ws->master_count) {
		ws->master_count = count;
		reflow_output(output, ANIM_EVENT_COUNT);
		finish_reflow(server);
	}
}

static void center_floating(struct view *view, struct view *parent) {
	if (view->output == NULL) {
		return;
	}
	struct wlr_box area;
	output_usable_box(view->server, view->output, &area);
	area = view_inset(&view->server->config, area);
	if (view->dialog) {
		view->float_box.width = clamp(view->float_box.width, 1, area.width * 4 / 5 > 0 ? area.width * 4 / 5 : 1);
		view->float_box.height = clamp(view->float_box.height, 1, area.height * 4 / 5 > 0 ? area.height * 4 / 5 : 1);
	}
	struct wlr_box center = parent != NULL && parent->mapped && parent->output == view->output ?
		parent->box : area;
	view->float_box.x = center.x + (center.width - view->float_box.width) / 2;
	view->float_box.y = center.y + (center.height - view->float_box.height) / 2;
	keep_on_output(&view->float_box, area);
}

void view_toggle_floating(struct server *server) {
	struct view *view = server->focused_view;
	if (view != NULL && view->mode == VIEW_NORMAL) {
		view_end_drag(server, false);
		view->floating = !view->floating;
		if (view->floating) {
			center_floating(view, NULL);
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
		raise_with_dialogs(view, 0);
		view_focus(server, view);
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
		struct animation_settings resolved = view_animation(view, event);
		const struct animation_settings *settings = &resolved;
		int dx, dy;
		animation_offset(settings, 0, 48, &dx, &dy);
		effects_snapshot(server, view->output, view->content, view->visual, -dx, -dy, event, NULL, settings);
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
	struct output *output = output_find(server, view_placement_output(server));
	if (view == NULL || output == NULL) {
		return;
	}
	if (on_workspace(view, output)) {
		hide_scratchpad(view);
		return;
	}
	relocate_view(view, output, output->workspace);
	view->scratch_hidden = false;
	view->revealing = true;
	view->reveal_event = ANIM_SCRATCHPAD;
	center_floating(view, NULL);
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
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		const xcb_size_hints_t *hints = view->x11->size_hints;
		int min_width = 1, min_height = 1, max_width = 16384, max_height = 16384;
		if (hints != NULL && (hints->flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE)) {
			min_width = clamp(hints->min_width, 1, max_width);
			min_height = clamp(hints->min_height, 1, max_height);
		}
		if (hints != NULL && (hints->flags & XCB_ICCCM_SIZE_HINT_P_MAX_SIZE)) {
			max_width = clamp(hints->max_width, min_width, max_width);
			max_height = clamp(hints->max_height, min_height, max_height);
		}
		box->width = clamp(width, min_width, max_width);
		box->height = clamp(height, min_height, max_height);
		return;
	}
#endif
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
			struct output *output = output_find(server, target);
			if (output != NULL && target != view->output) {
				relocate_view(view, output, output->workspace);
			}
		}
	} else if (resize) {
		struct output *output = output_find(server, view->output);
		if (output == NULL) {
			return;
		}
		struct workspace *ws = &output->workspaces[view->workspace];
		ws->split = clamp(ws->split + (dx + dy) * 500, 2000, 8000);
	} else {
		struct view *target = neighbor(view, dx, dy, true);
		if (target == NULL) {
			return;
		}
		if (target->output != view->output) {
			struct output *source = output_find(server, view->output);
			struct output *destination = output_find(server, target->output);
			if (source == NULL || destination == NULL) {
				return;
			}
			relocate_view(target, source, source->workspace);
			relocate_view(view, destination, destination->workspace);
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

bool view_fullscreen_cursor_box(struct server *server, struct wlr_box *box) {
	struct view *view = server->focused_view;
	if (!server->config.fullscreen_confine || server->locked || server->focused_layer != NULL ||
			!visible(view) || view->mode != VIEW_FULLSCREEN || view->output == NULL) {
		return false;
	}
	wlr_output_layout_get_box(server->output_layout, view->output, box);
	return !wlr_box_empty(box);
}

bool view_start_split_drag(struct server *server, struct view *hit) {
	if (hit != NULL && (hit->floating || hit->mode != VIEW_NORMAL || view_blocks_input(hit))) {
		return false;
	}
	struct wlr_output *device = wlr_output_layout_output_at(server->output_layout,
		server->cursor->x, server->cursor->y);
	struct output *output = output_find(server, device);
	if (output == NULL || (hit != NULL && !on_workspace(hit, output)) ||
			server->drag_view != NULL || server->split_drag_output != NULL) {
		return false;
	}
	struct workspace *workspace = &output->workspaces[output->workspace];
	size_t tiles = 0;
	struct view *view;
	wl_list_for_each(view, &server->views, link) {
		if (on_workspace(view, output) && visible(view) && !view->floating && view->mode == VIEW_NORMAL) {
			tiles++;
		}
	}
	if (tiles < 2 || workspace->layout == LAYOUT_MONOCLE ||
			(workspace->layout == LAYOUT_MASTER &&
			 (workspace->master_count == 0 || (size_t)workspace->master_count >= tiles))) {
		return false;
	}
	struct wlr_box area;
	output_usable_box(server, device, &area);
	struct wlr_box inner = view_inset(&server->config, area);
	bool horizontal = workspace->layout == LAYOUT_MASTER || inner.width >= inner.height;
	struct layout layout;
	view_layout_begin(&server->config, &layout, area, workspace->layout, tiles, (size_t)workspace->master_count,
		workspace->split, server->config.gaps_inner, server->config.gaps_outer);
	struct wlr_box first = layout_next(&layout);
	int outer = horizontal ? server->config.gaps_outer_x : server->config.gaps_outer_y;
	if (outer < 0) { outer = server->config.gaps_outer; }
	int length = (horizontal ? area.width : area.height) - 2 * outer;
	int inner_gap = horizontal ? server->config.gaps_inner_x : server->config.gaps_inner_y;
	if (inner_gap < 0) { inner_gap = server->config.gaps_inner; }
	int gap = length > inner_gap + 2 ? inner_gap : 0;
	double edge = horizontal ? first.x + first.width : first.y + first.height;
	double cursor = horizontal ? server->cursor->x : server->cursor->y;
	if (!wlr_box_contains_point(&inner, server->cursor->x, server->cursor->y) ||
			(hit == NULL && (cursor < edge - 12 || cursor > edge + gap + 12)) || length <= gap) {
		return false;
	}
	server->split_drag_output = device;
	server->split_drag_horizontal = horizontal;
	server->split_drag_start = cursor;
	server->split_drag_ratio = server->split_drag_pending = workspace->split;
	server->split_drag_length = length - gap;
	return true;
}

void view_split_drag_motion(struct server *server) {
	struct output *output = output_find(server, server->split_drag_output);
	if (output == NULL) {
		return;
	}
	double cursor = server->split_drag_horizontal ? server->cursor->x : server->cursor->y;
	int split = clamp(server->split_drag_ratio +
		lround((cursor - server->split_drag_start) * SPLIT_SCALE / server->split_drag_length), 2000, 8000);
	if (split != server->split_drag_pending) {
		server->split_drag_pending = split;
		effects_schedule(output->device);
	}
}

void view_apply_split_drag(struct output *output) {
	struct server *server = output->server;
	if (server->split_drag_output != output->device) {
		return;
	}
	struct workspace *workspace = &output->workspaces[output->workspace];
	if (workspace->split != server->split_drag_pending) {
		workspace->split = server->split_drag_pending;
		reflow_output(output, ANIM_RESIZE);
	}
}

bool view_start_drag(struct view *view, uint32_t edges, bool detach) {
	struct server *server = view->server;
	if (server->locked || !visible(view) || view->mode != VIEW_NORMAL ||
			server->drag_view != NULL || (!view->floating && !detach) || view_blocks_input(view)) {
		return false;
	}
	view_focus(server, view);
	server->drag_view = view;
	view->resize_after_animation = false;
	view->motion.duration = 0;
	struct wlr_box origin = view->visual.box;
	bool detached = !view->floating;
	server->drag_retile = detached;
	if (!detached) {
		view->float_box = origin;
	} else {
		if (!view->saved_float_size) {
			resize_floating(view, &view->float_box,
				(int)(origin.width * 0.70), (int)(origin.height * 0.70));
		}
		struct wlr_box area;
		output_usable_box(server, view->output, &area);
		keep_on_output(&view->float_box, view_inset(&server->config, area));
		double anchor_x = (server->cursor->x - origin.x) / (origin.width > 0 ? origin.width : 1);
		double anchor_y = (server->cursor->y - origin.y) / (origin.height > 0 ? origin.height : 1);
		view->float_box.x = server->cursor->x - view->float_box.width * anchor_x;
		view->float_box.y = server->cursor->y - view->float_box.height * anchor_y;
		view->floating = true;
	}
	server->drag_box = view->float_box;
	server->drag_x = server->cursor->x;
	server->drag_y = server->cursor->y;
	server->drag_edges = edges;
	if (detached) {
		reflow(server, ANIM_FLOAT);
	}
	if (edges != 0 && view->toplevel != NULL) {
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

static bool shares_workspace(struct view *view, struct view *other) {
	return other != view && other->output == view->output && other->workspace == view->workspace &&
		!other->scratch_hidden;
}

static void restore_workspace_tiles(struct view *new_tile) {
	struct view *other;
	wl_list_for_each(other, &new_tile->server->views, link) {
		if (shares_workspace(new_tile, other) && other->mode != VIEW_NORMAL) {
			other->mode = VIEW_NORMAL;
		}
	}
}

static bool is_other_tile(struct view *view, struct view *drag, struct output *output) {
	return view != drag && on_workspace(view, output) && view->mode == VIEW_NORMAL && !view->floating;
}

static void order_dropped_tile(struct view *drag, struct output *output) {
	if (output == NULL || output->device != drag->output || !on_workspace(drag, output)) {
		return;
	}
	struct server *server = drag->server;
	struct workspace *workspace = &output->workspaces[output->workspace];
	if (workspace->layout == LAYOUT_MONOCLE) {
		return;
	}
	size_t count = 1;
	struct view *tile;
	wl_list_for_each(tile, &server->views, link) {
		count += is_other_tile(tile, drag, output);
	}
	if (count == 1) {
		return;
	}
	struct wlr_box area;
	output_usable_box(server, drag->output, &area);
	struct layout layout;
	view_layout_begin(&server->config, &layout, area, workspace->layout, count, (size_t)workspace->master_count,
		workspace->split, server->config.gaps_inner, server->config.gaps_outer);
	size_t slot = 0;
	double best = 0;
	double x = server->cursor->x, y = server->cursor->y;
	for (size_t i = 0; i < count; ++i) {
		struct wlr_box box = layout_next(&layout);
		double dx = x - clamp((int)x, box.x, box.x + box.width);
		double dy = y - clamp((int)y, box.y, box.y + box.height);
		double distance = dx * dx + dy * dy;
		if (i == 0 || distance < best) {
			best = distance;
			slot = i;
		}
	}
	struct wl_list *position = &server->views;
	wl_list_for_each(tile, &server->views, link) {
		if (is_other_tile(tile, drag, output)) {
			if (slot == 0) {
				position = tile->link.prev;
				break;
			}
			position = &tile->link;
			slot--;
		}
	}
	if (position != &drag->link) {
		wl_list_remove(&drag->link);
		wl_list_insert(position, &drag->link);
	}
}

void view_end_drag(struct server *server, bool relocate) {
	if (relocate && server->split_drag_output != NULL) {
		struct output *output = output_find(server, server->split_drag_output);
		if (output != NULL) {
			view_apply_split_drag(output);
		}
	}
	if (server->split_drag_output != NULL) {
		wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
		server->split_drag_output = NULL;
	}
	struct view *view = server->drag_view;
	if (view == NULL) {
		return;
	}
	server->drag_view = NULL;
	bool retile = server->drag_retile;
	server->drag_retile = false;
	if (retile) {
		view->floating = false;
	}
	if (server->drag_edges != 0 && view->toplevel != NULL && view->toplevel->base->initialized && !server->stopping) {
		wlr_xdg_toplevel_set_resizing(view->toplevel, false);
	}
	if (relocate) {
		struct output *output = output_find(server, view_placement_output(server));
		if (output != NULL && output->device != view->output) {
			carry_drag_to(view, output, output->workspace);
		}
		if (retile) {
			restore_workspace_tiles(view);
			order_dropped_tile(view, output);
		}
		reflow(server, retile ? ANIM_FLOAT : ANIM_EVENT_COUNT);
	}
}

static struct output *rule_output(struct server *server, const char *name) {
	if (name != NULL) {
		struct output *output;
		wl_list_for_each(output, &server->outputs, link) {
			if (output->device->enabled && strcmp(name, output->device->name) == 0) {
				return output;
			}
		}
	}
	return NULL;
}

bool view_activate_pending(struct server *server) {
	struct view *view = server->pending_activation;
	server->pending_activation = NULL;
	if (view == NULL || server->stopping || server->locked || server->focused_layer != NULL) {
		return false;
	}
	struct output *output = output_find(server, view->output);
	if (output == NULL || !output->device->enabled) {
		return false;
	}
	struct view *other;
	wl_list_for_each(other, &server->views, link) {
		if (shares_workspace(view, other) && other->mode == VIEW_FULLSCREEN &&
				!view_descends_from(view, other)) {
			other->mode = VIEW_NORMAL;
		}
	}
	view->scratch_hidden = false;
	view_switch_workspace(output, view->workspace, true);
	reflow(server, ANIM_EVENT_COUNT);
	view_focus(server, view);
	return visible(view);
}

static void foreign_request_activate(struct wl_listener *listener, void *data) {
	struct view *view = wl_container_of(listener, view, foreign_activate);
	struct wlr_foreign_toplevel_handle_v1_activated_event *event = data;
	struct server *server = view->server;
	if (event->seat != server->seat || server->locked || server->stopping) {
		return;
	}
	server->pending_activation = view;
	if (server->focused_layer == NULL) {
		view_activate_pending(server);
	}
}

static void foreign_open(struct view *view) {
	wl_list_insert(view->server->focus_order.prev, &view->focus_link);
	view->foreign_handle = wlr_foreign_toplevel_handle_v1_create(view->server->foreign_toplevels);
	if (view->foreign_handle != NULL) {
		foreign_update_identity(view);
		listen_for(&view->foreign_handle->events.request_activate, &view->foreign_activate,
			foreign_request_activate);
	}
}

static void map_view(struct view *view, struct view *parent, struct wlr_output *output,
		struct wlr_box geometry, bool floating, enum view_mode mode) {
	struct server *server = view->server;
	struct placement place = config_placement(&server->config, view_app_id(view), view_title(view));
	const char *app = view_app_id(view);
	bool authentication = app != NULL &&
		(strcasecmp(app, "polkit-gnome-authentication-agent-1") == 0 ||
		 strcasecmp(app, "polkit-kde-authentication-agent-1") == 0 ||
		 strcasecmp(app, "org.kde.polkit-kde-authentication-agent-1") == 0);
	if (((place.fields & RULE_DIALOG) && place.dialog) || authentication) {
		view->dialog = true;
		floating = true;
		if (parent == NULL) {
			parent = view_parent(view);
		}
	}
	if (view->dialog && mode != VIEW_NORMAL) {
		mode = VIEW_NORMAL;
		output = NULL;
	}
	if (mode == VIEW_FULLSCREEN && !place.allow_fullscreen) {
		mode = VIEW_NORMAL;
		output = NULL;
	}
	view->allow_fullscreen = place.allow_fullscreen && !view->dialog;
	view->saved_float_size = false;
	view->resize_after_animation = false;
	view->mapped = true;
	view->revealing = true;
	view->reveal_event = ANIM_OPEN;
	view->output = view_placement_output(server);
	struct output *target = output_find(server, view->output);
	view->workspace = target != NULL ? target->workspace : 0;
	if (parent != NULL && parent->mapped) {
		view->output = parent->output;
		view->workspace = parent->workspace;
	}
	target = output_find(server, output);
	if (target != NULL && view->output != output) {
		view->output = output;
		view->workspace = target->workspace;
	}
	target = rule_output(server, place.output);
	if (target != NULL) {
		view->output = target->device;
		view->workspace = target->workspace;
	}
	view->float_box = (struct wlr_box){0, 0, geometry.width, geometry.height};
	unsigned int geometry_fields = RULE_WIDTH | RULE_HEIGHT | RULE_X | RULE_Y;
	view->floating = (place.fields & RULE_FLOATING) != 0 ? place.floating :
		floating || (place.fields & geometry_fields) != 0;
	if ((place.fields & RULE_WORKSPACE) != 0) {
		view->workspace = place.workspace;
	}
	view->opacity = place.opacity;
	view->border = place.border;
	if (view->floating && (place.fields & (RULE_WIDTH | RULE_HEIGHT)) != 0) {
		resize_floating(view, &view->float_box,
			(place.fields & RULE_WIDTH) != 0 ? place.width : view->float_box.width,
			(place.fields & RULE_HEIGHT) != 0 ? place.height : view->float_box.height);
	}
	view->scratch_hidden = false;
	center_floating(view, parent);
	if (view->floating && view->output != NULL && (place.fields & (RULE_X | RULE_Y)) != 0) {
		struct wlr_box area;
		wlr_output_layout_get_box(server->output_layout, view->output, &area);
		if ((place.fields & RULE_X) != 0) {
			view->float_box.x = area.x + place.x;
		}
		if ((place.fields & RULE_Y) != 0) {
			view->float_box.y = area.y + place.y;
		}
		keep_on_output(&view->float_box, view_inset(&server->config, area));
	}
	/* A saved maximized state should not cover the layout in an occupied workspace. */
	if (mode == VIEW_MAXIMIZED && !view->floating) {
		struct view *other;
		wl_list_for_each(other, &server->views, link) {
			if (shares_workspace(view, other) && !other->floating) {
				mode = VIEW_NORMAL;
				break;
			}
		}
	}
	if (mode == VIEW_NORMAL && !view->floating) {
		restore_workspace_tiles(view);
	}
	wl_list_insert(server->config.new_is_master ? &server->views : server->views.prev, &view->link);
	foreign_open(view);
	if (mode == VIEW_NORMAL) {
		view->mode = VIEW_NORMAL;
		reflow(server, ANIM_OPEN);
	} else {
		set_mode(view, mode);
	}
	view_focus(server, view);
	const char *app_id = view_app_id(view);
	view->capture = capture_window_open(server, view->surface,
		view->toplevel != NULL ? view->toplevel->base : NULL, view_title(view), app_id);
	wlr_log(WLR_DEBUG, "Mapped %s", app_id != NULL ? app_id : "a window");
	wlr_log(WLR_DEBUG, "Window layout: %s %s, mode %s, %dx%d at %d,%d",
		view->toplevel == NULL ? "XWayland" : "Wayland", app_id != NULL ? app_id : "",
		mode == VIEW_FULLSCREEN ? "fullscreen" : mode == VIEW_MAXIMIZED ? "maximized" :
		view->floating ? "floating" : "tiled", view->box.width, view->box.height, view->box.x, view->box.y);
}

static void handle_map(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, map);
#ifdef WLR_HAS_XWAYLAND
	if (view->x11 != NULL) {
		struct wlr_xwayland_surface *x11 = view->x11;
		if (view->unmanaged) {
			wlr_scene_node_set_position(&view->tree->node, x11->x, x11->y);
			wlr_scene_node_set_enabled(&view->tree->node, true);
			input_refresh_pointer(view->server);
			return;
		}
		/* Some Steam bootstrappers use the same title as the main client. */
		view->steam_dialog = steam_dialog_window(x11) ||
			(steam_client(x11) && x11->title != NULL && strcasecmp(x11->title, "Steam") == 0 &&
				x11->width > 0 && x11->width <= 560 && x11->height > 0 && x11->height <= 340);
		view->dialog = x11_is_dialog(view);
		struct view *parent = view_parent(view);
		struct wlr_box geometry = {0, 0, x11->width, x11->height};
		if (view->steam_dialog) {
			geometry.width = clamp(geometry.width, 1, STEAM_DIALOG_WIDTH);
			geometry.height = clamp(geometry.height, 1, STEAM_DIALOG_HEIGHT);
		}
		enum view_mode mode = x11->fullscreen ? VIEW_FULLSCREEN :
			x11->maximized_horz && x11->maximized_vert ? VIEW_MAXIMIZED : VIEW_NORMAL;
		map_view(view, parent, NULL, geometry, view->dialog, mode);
		return;
	}
#endif
	struct wlr_xdg_toplevel *toplevel = view->toplevel;
	view->dialog = toplevel->parent != NULL ||
		(view->xdg_dialog != NULL && view->xdg_dialog->modal);
	struct view *parent = view_parent(view);
	enum view_mode mode = toplevel->requested.fullscreen ? VIEW_FULLSCREEN :
		toplevel->requested.maximized ? VIEW_MAXIMIZED : VIEW_NORMAL;
	map_view(view, parent, toplevel->requested.fullscreen_output,
		toplevel->base->geometry, view->dialog, mode);
}

static void handle_unmap(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, unmap);
	if (view->unmanaged) {
		wlr_scene_node_set_enabled(&view->tree->node, false);
		input_refresh_pointer(view->server);
		return;
	}
	struct server *server = view->server;
	wl_list_remove(&view->focus_link);
	if (server->pending_activation == view) {
		server->pending_activation = NULL;
	}
	if (view->foreign_handle != NULL) {
		wl_list_remove(&view->foreign_activate.link);
		wlr_foreign_toplevel_handle_v1_destroy(view->foreign_handle);
		view->foreign_handle = NULL;
	}
	capture_window_close(view->capture);
	view->capture = NULL;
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
	if (toplevel == NULL || !toplevel->base->initial_commit) {
		if (visible(view)) {
			style_view(view);
		}
		return;
	}
	struct placement place = config_placement(&view->server->config, view_app_id(view), view_title(view));
	update_decoration(view);
	struct output *target = rule_output(view->server, place.output);
	struct wlr_output *output = target != NULL ? target->device : view_placement_output(view->server);
	if (output != NULL) {
		struct wlr_box bounds;
		output_usable_box(view->server, output, &bounds);
		bounds = view_inset(&view->server->config, bounds);
		wlr_xdg_toplevel_set_bounds(toplevel, bounds.width, bounds.height);
	}
	wlr_xdg_toplevel_set_wm_capabilities(toplevel,
		WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE | WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN);
	wlr_xdg_toplevel_set_size(toplevel, 0, 0);
}

static void handle_request_maximize(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, request_maximize);
	if (view->mapped && !view->dialog) {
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
	bool requested = view->toplevel->requested.fullscreen;
	if (view->mapped && requested && view->allow_fullscreen) {
		struct output *output = output_find(view->server, view->toplevel->requested.fullscreen_output);
		if (output != NULL && output->device != view->output) {
			relocate_view(view, output, visible(view) ? output->workspace : view->workspace);
		}
		set_mode(view, VIEW_FULLSCREEN);
	} else if (view->mapped && !requested && view->mode == VIEW_FULLSCREEN) {
		set_mode(view, VIEW_NORMAL);
	}
	if (view->toplevel->base->initialized) {
		wlr_xdg_surface_schedule_configure(view->toplevel->base);
	}
}

static bool client_can_drag(struct view *view, struct wlr_seat_client *client, uint32_t serial) {
	struct wlr_seat *seat = view->server->seat;
	struct wlr_surface *surface = seat->pointer_state.focused_surface;
	return client == seat->pointer_state.focused_client && surface != NULL &&
		wlr_surface_get_root_surface(surface) == view->surface &&
		wlr_seat_validate_pointer_grab_serial(seat, surface, serial);
}

static void handle_request_move(struct wl_listener *listener, void *data) {
	struct view *view = wl_container_of(listener, view, request_move);
	const struct wlr_xdg_toplevel_move_event *event = data;
	if (client_can_drag(view, event->seat, event->serial)) {
		view_start_drag(view, 0, false);
	}
}

static void handle_request_resize(struct wl_listener *listener, void *data) {
	struct view *view = wl_container_of(listener, view, request_resize);
	const struct wlr_xdg_toplevel_resize_event *event = data;
	if (client_can_drag(view, event->seat, event->serial)) {
		view_start_drag(view, event->edges, false);
	}
}

static void refresh_dialog(struct view *view, bool reclassify) {
	if (!view->mapped || view->unmanaged || view->server->stopping) {
		return;
	}
	bool new_dialog = !view->dialog || reclassify;
	view->dialog = true;
	view->allow_fullscreen = false;
	struct placement place = config_placement(&view->server->config, view_app_id(view), view_title(view));
	struct view *parent = view_parent(view);
	struct output *output = parent != NULL ? output_find(view->server, parent->output) : NULL;
	bool moved = output != NULL && (view->output != parent->output || view->workspace != parent->workspace) &&
		place.output == NULL && (place.fields & RULE_WORKSPACE) == 0;
	if (moved) {
		relocate_view(view, output, parent->workspace);
	}
	if (new_dialog || moved) {
		if ((place.fields & RULE_FLOATING) == 0) {
			view->floating = true;
		}
		set_mode(view, VIEW_NORMAL);
		if (view->floating) {
			center_floating(view, parent);
			if (visible(view)) {
				present(view, view->float_box, ANIM_MOVE);
			}
		}
	}
	if (visible(view)) {
		raise_with_dialogs(view, 0);
	}
}

static void xdg_set_parent(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, set_parent);
	if (view->toplevel->parent != NULL) {
		refresh_dialog(view, false);
	}
}

static void handle_dialog_modal(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, dialog_modal);
	if (view->xdg_dialog->modal || view->toplevel->parent != NULL) { refresh_dialog(view, false); }
}

static void handle_dialog_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, dialog_destroy);
	wl_list_remove(&view->dialog_modal.link); wl_list_remove(&view->dialog_destroy.link);
	view->xdg_dialog = NULL;
}

static void handle_new_dialog(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_xdg_dialog_v1 *dialog = data;
	struct wlr_scene_tree *tree = dialog->xdg_toplevel->base->data;
	if (tree != NULL) {
		struct view *view = tree->node.data;
		view->xdg_dialog = dialog;
		listen_for(&dialog->events.set_modal, &view->dialog_modal, handle_dialog_modal);
		listen_for(&dialog->events.destroy, &view->dialog_destroy, handle_dialog_destroy);
		if (dialog->modal) { refresh_dialog(view, false); }
	}
}

static void handle_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, destroy);
	detach_decoration(view);
	if (view->xdg_dialog != NULL) { handle_dialog_destroy(&view->dialog_destroy, NULL); }
	wl_list_remove(&view->set_parent.link);
	wl_list_remove(&view->set_title.link);
	wl_list_remove(&view->set_app_id.link);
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

static bool create_view_scene(struct view *view, struct wlr_scene_tree *parent) {
	view->tree = wlr_scene_tree_create(parent);
	if (view->tree == NULL) {
		return false;
	}
	set_shown(view, false);
	/* Snapshot the last buffer before the scene's unmap listener hides it. */
	listen_for(&view->surface->events.unmap, &view->unmap, handle_unmap);
	view->content = view->toplevel != NULL ? wlr_scene_xdg_surface_create(view->tree, view->toplevel->base) :
		wlr_scene_subsurface_tree_create(view->tree, view->surface);
	if (view->content == NULL) {
		wl_list_remove(&view->unmap.link);
		wlr_scene_node_destroy(&view->tree->node);
		view->tree = NULL;
		return false;
	}
	if (!view->unmanaged) {
		view->tree->node.data = view;
	}
	listen_for(&view->surface->events.map, &view->map, handle_map);
	listen_for(&view->surface->events.commit, &view->commit, handle_commit);
	return true;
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
	view->surface = toplevel->base->surface;
	wl_list_init(&view->link);
	if (!create_view_scene(view, server->view_layer)) {
		wl_resource_post_no_memory(toplevel->resource);
		free(view);
		return;
	}
	toplevel->base->data = view->tree;

	listen_for(&toplevel->events.destroy, &view->destroy, handle_destroy);
	listen_for(&toplevel->events.set_parent, &view->set_parent, xdg_set_parent);
	listen_for(&toplevel->events.set_title, &view->set_title, handle_set_title);
	listen_for(&toplevel->events.set_app_id, &view->set_app_id, handle_set_app_id);
	listen_for(&toplevel->events.request_move, &view->request_move, handle_request_move);
	listen_for(&toplevel->events.request_resize, &view->request_resize, handle_request_resize);
	listen_for(&toplevel->events.request_maximize, &view->request_maximize, handle_request_maximize);
	listen_for(&toplevel->events.request_fullscreen, &view->request_fullscreen, handle_request_fullscreen);
}

#ifdef WLR_HAS_XWAYLAND
static void x11_associate(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, associate);
	view->surface = view->x11->surface;
	view->unmanaged = view->x11->override_redirect;
	wlr_log(WLR_DEBUG, "Associated X11 surface for %s", view->x11->class != NULL ? view->x11->class : "a window");
	struct wlr_scene_tree *layer = view->unmanaged ? view->server->xwayland_layer : view->server->view_layer;
	if (!create_view_scene(view, layer)) {
		wl_resource_post_no_memory(view->surface->resource);
	} else if (view->surface->mapped) {
		handle_map(&view->map, NULL);
	}
}

static void x11_dissociate(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, dissociate);
	if (view->tree != NULL) {
		if (view->mapped) {
			handle_unmap(&view->unmap, NULL);
		}
		wl_list_remove(&view->map.link);
		wl_list_remove(&view->unmap.link);
		wl_list_remove(&view->commit.link);
		wlr_scene_node_destroy(&view->tree->node);
		view->tree = view->content = NULL;
		view->fullscreen_backdrop = NULL;
		view->style = (struct window_style){0};
		view->visual = (struct appearance){0};
		view->box = (struct wlr_box){0};
	}
	view->surface = NULL;
}

static void x11_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, destroy);
	wl_list_remove(&view->set_title.link);
	wl_list_remove(&view->set_app_id.link);
	if (view->surface != NULL) {
		x11_dissociate(&view->dissociate, NULL);
	}
	wl_list_remove(&view->associate.link);
	wl_list_remove(&view->dissociate.link);
	wl_list_remove(&view->destroy.link);
	wl_list_remove(&view->request_configure.link);
	wl_list_remove(&view->set_parent.link);
	wl_list_remove(&view->set_window_type.link);
	wl_list_remove(&view->set_size_hints.link);
	wl_list_remove(&view->set_geometry.link);
	wl_list_remove(&view->request_move.link);
	wl_list_remove(&view->request_resize.link);
	wl_list_remove(&view->request_maximize.link);
	wl_list_remove(&view->request_fullscreen.link);
	view->x11->data = NULL;
	free(view);
}

static void x11_refresh_dialog(struct view *view) {
	if (!view->mapped || view->unmanaged) {
		return;
	}
	bool was_steam_dialog = view->steam_dialog;
	view->steam_dialog |= steam_dialog_window(view->x11);
	if (x11_is_dialog(view)) {
		refresh_dialog(view, view->steam_dialog && !was_steam_dialog);
	}
}

static void x11_set_parent(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, set_parent);
	x11_refresh_dialog(view);
}

static void x11_set_window_type(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, set_window_type);
	x11_refresh_dialog(view);
}

static void x11_set_size_hints(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, set_size_hints);
	x11_refresh_dialog(view);
}

static void x11_request_configure(struct wl_listener *listener, void *data) {
	struct view *view = wl_container_of(listener, view, request_configure);
	const struct wlr_xwayland_surface_configure_event *event = data;
	if (!view->mapped || view->unmanaged) {
		wlr_xwayland_surface_configure(view->x11, event->x, event->y, event->width, event->height);
		return;
	}
	if (view->floating && view->mode == VIEW_NORMAL && view->server->drag_view != view) {
		struct wlr_box *floating = &view->float_box;
		if (!view->dialog && (event->mask & XCB_CONFIG_WINDOW_X)) {
			floating->x = event->x;
		}
		if (!view->dialog && (event->mask & XCB_CONFIG_WINDOW_Y)) {
			floating->y = event->y;
		}
		int width = event->mask & XCB_CONFIG_WINDOW_WIDTH ? event->width : floating->width;
		int height = event->mask & XCB_CONFIG_WINDOW_HEIGHT ? event->height : floating->height;
		struct wlr_box previous = *floating;
		resize_floating(view, floating, width, height);
		if (view->steam_dialog) {
			floating->width = clamp(floating->width, 1, STEAM_DIALOG_WIDTH);
			floating->height = clamp(floating->height, 1, STEAM_DIALOG_HEIGHT);
		}
		if (view->dialog) {
			struct wlr_box area;
			output_usable_box(view->server, view->output, &area);
			int max_width = area.width > 0 ? area.width * 4 / 5 : previous.width;
			int max_height = area.height > 0 ? area.height * 4 / 5 : previous.height;
			floating->width = clamp(floating->width, 1, max_width > 0 ? max_width : 1);
			floating->height = clamp(floating->height, 1, max_height > 0 ? max_height : 1);
			floating->x += (previous.width - floating->width) / 2;
			floating->y += (previous.height - floating->height) / 2;
		}
		reflow(view->server, ANIM_EVENT_COUNT);
	} else {
		/* Respond with the assigned geometry when a tiled client requests its own. */
		struct wlr_box box = view->box;
		wlr_xwayland_surface_configure(view->x11, clamp(box.x, INT16_MIN, INT16_MAX),
			clamp(box.y, INT16_MIN, INT16_MAX), clamp(box.width, 1, UINT16_MAX),
			clamp(box.height, 1, UINT16_MAX));
	}
}

static void x11_set_geometry(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, set_geometry);
	if (view->unmanaged && view->tree != NULL) {
		wlr_scene_node_set_position(&view->tree->node, view->x11->x, view->x11->y);
		input_refresh_pointer(view->server);
	}
}

static bool x11_can_drag(struct view *view) {
	struct wlr_seat_pointer_state *pointer = &view->server->seat->pointer_state;
	return pointer->button_count != 0 && pointer->focused_surface != NULL &&
		wlr_surface_get_root_surface(pointer->focused_surface) == view->surface;
}

static void x11_request_move(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, request_move);
	if (x11_can_drag(view)) {
		view_start_drag(view, 0, false);
	}
}

static void x11_request_resize(struct wl_listener *listener, void *data) {
	struct view *view = wl_container_of(listener, view, request_resize);
	const struct wlr_xwayland_resize_event *event = data;
	if (x11_can_drag(view)) {
		view_start_drag(view, event->edges, false);
	}
}

static void x11_request_maximize(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, request_maximize);
	if (view->mapped && !view->dialog) {
		set_mode(view, view->x11->maximized_horz && view->x11->maximized_vert ?
			VIEW_MAXIMIZED : view->mode == VIEW_MAXIMIZED ? VIEW_NORMAL : view->mode);
	} else if (view->mapped) {
		configure_view(view, view->box);
	}
}

static void x11_request_fullscreen(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, request_fullscreen);
	if (view->mapped) {
		if (view->x11->fullscreen && view->allow_fullscreen) {
			set_mode(view, VIEW_FULLSCREEN);
		} else {
			set_mode(view, view->x11->fullscreen ? view->mode :
				view->mode == VIEW_FULLSCREEN ? VIEW_NORMAL : view->mode);
		}
	}
}

static void handle_new_xwayland_surface(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, new_xwayland_surface);
	struct wlr_xwayland_surface *surface = data;
	struct view *view = calloc(1, sizeof(*view));
	if (view == NULL) {
		wlr_log(WLR_ERROR, "Could not allocate an X11 window");
		wlr_xwayland_surface_close(surface);
		return;
	}
	view->server = server;
	view->x11 = surface;
	surface->data = view;
	wl_list_init(&view->link);
	listen_for(&surface->events.associate, &view->associate, x11_associate);
	listen_for(&surface->events.dissociate, &view->dissociate, x11_dissociate);
	listen_for(&surface->events.destroy, &view->destroy, x11_destroy);
	listen_for(&surface->events.set_title, &view->set_title, handle_set_title);
	listen_for(&surface->events.set_class, &view->set_app_id, handle_set_app_id);
	listen_for(&surface->events.request_configure, &view->request_configure, x11_request_configure);
	listen_for(&surface->events.set_parent, &view->set_parent, x11_set_parent);
	listen_for(&surface->events.set_window_type, &view->set_window_type, x11_set_window_type);
	listen_for(&surface->events.set_size_hints, &view->set_size_hints, x11_set_size_hints);
	listen_for(&surface->events.set_geometry, &view->set_geometry, x11_set_geometry);
	listen_for(&surface->events.request_move, &view->request_move, x11_request_move);
	listen_for(&surface->events.request_resize, &view->request_resize, x11_request_resize);
	listen_for(&surface->events.request_maximize, &view->request_maximize, x11_request_maximize);
	listen_for(&surface->events.request_fullscreen, &view->request_fullscreen, x11_request_fullscreen);
}

static bool xwayland_global_filter(const struct wl_client *client, const struct wl_global *global,
		void *data) {
	struct server *server = data;
	struct wlr_xwayland *xwayland = server->xwayland;
	if (xwayland->shell_v1 == NULL || global != xwayland->shell_v1->global) {
		return true;
	}
	return xwayland->server != NULL && client == xwayland->server->client;
}

static void handle_xwayland_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, xwayland_destroy);
	wl_display_set_global_filter(server->display, NULL, NULL);
	wl_list_remove(&server->new_xwayland_surface.link);
	wl_list_remove(&server->xwayland_destroy.link);
	server->xwayland = NULL;
	unsetenv("DISPLAY");
}
#endif

bool view_enable_xwayland(struct server *server) {
#ifdef WLR_HAS_XWAYLAND
	server->xwayland_layer = wlr_scene_tree_create(server->desktop_layer);
	if (server->xwayland_layer == NULL) {
		return false;
	}
	wlr_scene_node_place_below(&server->xwayland_layer->node, &server->shell_layers[3]->node);
	server->xwayland = wlr_xwayland_create(server->display, server->compositor, true);
	if (server->xwayland == NULL) {
		wlr_log(WLR_ERROR, "Could not initialize XWayland. Check the xorg-xwayland installation.");
		return false;
	}
	listen_for(&server->xwayland->events.new_surface, &server->new_xwayland_surface, handle_new_xwayland_surface);
	listen_for(&server->xwayland->events.destroy, &server->xwayland_destroy, handle_xwayland_destroy);
	wl_display_set_global_filter(server->display, xwayland_global_filter, server);
	wlr_xwayland_set_seat(server->xwayland, server->seat);
	if (setenv("DISPLAY", server->xwayland->display_name, 1) != 0) {
		wlr_log_errno(WLR_ERROR, "Could not set DISPLAY for X11 clients");
		return false;
	}
	return true;
#else
	(void)server;
	wlr_log(WLR_ERROR, "This wlroots build has no XWayland support");
	return false;
#endif
}

void view_stop_xwayland(struct server *server) {
#ifdef WLR_HAS_XWAYLAND
	if (server->xwayland != NULL) {
		wlr_xwayland_destroy(server->xwayland);
	}
#else
	(void)server;
#endif
}

static void configure_popup(struct popup *popup) {
	if (popup->tree == NULL) {
		return;
	}
	struct wlr_box layer_box;
	if (layer_popup_box(popup->server, popup->xdg->parent, &layer_box)) {
		wlr_xdg_popup_unconstrain_from_box(popup->xdg, &layer_box);
		return;
	}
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
			output = view_placement_output(view->server);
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

void view_add_popup(struct server *server, struct wlr_xdg_popup *xdg, struct wlr_scene_tree *parent) {
	struct popup *popup = calloc(1, sizeof(*popup));
	if (popup == NULL) {
		wl_resource_post_no_memory(xdg->resource);
		return;
	}
	popup->server = server;
	popup->xdg = xdg;
	popup->tree = wlr_scene_xdg_surface_create(parent, xdg->base);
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

static void handle_new_popup(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, new_popup);
	struct wlr_xdg_popup *xdg = data;
	if (xdg->parent == NULL) {
		/* A layer-shell popup receives its parent in get_popup. */
		return;
	}
	struct wlr_xdg_surface *parent = wlr_xdg_surface_try_from_wlr_surface(xdg->parent);
	if (parent == NULL || parent->data == NULL) {
		wlr_xdg_popup_destroy(xdg);
		return;
	}
	view_add_popup(server, xdg, parent->data);
}

bool view_init(struct server *server) {
	wl_list_init(&server->views);
	wl_list_init(&server->focus_order);
	server->shell = wlr_xdg_shell_create(server->display, 5);
	if (server->shell == NULL) {
		wlr_log(WLR_ERROR, "Could not create xdg-shell");
		return false;
	}
	server->foreign_toplevels = wlr_foreign_toplevel_manager_v1_create(server->display);
	if (server->foreign_toplevels == NULL) {
		wlr_log(WLR_ERROR, "Could not initialize the foreign toplevel protocol");
		return false;
	}
	listen_for(&server->shell->events.new_toplevel, &server->new_toplevel, handle_new_toplevel);
	listen_for(&server->shell->events.new_popup, &server->new_popup, handle_new_popup);
	listen_for(&server->output_layout->events.change, &server->layout_change, handle_layout_change);
	struct wlr_xdg_decoration_manager_v1 *decorations = wlr_xdg_decoration_manager_v1_create(server->display);
	struct wlr_xdg_wm_dialog_v1 *dialogs = wlr_xdg_wm_dialog_v1_create(server->display, 1);
	if (decorations == NULL || dialogs == NULL) {
		wlr_log(WLR_ERROR, "Could not create xdg-decoration or xdg-dialog");
		return false;
	}
	listen_for(&dialogs->events.new_dialog, &server->new_dialog, handle_new_dialog);
	listen_for(&decorations->events.new_toplevel_decoration, &server->new_decoration, handle_new_decoration);
	return true;
}

void view_finish(struct server *server) {
	if (server->new_dialog.notify != NULL) {
		wl_list_remove(&server->new_dialog.link);
	}
	if (server->new_decoration.notify != NULL) {
		wl_list_remove(&server->new_decoration.link);
	}
	if (server->layout_idle != NULL) {
		wl_event_source_remove(server->layout_idle);
	}
	if (server->shell != NULL) {
		wl_list_remove(&server->layout_change.link);
		wl_list_remove(&server->new_toplevel.link);
		wl_list_remove(&server->new_popup.link);
	}
}
