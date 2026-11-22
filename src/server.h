/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_SERVER_H
#define OPOSSUMWM_SERVER_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <wayland-server-core.h>
#include "config.h"

struct input_keyboard;
struct layer_surface;
struct wlr_surface;
struct view;
struct output;
struct wlr_output;
struct wlr_xdg_popup;

struct server {
	struct wl_display *display;
	FILE *frame_trace;
	struct wlr_backend *backend;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
	struct wlr_compositor *compositor;
	struct wlr_xwayland *xwayland;
	struct wlr_scene_tree *xwayland_layer;
	struct wlr_output_layout *output_layout;
	struct wlr_scene *scene;
	struct wlr_scene_tree *view_layer, *dialog_layer, *ghost_layer;
	struct wlr_scene_tree *desktop_layer, *fullscreen_layer, *shell_layers[4];
	struct wlr_scene_tree *lock_layer;
	struct wlr_session_lock_v1 *session_lock;
	struct wlr_idle_notifier_v1 *idle_notifier;
	struct wl_list lock_surfaces;
	bool locked, lock_ack_pending;
	struct wl_list ghosts;
	size_t ghost_count, ghost_pixels;
	struct wlr_buffer *border_gradients[BORDER_GRADIENT_STEPS];
#ifndef OPOSSUMWM_SCENEFX
	struct wlr_buffer *shadow_textures[8];
	float shadow_rgb[3], shadow_softness;
#endif
	struct config config;
	struct effect_overrides effect_overrides;
	const char *config_path;
	bool config_optional;
	struct wlr_scene_output_layout *scene_layout;
	struct wlr_seat *seat;
	struct wlr_cursor *cursor;
	struct wlr_relative_pointer_manager_v1 *relative_pointer;
	struct wlr_pointer_constraints_v1 *pointer_constraints;
	struct wlr_pointer_constraint_v1 *active_constraint;
	struct wl_listener new_pointer_constraint, active_constraint_destroy;
	struct wlr_output *split_drag_output;
	bool split_drag_horizontal;
	double split_drag_start;
	int split_drag_ratio, split_drag_length, split_drag_pending;
	struct wlr_xcursor_manager *cursor_theme;
	struct wlr_xdg_shell *shell;
	struct wlr_foreign_toplevel_manager_v1 *window_overview;
	struct view *pending_activation, *overview_selected;
	struct wl_list overview_windows;
	struct wlr_scene_buffer *overview_panel;
	struct wlr_box overview_box;
	size_t overview_first, overview_count, overview_columns;
	struct animation overview_motion;
	double overview_start_scale;
	struct wlr_output *overview_output;
	bool overview_hold_alt;
	struct wl_event_source *pointer_refresh;

	struct wl_list outputs;
	struct wl_list views;
	struct wl_list capture_windows;
	struct wlr_ext_foreign_toplevel_list_v1 *capture_toplevels;
	struct wl_list keyboards;
	struct wl_list pointers;
	struct wl_list layers;
	struct view *focused_view;
	struct layer_surface *focused_layer;
	struct input_keyboard *active_keyboard;
	xkb_layout_index_t keyboard_group;
	struct wlr_output *selected_output;
	bool keyboard_monitor_selected;
	struct wlr_ext_workspace_manager_v1 *workspace_manager;
	struct view *scratchpad;

	struct view *drag_view;
	struct wlr_box drag_box;
	double drag_x, drag_y;
	uint32_t drag_edges;
	bool drag_retile;
	uint32_t blocked_button;

	struct wl_event_source *layout_idle;
	struct wl_listener layout_change;
	bool nested;
	bool explicit_sync;
	bool stopping;
	bool backend_lost;

	/* The first button press keeps its original surface until the last release. */
	struct view *pointer_view;
	bool pointer_grab;
	double pointer_origin_x;
	double pointer_origin_y;

	struct wl_listener backend_destroy;
	struct wl_listener new_output;
	struct wl_listener new_input;
	struct wl_listener new_toplevel, new_dialog;
	struct wl_listener new_decoration;
	struct wl_listener capture_request;
	struct wl_listener new_popup;
	struct wl_listener new_layer_surface;
	struct wl_listener workspace_commit;
	struct wl_listener new_session_lock, new_lock_surface, unlock, lock_destroy;
	struct wl_listener new_xwayland_surface, xwayland_destroy;
	struct wl_listener motion;
	struct wl_listener motion_absolute;
	struct wl_listener button;
	struct wl_listener axis;
	struct wl_listener pointer_frame;
	struct wl_listener pointer_focus;
	struct wl_listener request_cursor;
	struct wl_listener request_selection, request_primary_selection;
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
void output_usable_box(struct server *server, struct wlr_output *device, struct wlr_box *box);
void output_set_usable_box(struct server *server, struct wlr_output *device, struct wlr_box box);
void output_begin_lock(struct server *server);
bool output_lock_presented(struct server *server);
void output_update_config(struct server *server, const struct config *previous);
void output_finish(struct server *server);
bool input_init(struct server *server);
void input_update_config(struct server *server, const struct config *previous);
void input_finish(struct server *server);
void input_focus_surface(struct server *server, struct wlr_surface *surface);
void input_refresh_pointer(struct server *server);
void input_cancel_pointer_grab(struct server *server);
void input_reset_focus(struct server *server);
bool layer_init(struct server *server);
void layer_finish(struct server *server);
void layer_arrange(struct server *server);
bool layer_effects_frame(struct server *server, struct wlr_output *output, uint64_t now);
void layer_output_removed(struct server *server, struct wlr_output *output);
bool layer_popup_box(struct server *server, struct wlr_surface *surface, struct wlr_box *box);
void layer_pointer_focus(struct server *server, struct wlr_surface *surface);
void layer_refresh_focus(struct server *server);
struct wlr_surface *layer_keyboard_surface(struct server *server);
bool workspaces_init(struct server *server);
void workspaces_finish(struct server *server);
void workspace_output_added(struct output *output);
void workspace_output_removed(struct output *output);
void workspace_update_active(struct output *output);
bool lock_init(struct server *server);
void lock_finish(struct server *server);
void lock_arrange(struct server *server);
void lock_maybe_ack(struct server *server);
struct wlr_surface *lock_keyboard_surface(struct server *server);
bool lock_allows_surface(struct server *server, struct wlr_surface *surface);
bool view_init(struct server *server);
bool view_enable_xwayland(struct server *server);
void view_stop_xwayland(struct server *server);
void view_update_config(struct server *server, const struct config *previous);
void view_finish(struct server *server);
void view_schedule_layout(struct server *server);
void view_restore_focus(struct server *server);
bool view_activate_pending(struct server *server);
void view_overview_step(struct server *server, bool backward, bool hold_alt);
void view_overview_finish(struct server *server, bool activate);
void view_overview_click(struct server *server);
void view_focus_monitor(struct server *server, bool next);
struct wlr_output *view_placement_output(struct server *server);
void view_add_popup(struct server *server, struct wlr_xdg_popup *xdg, struct wlr_scene_tree *parent);
bool view_effects_frame(struct server *server, struct wlr_output *output, uint64_t now);
void view_focus(struct server *server, struct view *view);
bool view_blocks_input(struct view *view);
void view_focus_next(struct server *server);
void view_close_focused(struct server *server);
void view_switch_workspace(struct output *output, unsigned int index, bool focus);
void view_switch_workspace_key(struct server *server, unsigned int index);
void view_send_to_workspace(struct server *server, unsigned int index);
void view_cycle_layout(struct server *server);
void view_promote_to_master(struct server *server);
void view_adjust_master_count(struct server *server, int amount);
void view_toggle_floating(struct server *server);
void view_toggle_fullscreen(struct server *server);
void view_toggle_maximized(struct server *server);
void view_toggle_scratchpad(struct server *server);
void view_store_scratchpad(struct server *server);
void view_direction(struct server *server, int dx, int dy, bool move, bool resize);
void view_output_removed(struct output *output);
bool view_fullscreen_cursor_box(struct server *server, struct wlr_box *box);
bool view_start_split_drag(struct server *server, struct view *view);
void view_split_drag_motion(struct server *server);
void view_apply_split_drag(struct output *output);
bool view_start_drag(struct view *view, uint32_t edges, bool detach);
void view_drag_motion(struct server *server);
void view_end_drag(struct server *server, bool relocate);
struct view *view_at(struct server *server, double x, double y,
	struct wlr_surface **surface, double *sx, double *sy);
bool view_surface_coords(struct view *view, struct wlr_surface *surface,
	double x, double y, double *sx, double *sy);

#endif
