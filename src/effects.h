/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_EFFECTS_H
#define OPOSSUMWM_EFFECTS_H

#include "animation.h"

struct server;
struct wlr_backend;
struct wlr_output;
struct wlr_renderer;
struct wlr_scene_tree;

struct effect_options {
	unsigned int milliseconds;
	enum animation_curve curve;
	bool slide, decorations, shadows, blur;
	float inactive_opacity, blur_strength;
	int blur_radius, blur_passes;
};

struct window_style {
#ifdef OPOSSUMWM_SCENEFX
	struct wlr_scene_rect *border;
	struct wlr_scene_shadow *shadow;
	struct wlr_scene_blur *blur;
#else
	struct wlr_scene_rect *borders[4];
	struct wlr_scene_tree *shadow;
	struct wlr_scene_buffer *shadow_parts[8];
#endif
	struct wlr_box clip;
};

struct effect_options effects_default_options(void);
struct wlr_renderer *effects_create_renderer(struct wlr_backend *backend);
bool effects_init(struct server *server);
void effects_finish(struct server *server);
void effects_window_init(struct server *server, struct window_style *style,
	struct wlr_scene_tree *tree);
void effects_window_update(const struct effect_options *options, struct window_style *style,
	struct wlr_scene_tree *content, struct wlr_box geometry, float life, float focus,
	bool framed, bool floating);
void effects_window_buffers(const struct effect_options *options, struct wlr_scene_tree *content,
	struct wlr_box geometry, float life, float focus, bool framed, bool floating);
void effects_snapshot(struct server *server, struct wlr_output *output,
	struct wlr_scene_tree *content, struct appearance from, int dx, int dy);
bool effects_frame(struct server *server, struct wlr_output *output, uint64_t now);
void effects_clear_snapshots(struct server *server, struct wlr_output *output);
void effects_schedule(struct wlr_output *output);

#endif
