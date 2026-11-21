/* SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include "server.h"

struct view {
	struct wl_list link;
	struct server *server;
	struct wlr_xdg_toplevel *toplevel;
	struct wlr_scene_tree *tree;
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

void view_focus(struct server *server, struct view *view) {
	if (server->stopping) {
		return;
	}
	if (server->focused_view != view) {
		if (wlr_seat_keyboard_has_grab(server->seat)) {
			wlr_seat_keyboard_end_grab(server->seat);
		}
		if (server->focused_view != NULL && server->focused_view->toplevel->base->initialized) {
			wlr_xdg_toplevel_set_activated(server->focused_view->toplevel, false);
		}
		server->focused_view = view;
		if (view != NULL) {
			wlr_scene_node_raise_to_top(&view->tree->node);
			wlr_xdg_toplevel_set_activated(view->toplevel, true);
		}
	}
	input_focus_surface(server, view != NULL ? view->toplevel->base->surface : NULL);
}

void view_focus_next(struct server *server) {
	if (wl_list_empty(&server->views)) {
		return;
	}
	struct view *focused = server->focused_view;
	struct wl_list *next = focused != NULL ? focused->link.next : server->views.next;
	if (next == &server->views) {
		next = next->next;
	}
	struct view *view = wl_container_of(next, view, link);
	view_focus(server, view);
	input_refresh_pointer(server);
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

static int placement_offset(int available, int window, int cascade) {
	int room = available - window;
	if (room <= 0) {
		return 0;
	}
	int offset = room / 2 + cascade;
	if (offset < 0) {
		return 0;
	}
	return offset < room ? offset : room;
}

static void handle_map(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, map);
	struct server *server = view->server;
	struct wlr_output *output = placement_output(server);
	if (output != NULL) {
		struct wlr_box area;
		wlr_output_layout_get_box(server->output_layout, output, &area);
		const struct wlr_box *window = &view->toplevel->base->geometry;
		int cascade = (int)(server->next_placement++ % 5) * 24 - 48;
		wlr_scene_node_set_position(&view->tree->node,
			area.x + placement_offset(area.width, window->width, cascade),
			area.y + placement_offset(area.height, window->height, cascade));
	}
	wl_list_insert(&server->views, &view->link);
	view_focus(server, view);
	input_refresh_pointer(server);
	wlr_log(WLR_DEBUG, "Mapped %s", view->toplevel->app_id != NULL ? view->toplevel->app_id : "a window");
}

static void handle_unmap(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, unmap);
	struct server *server = view->server;
	wl_list_remove(&view->link);
	wl_list_init(&view->link);
	if (server->focused_view == view) {
		/* The surface is withdrawing, so leave its pending state alone. */
		if (!server->stopping && wlr_seat_keyboard_has_grab(server->seat)) {
			wlr_seat_keyboard_end_grab(server->seat);
		}
		server->focused_view = NULL;
		struct view *next = NULL;
		if (!wl_list_empty(&server->views)) {
			next = wl_container_of(server->views.next, next, link);
		}
		view_focus(server, next);
	}
	input_refresh_pointer(server);
}

static void handle_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, commit);
	struct wlr_xdg_toplevel *toplevel = view->toplevel;
	if (!toplevel->base->initial_commit) {
		return;
	}

	struct wlr_output *output = placement_output(view->server);
	if (output != NULL) {
		struct wlr_box bounds;
		wlr_output_layout_get_box(view->server->output_layout, output, &bounds);
		wlr_xdg_toplevel_set_bounds(toplevel, bounds.width, bounds.height);
	}
	wlr_xdg_toplevel_set_wm_capabilities(toplevel, 0);
	wlr_xdg_toplevel_set_size(toplevel, 0, 0);
}

static void handle_request_maximize(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, request_maximize);
	if (view->toplevel->base->initialized) {
		wlr_xdg_surface_schedule_configure(view->toplevel->base);
	}
}

static void handle_request_fullscreen(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, request_fullscreen);
	if (view->toplevel->base->initialized) {
		wlr_xdg_surface_schedule_configure(view->toplevel->base);
	}
}

static void handle_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct view *view = wl_container_of(listener, view, destroy);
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
	view->tree = wlr_scene_xdg_surface_create(&server->scene->tree, toplevel->base);
	if (view->tree == NULL) {
		wl_resource_post_no_memory(toplevel->resource);
		free(view);
		return;
	}
	view->tree->node.data = view;
	toplevel->base->data = view->tree;

	wl_list_init(&view->link);
	listen_for(&toplevel->base->surface->events.map, &view->map, handle_map);
	listen_for(&toplevel->base->surface->events.unmap, &view->unmap, handle_unmap);
	listen_for(&toplevel->base->surface->events.commit, &view->commit, handle_commit);
	listen_for(&toplevel->events.destroy, &view->destroy, handle_destroy);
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
	return true;
}

void view_finish(struct server *server) {
	if (server->shell != NULL) {
		wl_list_remove(&server->new_toplevel.link);
		wl_list_remove(&server->new_popup.link);
	}
}
