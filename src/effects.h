/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_EFFECTS_H
#define OPOSSUMWM_EFFECTS_H

#include "animation.h"

struct server;
struct wlr_backend;
struct wlr_output;
struct wlr_renderer;
struct wlr_scene_tree;
struct wlr_surface;

enum border_gradient { GRADIENT_NONE, GRADIENT_HORIZONTAL, GRADIENT_VERTICAL };
enum { BORDER_GRADIENT_STEPS = 17 };
enum { BORDER_GRADIENT_COLORS_MAX = 8 };

struct effect_options {
	struct animation_settings animations[ANIM_EVENT_COUNT];
	bool decorations, shadows, blur, background_enabled;
	bool launcher_open_custom, launcher_close_custom;
	bool dialog_open_custom, dialog_close_custom;
	int border_size, rounding, shadow_size, shadow_offset_x, shadow_offset_y;
	bool shadow_only_floating;
	enum border_gradient border_gradient;
	float active_opacity, inactive_opacity, shadow_softness;
	float blur_strength, blur_noise, blur_brightness, blur_saturation;
	float active_border[4], inactive_border[4], background[4], shadow_color[4];
	float active_border_end[4], inactive_border_end[4];
	float active_border_colors[BORDER_GRADIENT_COLORS_MAX][4];
	int active_border_colors_count;
	bool gradient_animate;
	int gradient_cycle_ms;
	float gradient_pulse;
	int blur_radius, blur_passes;
};

struct window_style {
	struct wlr_scene_buffer *gradient_parts[4];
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
	bool scaled;
};

struct effect_options effects_default_options(void);
const struct animation_settings *effects_animation(const struct effect_options *effects,
	enum animation_event event);
bool effects_configure(struct server *server, const struct effect_options *options);
struct wlr_renderer *effects_create_renderer(struct wlr_backend *backend);
bool effects_init(struct server *server);
void effects_gradient_wake(struct server *server);
void effects_finish(struct server *server);
void effects_window_update(struct server *server, struct window_style *style,
	struct wlr_scene_tree *content, struct wlr_box geometry, double scale,
	float life, float focus, float opacity,
	bool framed, bool floating, bool show_border, bool tiled);
bool effects_surface_coords(struct wlr_scene_tree *content, struct wlr_surface *surface,
	double x, double y, double *sx, double *sy);
void effects_window_buffers(const struct effect_options *options, struct wlr_scene_tree *content,
	struct wlr_box geometry, float life, float focus, float opacity, bool framed, bool floating);
bool effects_snapshot(struct server *server, struct wlr_output *output,
	struct wlr_scene_tree *content, struct appearance from, int dx, int dy,
	enum animation_event event, struct wlr_scene_tree *parent,
	const struct animation_settings *override);
bool effects_workspace_snapshot(struct server *server, struct wlr_output *output,
	struct wlr_scene_tree *tree, struct appearance from, int dx, int dy,
	const struct animation_settings *settings, bool incoming, uint64_t started);
bool effects_frame(struct server *server, struct wlr_output *output, uint64_t now);
void effects_clear_snapshots(struct server *server, struct wlr_output *output);
void effects_schedule(struct wlr_output *output);

#endif
