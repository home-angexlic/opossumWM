/* SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/util/log.h>
#include "capture.h"
#include "scene.h"
#include "server.h"

struct lock_surface {
	struct server *server;
	struct wlr_session_lock_surface_v1 *surface;
	struct wlr_scene_tree *tree;
	int width, height;
	struct wl_list link;
	struct wl_listener map, unmap, destroy;
};

struct wlr_surface *lock_keyboard_surface(struct server *server) {
	struct wlr_output *output = view_placement_output(server);
	struct wlr_surface *fallback = NULL;
	struct lock_surface *lock;
	wl_list_for_each(lock, &server->lock_surfaces, link) {
		if (!lock->surface->surface->mapped || !lock->surface->output->enabled) {
			continue;
		}
		fallback = lock->surface->surface;
		if (lock->surface->output == output) {
			return fallback;
		}
	}
	return fallback;
}

bool lock_allows_surface(struct server *server, struct wlr_surface *surface) {
	if (!server->locked) {
		return true;
	}
	if (surface == NULL) {
		return false;
	}
	struct wlr_surface *root = wlr_surface_get_root_surface(surface);
	struct lock_surface *lock;
	wl_list_for_each(lock, &server->lock_surfaces, link) {
		if (lock->surface->surface == root && root->mapped && lock->surface->output->enabled) {
			return true;
		}
	}
	return false;
}

static void refresh_focus(struct server *server) {
	if (!server->stopping && server->locked) {
		input_focus_surface(server, lock_keyboard_surface(server));
		input_refresh_pointer(server);
	}
}

static void arrange_surface(struct lock_surface *lock) {
	struct wlr_box box;
	wlr_output_layout_get_box(lock->server->output_layout, lock->surface->output, &box);
	if (wlr_box_empty(&box)) {
		return;
	}
	wlr_scene_node_set_position(&lock->tree->node, box.x, box.y);
	if (lock->width != box.width || lock->height != box.height) {
		lock->width = box.width;
		lock->height = box.height;
		wlr_scene_subsurface_tree_set_clip(&lock->tree->node,
			&(struct wlr_box){0, 0, box.width, box.height});
		wlr_session_lock_surface_v1_configure(lock->surface, box.width, box.height);
	}
}

void lock_arrange(struct server *server) {
	if (!server->locked) {
		return;
	}
	struct lock_surface *lock;
	wl_list_for_each(lock, &server->lock_surfaces, link) {
		arrange_surface(lock);
	}
}

void lock_maybe_ack(struct server *server) {
	if (server->stopping || !server->lock_ack_pending || !output_lock_presented(server)) {
		return;
	}
	server->lock_ack_pending = false;
	wlr_session_lock_v1_send_locked(server->session_lock);
	wlr_log(WLR_DEBUG, "Session lock has been presented on all outputs");
}

static void handle_map(struct wl_listener *listener, void *data) {
	(void)data;
	struct lock_surface *lock = wl_container_of(listener, lock, map);
	refresh_focus(lock->server);
}

static void handle_unmap(struct wl_listener *listener, void *data) {
	(void)data;
	struct lock_surface *lock = wl_container_of(listener, lock, unmap);
	refresh_focus(lock->server);
}

static void handle_surface_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct lock_surface *lock = wl_container_of(listener, lock, destroy);
	struct server *server = lock->server;
	wl_list_remove(&lock->link);
	wl_list_remove(&lock->map.link);
	wl_list_remove(&lock->unmap.link);
	wl_list_remove(&lock->destroy.link);
	wlr_scene_node_destroy(&lock->tree->node);
	free(lock);
	refresh_focus(server);
}

static void handle_new_surface(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, new_lock_surface);
	struct wlr_session_lock_surface_v1 *surface = data;
	struct lock_surface *lock = calloc(1, sizeof(*lock));
	if (lock == NULL) {
		wl_resource_post_no_memory(surface->resource);
		return;
	}
	lock->server = server;
	lock->surface = surface;
	lock->tree = wlr_scene_subsurface_tree_create(server->lock_layer, surface->surface);
	if (lock->tree == NULL) {
		free(lock);
		wl_resource_post_no_memory(surface->resource);
		return;
	}
	wl_list_insert(&server->lock_surfaces, &lock->link);
	listen_for(&surface->surface->events.map, &lock->map, handle_map);
	listen_for(&surface->surface->events.unmap, &lock->unmap, handle_unmap);
	listen_for(&surface->events.destroy, &lock->destroy, handle_surface_destroy);
	arrange_surface(lock);
}

static void handle_unlock(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, unlock);
	input_reset_focus(server);
	server->locked = false;
	wlr_scene_node_set_enabled(&server->lock_layer->node, false);
	wlr_scene_node_set_enabled(&server->desktop_layer->node, true);
	layer_refresh_focus(server);
	view_restore_focus(server);
	input_refresh_pointer(server);
	wlr_log(WLR_DEBUG, "Session unlocked");
}

static void handle_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, lock_destroy);
	wl_list_remove(&server->new_lock_surface.link);
	wl_list_remove(&server->unlock.link);
	wl_list_remove(&server->lock_destroy.link);
	server->session_lock = NULL;
	server->lock_ack_pending = false;
	if (server->locked && !server->stopping) {
		/* A locker disconnect is not an unlock. The black scene stays enabled. */
		input_reset_focus(server);
		wlr_log(WLR_INFO, "The lock client disconnected; the session remains locked");
	}
}

static void handle_lock(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, new_session_lock);
	struct wlr_session_lock_v1 *lock = data;
	if (server->locked || server->stopping) {
		wlr_session_lock_v1_destroy(lock);
		return;
	}
	view_end_drag(server, false);
	view_overview_finish(server, false);
	view_focus(server, NULL);
	server->focused_layer = NULL;
	server->pending_activation = NULL;
	input_reset_focus(server);
	server->locked = true;
	capture_stop_windows(server);
	server->session_lock = lock;
	server->lock_ack_pending = true;
	effects_clear_snapshots(server, NULL);
	wlr_scene_node_set_enabled(&server->desktop_layer->node, false);
	wlr_scene_node_set_enabled(&server->lock_layer->node, true);
	listen_for(&lock->events.new_surface, &server->new_lock_surface, handle_new_surface);
	listen_for(&lock->events.unlock, &server->unlock, handle_unlock);
	listen_for(&lock->events.destroy, &server->lock_destroy, handle_destroy);
	output_begin_lock(server);
	lock_maybe_ack(server);
}

bool lock_init(struct server *server) {
	wl_list_init(&server->lock_surfaces);
	server->lock_layer = wlr_scene_tree_create(&server->scene->tree);
	if (server->lock_layer == NULL) {
		return false;
	}
	wlr_scene_node_set_enabled(&server->lock_layer->node, false);
	struct wlr_session_lock_manager_v1 *manager = wlr_session_lock_manager_v1_create(server->display);
	if (manager == NULL) {
		return false;
	}
	listen_for(&manager->events.new_lock, &server->new_session_lock, handle_lock);
	return true;
}

void lock_finish(struct server *server) {
	if (server->new_session_lock.notify != NULL) {
		wl_list_remove(&server->new_session_lock.link);
	}
}
