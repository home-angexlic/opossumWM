/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_CAPTURE_H
#define OPOSSUMWM_CAPTURE_H

#include <stdbool.h>

struct capture_window;
struct server;
struct wlr_surface;
struct wlr_xdg_surface;

bool capture_init(struct server *server);
void capture_finish(struct server *server);
void capture_stop_windows(struct server *server);
struct capture_window *capture_window_open(struct server *server, struct wlr_surface *surface,
	struct wlr_xdg_surface *xdg, const char *title, const char *app_id);
void capture_window_update(struct capture_window *window, const char *title, const char *app_id);
void capture_window_close(struct capture_window *window);

#endif
