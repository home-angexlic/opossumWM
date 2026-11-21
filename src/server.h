/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_SERVER_H
#define OPOSSUMWM_SERVER_H

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>
#include "config.h"

struct input_keyboard;
struct wlr_surface;
struct view;
struct wlr_output;

struct workspace {
	struct view *focused;
	enum layout_kind layout;
	int split;
};

struct server {
	struct wl_display *display;
	struct wlr_backend *backend;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
	struct wlr_output_layout *output_layout;
	struct wlr_scene *scene;
	struct wlr_scene_tree *view_layer, *ghost_layer;
	struct wl_list ghosts;
	size_t ghost_count, ghost_pixels;
#ifndef OPOSSUMWM_SCENEFX
	struct wlr_buffer *shadow_textures[8];
	float shadow_rgb[3], shadow_softness;
#endif
	struct config config;
	struct effect_overrides effect_overrides;
	const char *config_path;
	bool config_optional;
	int workspace_slide_x, workspace_slide_y;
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
	struct workspace workspaces[WORKSPACE_COUNT];
	unsigned int workspace;
	struct view *scratchpad;

	struct view *drag_view;
	struct wlr_box drag_box;
	double drag_x, drag_y;
	uint32_t drag_edges;
	uint32_t blocked_button;

	struct wl_event_source *layout_idle;
	struct wl_listener layout_change;
	bool nested;
	bool stopping;
	bool backend_lost;

	/* The first button press keeps its original surface until the last release. */
	struct view *pointer_view;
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
bool server_shell(const char *command);
void server_reload_config(struct server *server);
bool output_init(struct server *server);
void output_update_config(struct server *server, const struct config *previous);
void output_finish(struct server *server);
bool input_init(struct server *server);
void input_finish(struct server *server);
void input_focus_surface(struct server *server, struct wlr_surface *surface);
void input_refresh_pointer(struct server *server);
void input_cancel_pointer_grab(struct server *server);
bool view_init(struct server *server);
void view_update_config(struct server *server, const struct config *previous);
void view_finish(struct server *server);
bool view_effects_frame(struct server *server, struct wlr_output *output, uint64_t now);
void view_focus(struct server *server, struct view *view);
void view_focus_next(struct server *server);
void view_close_focused(struct server *server);
void view_switch_workspace(struct server *server, unsigned int index);
void view_send_to_workspace(struct server *server, unsigned int index);
void view_cycle_layout(struct server *server);
void view_toggle_floating(struct server *server);
void view_toggle_fullscreen(struct server *server);
void view_toggle_maximized(struct server *server);
void view_toggle_scratchpad(struct server *server);
void view_store_scratchpad(struct server *server);
void view_direction(struct server *server, int dx, int dy, bool move, bool resize);
void view_output_removed(struct server *server, struct wlr_output *output);
bool view_start_drag(struct view *view, uint32_t edges);
void view_drag_motion(struct server *server);
void view_end_drag(struct server *server, bool relocate);
struct view *view_at(struct server *server, double x, double y,
	struct wlr_surface **surface, double *sx, double *sy);

#endif
