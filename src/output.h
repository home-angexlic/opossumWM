/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_OUTPUT_H
#define OPOSSUMWM_OUTPUT_H

#include "server.h"

struct workspace {
	struct view *focused;
	struct wlr_ext_workspace_handle_v1 *handle;
	enum layout_kind layout;
	int split, master_count;
};

struct output {
	struct wl_list link;
	struct server *server;
	struct wlr_output *device;
	struct wlr_scene_output *scene_output;
	struct wlr_scene_rect *background;
	struct wlr_scene_rect *lock_blank;
	struct wlr_box usable;
	bool usable_set;
	bool lock_waiting, lock_submitted;
	uint32_t lock_commit_seq;
	struct workspace workspaces[WORKSPACE_COUNT];
	unsigned int workspace;
	struct wlr_ext_workspace_group_handle_v1 *workspace_group;
	struct wl_listener frame;
	struct wl_listener present;
	struct wl_listener request_state;
	struct wl_listener destroy;
};

struct wlr_output_mode *output_configured_mode(struct wlr_output *device, const struct output_rule *rule);

void output_reload_mode_and_scale(struct output *output, const struct output_rule *before, const struct output_rule *after);

struct output *output_find(struct server *server, struct wlr_output *device);

#endif
