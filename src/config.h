/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_CONFIG_H
#define OPOSSUMWM_CONFIG_H

#include <wayland-server-protocol.h>
#include <xkbcommon/xkbcommon.h>
#include "effects.h"
#include "layout.h"

enum { WORKSPACE_COUNT = 9, MAX_BINDINGS = 256, MAX_RULES = 128, MAX_OUTPUT_RULES = 32 };

enum binding_action {
	BIND_NONE, BIND_EXEC, BIND_TERMINAL, BIND_LAUNCHER, BIND_FOCUS_NEXT,
	BIND_CLOSE, BIND_LAYOUT, BIND_FLOAT, BIND_FULLSCREEN, BIND_MAXIMIZE,
	BIND_SCRATCHPAD, BIND_STORE_SCRATCHPAD, BIND_QUIT, BIND_RELOAD,
	BIND_WORKSPACE, BIND_SEND, BIND_FOCUS, BIND_MOVE, BIND_RESIZE,
	BIND_DRAG, BIND_DRAG_RESIZE, BIND_KEYBOARD_NEXT,
	BIND_MONITOR_PREV, BIND_MONITOR_NEXT, BIND_PROMOTE,
	BIND_MASTER_INCREASE, BIND_MASTER_DECREASE,
};

struct binding {
	uint32_t modifiers, trigger;
	bool mouse;
	enum binding_action action;
	int x, y;
	char *command;
};

enum rule_field {
	RULE_FLOATING = 1 << 0,
	RULE_WORKSPACE = 1 << 1,
	RULE_WIDTH = 1 << 2,
	RULE_HEIGHT = 1 << 3,
	RULE_X = 1 << 4,
	RULE_Y = 1 << 5,
	RULE_OPACITY = 1 << 6,
	RULE_TITLEBAR = 1 << 7,
	RULE_BORDER = 1 << 8,
	RULE_ALLOW_FULLSCREEN = 1 << 9,
	RULE_DIALOG = 1 << 10,
};

struct placement {
	unsigned int fields, workspace;
	char *output;
	bool floating, titlebar, border, allow_fullscreen, dialog;
	int width, height, x, y;
	float opacity;
};

struct window_rule {
	char *app_id, *title;
	struct placement place;
	struct effect_options *animations;
	unsigned int animation_mask;
};

struct output_rule {
	char *name;
	int width, height, refresh_mhz;
	int x, y;
	bool positioned, refresh_rounded, mode_set;
	enum wl_output_transform transform;
	float scale;
};

struct keyboard_options {
	char *layout, *variant, *options;
	int repeat_rate, repeat_delay;
	bool numlock;
	struct xkb_keymap *keymap;
};

struct touchpad_options {
	/* Unspecified settings use the device driver's defaults. */
	int tap_to_click, natural_scroll;
};

struct pointer_options {
	int accel_profile; /* -1 driver default, 0 flat, 1 adaptive */
	double accel_speed; /* NAN driver default */
};

struct desktop_options {
	char *terminal, *launcher, *bar, *notifications, *startup;
};

struct config {
	char *files[17];
	size_t file_count;
	bool reload_on_save;
	char *cursor_theme;
	int cursor_size;
	bool new_is_master;
	int gaps_inner_x, gaps_inner_y, gaps_outer_x, gaps_outer_y;
	struct desktop_options desktop;
	struct effect_options effects;
	struct keyboard_options keyboard;
	struct touchpad_options touchpad;
	struct pointer_options pointer;
	enum layout_kind layouts[WORKSPACE_COUNT];
	int gaps_inner, gaps_outer, gaps_single, master_count;
	bool fullscreen_confine, focus_follows_mouse, client_titlebars;
	struct binding bindings[MAX_BINDINGS];
	size_t binding_count;
	struct window_rule rules[MAX_RULES];
	size_t rule_count;
	struct output_rule outputs[MAX_OUTPUT_RULES];
	size_t output_count;
};

enum effect_override {
	OVERRIDE_DURATION = 1 << 0,
	OVERRIDE_CURVE = 1 << 1,
	OVERRIDE_WINDOW_STYLE = 1 << 2,
	OVERRIDE_DECORATIONS = 1 << 3,
	OVERRIDE_SHADOWS = 1 << 4,
	OVERRIDE_OPACITY = 1 << 5,
	OVERRIDE_BLUR = 1 << 6,
	OVERRIDE_BLUR_RADIUS = 1 << 7,
	OVERRIDE_BLUR_PASSES = 1 << 8,
	OVERRIDE_BLUR_STRENGTH = 1 << 9,
};

struct effect_overrides {
	unsigned int fields;
	unsigned int duration_ms;
	enum animation_curve curve;
	enum animation_style style;
	float inactive_opacity, blur_strength;
	int blur_radius, blur_passes;
};

char *config_user_path(const char *name);
void config_write_example(const char *path);
bool config_load(struct config *config, const char *path, bool allow_missing);
void config_apply_overrides(struct config *config, const struct effect_overrides *overrides);
void config_finish(struct config *config);
const struct binding *config_binding(const struct config *config,
	bool mouse, uint32_t modifiers, uint32_t trigger);
struct placement config_placement(const struct config *config,
	const char *app_id, const char *title);
struct animation_settings config_animation(const struct config *config,
	const char *app_id, const char *title, bool dialog, enum animation_event event);
const struct output_rule *config_output(const struct config *config, const char *name);

#endif
