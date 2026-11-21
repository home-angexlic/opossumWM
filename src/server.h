/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_SERVER_H
#define OPOSSUMWM_SERVER_H

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

struct input_keyboard;
struct wlr_surface;
struct view;

struct server {
	struct wl_display *display;
	struct wlr_backend *backend;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
	struct wlr_output_layout *output_layout;
	struct wlr_scene *scene;
	struct wlr_scene_output_layout *scene_layout;
	struct wlr_seat *seat;
	struct wlr_cursor *cursor;
	struct wlr_xcursor_manager *cursor_theme;
	struct wlr_xdg_shell *shell;
	struct wl_event_source *pointer_refresh;

	struct wl_list outputs;
	struct wl_list views;
	struct wl_list keyboards;
	struct wl_list pointers;
	struct view *focused_view;
	struct input_keyboard *active_keyboard;
	unsigned int next_placement;
	bool nested;
	bool stopping;
	bool backend_lost;

	/* The first button press keeps its original surface until the last release. */
	bool pointer_locked;
	double pointer_origin_x;
	double pointer_origin_y;

	struct wl_listener backend_destroy;
	struct wl_listener new_output;
	struct wl_listener new_input;
	struct wl_listener new_toplevel;
	struct wl_listener new_popup;
	struct wl_listener motion;
	struct wl_listener motion_absolute;
	struct wl_listener button;
	struct wl_listener axis;
	struct wl_listener pointer_frame;
	struct wl_listener pointer_focus;
	struct wl_listener request_cursor;
	struct wl_listener request_selection;
};

static inline void listen_for(struct wl_signal *signal,
		struct wl_listener *listener, wl_notify_func_t handler) {
	listener->notify = handler;
	wl_signal_add(signal, listener);
}

bool server_spawn(char *const argv[]);
bool output_init(struct server *server);
void output_finish(struct server *server);
bool input_init(struct server *server);
void input_finish(struct server *server);
void input_focus_surface(struct server *server, struct wlr_surface *surface);
void input_refresh_pointer(struct server *server);
bool view_init(struct server *server);
void view_finish(struct server *server);
void view_focus(struct server *server, struct view *view);
void view_focus_next(struct server *server);
void view_close_focused(struct server *server);
struct view *view_at(struct server *server, double x, double y,
	struct wlr_surface **surface, double *sx, double *sy);

#endif
