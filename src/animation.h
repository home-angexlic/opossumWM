/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_ANIMATION_H
#define OPOSSUMWM_ANIMATION_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include <wlr/util/box.h>

enum animation_curve {
	CURVE_EASE_OUT,
	CURVE_LINEAR,
	CURVE_SPRING,
	CURVE_BOUNCE,
	CURVE_POP,
	CURVE_BEZIER,
	CURVE_EASE_IN_OUT, CURVE_EASE_IN,
};

enum animation_event {
	ANIM_OPEN, ANIM_CLOSE, ANIM_MOVE, ANIM_RESIZE, ANIM_WORKSPACE,
	ANIM_FULLSCREEN, ANIM_MAXIMIZE, ANIM_FLOAT, ANIM_FOCUS, ANIM_SCRATCHPAD,
	ANIM_LAUNCHER_OPEN, ANIM_LAUNCHER_CLOSE, ANIM_DIALOG_OPEN, ANIM_DIALOG_CLOSE, ANIM_EVENT_COUNT,
};

enum animation_style { STYLE_SLIDE, STYLE_FADE, STYLE_ZOOM, STYLE_POP, STYLE_SCALE,
	STYLE_SLIDE_FADE, STYLE_SLIDE_ZOOM, STYLE_EXPAND,
	STYLE_WORKSPACE_SWEEP, STYLE_WORKSPACE_LIFT, STYLE_WORKSPACE_CROSSFADE, STYLE_WORKSPACE_FOCUS, STYLE_WORKSPACE_PUSH, STYLE_WORKSPACE_COVER };
enum animation_direction { DIR_AUTO, DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT };

struct animation_settings {
	unsigned int duration_ms;
	int distance;
	enum animation_curve curve;
	enum animation_style style;
	enum animation_direction direction;
	double stiffness, damping;
	double bezier[4];
	bool opacity_custom;
	enum animation_curve opacity_curve;
	double opacity_bezier[4];
	double zoom_ratio, initial_opacity, end_opacity;
};

struct animation {
	uint64_t started;
	uint64_t duration;
	enum animation_curve curve;
	double stiffness, damping;
	double bezier[4];
	bool opacity_custom;
	enum animation_curve opacity_curve;
	double opacity_bezier[4];
	double zoom_ratio, initial_opacity, end_opacity;
};

struct appearance {
	struct wlr_box box;
	float opacity;
	double scale;
};

uint64_t animation_time(const struct timespec *time);
uint64_t animation_now(void);
double animation_cycle_phase(uint64_t now_ns, uint32_t cycle_ms);
bool animation_parse_curve(const char *name, enum animation_curve *curve);
bool animation_parse_style(const char *name, enum animation_style *style);
bool animation_parse_workspace_style(const char *name, enum animation_style *style);
void animation_start(struct animation *animation, uint64_t now,
	const struct animation_settings *settings);
void animation_offset(const struct animation_settings *settings, int auto_x, int auto_y,
	int *dx, int *dy);
double animation_window_scale(enum animation_style style);
double animation_opacity_progress(const struct animation *animation, uint64_t now);
bool animation_fades(enum animation_style style);
struct appearance appearance_scaled(struct appearance appearance, double scale);
struct appearance appearance_workspace_scaled(struct appearance appearance, struct wlr_box output, double scale);
double animation_progress(struct animation *animation, uint64_t now);
struct appearance appearance_mix(struct appearance from, struct appearance to, double progress);
float opacity_mix(float from, float to, double progress);

#endif
