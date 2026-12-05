/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wlr/types/wlr_keyboard.h>
#include "config-example.h"
#include "config.h"
#include "tomlc17.h"

enum { MAX_CONFIG_BYTES = 256 * 1024, MAX_INCLUDES = 16 };

static bool invalid(toml_datum_t value, const char *key, const char *message) {
	fprintf(stderr, "%s:%d: %s: %s\n", value.source != NULL ? value.source : "config",
		value.lineno, key, message);
	return false;
}

/* A whitespace-separated list of accepted field names. */
static bool check_table(toml_datum_t table, const char *key, const char *fields) {
	if (table.type != TOML_TABLE) {
		return invalid(table, key, "expected a table");
	}
	for (int i = 0; i < table.u.tab.size; ++i) {
		const char *name = table.u.tab.key[i];
		size_t length = strlen(name);
		const char *field = fields;
		while (*field != '\0') {
			size_t count = strcspn(field, " ");
			if (count == length && strncmp(field, name, count) == 0) {
				break;
			}
			field += count + (field[count] == ' ');
		}
		if (*field == '\0') {
			return invalid(table.u.tab.value[i], name, "unknown setting");
		}
	}
	return true;
}

static bool read_bool(toml_datum_t table, const char *key, bool *out) {
	toml_datum_t value = toml_get(table, key);
	if (value.type == TOML_UNKNOWN) {
		return true;
	}
	if (value.type != TOML_BOOLEAN) {
		return invalid(value, key, "expected true or false");
	}
	*out = value.u.boolean;
	return true;
}

static bool read_int(toml_datum_t table, const char *key, int *out, int low, int high) {
	toml_datum_t value = toml_get(table, key);
	if (value.type == TOML_UNKNOWN) {
		return true;
	}
	if (value.type != TOML_INT64 || value.u.int64 < low || value.u.int64 > high) {
		char message[80];
		snprintf(message, sizeof(message), "expected an integer from %d to %d", low, high);
		return invalid(value, key, message);
	}
	*out = (int)value.u.int64;
	return true;
}

static bool number(toml_datum_t value, double *out, double low, double high) {
	if (value.type != TOML_FP64 && value.type != TOML_INT64) {
		return false;
	}
	double result = value.type == TOML_FP64 ? value.u.fp64 : (double)value.u.int64;
	if (!isfinite(result) || result < low || result > high) {
		return false;
	}
	*out = result;
	return true;
}

static bool read_number(toml_datum_t table, const char *key, double *out, double low, double high) {
	toml_datum_t value = toml_get(table, key);
	if (value.type == TOML_UNKNOWN || number(value, out, low, high)) {
		return true;
	}
	char message[80];
	snprintf(message, sizeof(message), "expected a finite number from %g to %g", low, high);
	return invalid(value, key, message);
}

static bool read_float(toml_datum_t table, const char *key, float *out, float low, float high) {
	double result = *out;
	if (!read_number(table, key, &result, low, high)) {
		return false;
	}
	*out = (float)result;
	return true;
}

static bool is_string(toml_datum_t value) {
	return value.type == TOML_STRING && value.u.str.len > 0 &&
		strlen(value.u.s) == (size_t)value.u.str.len;
}

static bool read_string(toml_datum_t value, const char *key, char **out) {
	if (!is_string(value)) {
		return invalid(value, key, "expected a nonempty string");
	}
	*out = strdup(value.u.s);
	return *out != NULL || invalid(value, key, "out of memory");
}

static bool read_choice(toml_datum_t value, const char *key, const char *const *choices,
		size_t count, int *out, const char *message) {
	if (is_string(value)) {
		for (size_t i = 0; i < count; ++i) {
			if (strcmp(value.u.s, choices[i]) == 0) {
				*out = (int)i;
				return true;
			}
		}
	}
	return invalid(value, key, message);
}

static bool read_layout(toml_datum_t value, const char *key, enum layout_kind *out) {
	static const char *const names[] = {"dwindle", "master", "monocle"};
	int choice;
	if (!read_choice(value, key, names, LAYOUT_COUNT, &choice, "expected dwindle, master, or monocle")) {
		return false;
	}
	*out = (enum layout_kind)choice;
	return true;
}

static int hex_digit(char digit) {
	if (digit >= '0' && digit <= '9') {
		return digit - '0';
	}
	if (digit >= 'a' && digit <= 'f') {
		return digit - 'a' + 10;
	}
	if (digit >= 'A' && digit <= 'F') {
		return digit - 'A' + 10;
	}
	return -1;
}

static bool parse_color(toml_datum_t value, float color[4]) {
	color[3] = 1;
	if (is_string(value) && (value.u.str.len == 7 || value.u.str.len == 9) && value.u.s[0] == '#') {
		for (int i = 0; i < (value.u.str.len - 1) / 2; ++i) {
			int high = hex_digit(value.u.s[1 + 2 * i]);
			int low = hex_digit(value.u.s[2 + 2 * i]);
			if (high < 0 || low < 0) {
				return false;
			}
			color[i] = (high * 16 + low) / 255.0f;
		}
		return true;
	}
	if (value.type == TOML_ARRAY && value.u.arr.size == 4) {
		for (int i = 0; i < 4; ++i) {
			double channel;
			if (!number(value.u.arr.elem[i], &channel, 0, 1)) {
				return false;
			}
			color[i] = (float)channel;
		}
		return true;
	}
	return false;
}

static bool read_color(toml_datum_t table, const char *key, float color[4]) {
	toml_datum_t value = toml_get(table, key);
	return value.type == TOML_UNKNOWN || parse_color(value, color) ||
		invalid(value, key, "expected #RRGGBB, #RRGGBBAA, or four numbers from 0 to 1");
}

static void theme_graphite(struct effect_options *effects) {
	memcpy(effects->background, (float[4]){0.0706f, 0.0784f, 0.0941f, 1}, sizeof(effects->background));
	memcpy(effects->active_border, (float[4]){0.96f, 0.64f, 0.45f, 1}, sizeof(effects->active_border));
	memcpy(effects->active_border_end, (float[4]){0.98f, 0.78f, 0.53f, 1}, sizeof(effects->active_border_end));
	memcpy(effects->inactive_border, (float[4]){0.27f, 0.29f, 0.34f, 1}, sizeof(effects->inactive_border));
	memcpy(effects->inactive_border_end, effects->inactive_border, sizeof(effects->inactive_border_end));
	effects->border_gradient = GRADIENT_HORIZONTAL;
	effects->border_size = 2;
	effects->active_opacity = effects->inactive_opacity = 1;
	effects->shadow_size = 16;
	effects->shadow_softness = 1.3;
	effects->animations[ANIM_OPEN].style = STYLE_FADE;
	effects->animations[ANIM_OPEN].duration_ms = 150;
	effects->animations[ANIM_CLOSE].style = STYLE_FADE;
	effects->animations[ANIM_CLOSE].duration_ms = 150;
	effects->animations[ANIM_MOVE].duration_ms = 135;
	effects->animations[ANIM_RESIZE].duration_ms = 150;
	effects->animations[ANIM_WORKSPACE].duration_ms = 190;
	effects->animations[ANIM_FLOAT].duration_ms = 145;
	effects->animations[ANIM_FOCUS].duration_ms = 80;
}

static bool read_theme(toml_datum_t table, struct effect_options *effects) {
	if (!check_table(table, "theme", "preset background background_enabled accent")) {
		return false;
	}
	toml_datum_t preset = toml_get(table, "preset");
	if (preset.type != TOML_UNKNOWN) {
		if (!is_string(preset)) {
			return invalid(preset, "preset", "expected a theme name");
		}
		if (strcmp(preset.u.s, "light") == 0) {
			memcpy(effects->background, (float[4]){0.91f, 0.92f, 0.94f, 1}, sizeof(effects->background));
			memcpy(effects->active_border, (float[4]){0.22f, 0.40f, 0.83f, 1}, sizeof(effects->active_border));
			memcpy(effects->inactive_border, (float[4]){0.49f, 0.52f, 0.59f, 1}, sizeof(effects->inactive_border));
		} else if (strcmp(preset.u.s, "low-effects") == 0) {
			effects->decorations = effects->shadows = false;
			effects->active_opacity = effects->inactive_opacity = 1;
			for (size_t i = 0; i < ANIM_EVENT_COUNT; ++i) {
				effects->animations[i].duration_ms = 0;
			}
		} else if (strcmp(preset.u.s, "visual-effects") == 0) {
			effects->blur = true;
		} else if (strcmp(preset.u.s, "vibrant") == 0) {
			effects->border_size = 2;
			effects->border_gradient = GRADIENT_HORIZONTAL;
			memcpy(effects->background, (float[4]){0.045f, 0.055f, 0.09f, 1}, sizeof(effects->background));
			memcpy(effects->active_border, (float[4]){0.30f, 0.84f, 0.89f, 1}, sizeof(effects->active_border));
			effects->animations[ANIM_OPEN].style = STYLE_POP;
			effects->animations[ANIM_CLOSE].style = STYLE_POP;
			effects->animations[ANIM_SCRATCHPAD].style = STYLE_ZOOM;
			effects->animations[ANIM_FOCUS].duration_ms = 140;
		} else if (strcmp(preset.u.s, "graphite") == 0) {
			theme_graphite(effects);
		} else if (strcmp(preset.u.s, "dark") != 0) {
			return invalid(preset, "preset", "expected dark, light, low-effects, visual-effects, vibrant, or graphite");
		}
	}
	return read_color(table, "background", effects->background) &&
		read_bool(table, "background_enabled", &effects->background_enabled) &&
		read_color(table, "accent", effects->active_border);
}

static bool read_gradient(toml_datum_t table, struct effect_options *effects) {
	toml_datum_t value = toml_get(table, "gradient");
	if (value.type == TOML_UNKNOWN) {
		return true;
	}
	static const char *const names[] = {"none", "horizontal", "vertical"};
	int choice;
	if (!read_choice(value, "gradient", names, 3, &choice, "expected none, horizontal, or vertical")) {
		return false;
	}
	effects->border_gradient = (enum border_gradient)choice;
	return true;
}

static bool read_active_border_colors(toml_datum_t table, struct effect_options *effects) {
	toml_datum_t value = toml_get(table, "active_border_colors");
	if (value.type == TOML_UNKNOWN) return true;
	if (value.type != TOML_ARRAY || value.u.arr.size < 2 ||
			value.u.arr.size > BORDER_GRADIENT_COLORS_MAX)
		return invalid(value, "active_border_colors", "expected 2 to 8 hex colors");
	for (int i = 0; i < value.u.arr.size; ++i) {
		if (!is_string(value.u.arr.elem[i]) || !parse_color(value.u.arr.elem[i], effects->active_border_colors[i]))
			return invalid(value.u.arr.elem[i], "active_border_colors", "expected #RRGGBB or #RRGGBBAA");
	}
	effects->active_border_colors_count = value.u.arr.size;
	return true;
}

static bool read_decoration(toml_datum_t table, struct effect_options *effects) {
	return check_table(table, "decoration", "enabled rounding border_size active_border inactive_border "
		"gradient active_border_end inactive_border_end active_border_colors gradient_animate gradient_cycle_ms gradient_pulse "
		"active_opacity inactive_opacity shadows shadow_color shadow_size shadow_softness shadow_offset_x shadow_offset_y shadow_only_floating") &&
		read_gradient(table, effects) &&
		read_active_border_colors(table, effects) &&
		read_bool(table, "gradient_animate", &effects->gradient_animate) &&
		read_int(table, "gradient_cycle_ms", &effects->gradient_cycle_ms, 1, 30000) &&
		(!effects->gradient_animate || effects->gradient_cycle_ms >= 500 ||
			invalid(toml_get(table, "gradient_cycle_ms"), "gradient_cycle_ms", "expected at least 500 while gradient_animate is true")) &&
		read_float(table, "gradient_pulse", &effects->gradient_pulse, 0, 0.5f) &&
		read_bool(table, "enabled", &effects->decorations) &&
		read_bool(table, "shadows", &effects->shadows) &&
		read_int(table, "rounding", &effects->rounding, 0, 64) &&
		read_int(table, "border_size", &effects->border_size, 0, 20) &&
		read_bool(table, "shadow_only_floating", &effects->shadow_only_floating) &&
		read_int(table, "shadow_offset_x", &effects->shadow_offset_x, -128, 128) &&
		read_int(table, "shadow_offset_y", &effects->shadow_offset_y, -128, 128) &&
		read_int(table, "shadow_size", &effects->shadow_size, 0, 64) &&
		read_float(table, "shadow_softness", &effects->shadow_softness, 0.25f, 2) &&
		read_float(table, "active_opacity", &effects->active_opacity, 0, 1) &&
		read_float(table, "inactive_opacity", &effects->inactive_opacity, 0, 1) &&
		read_color(table, "active_border", effects->active_border) &&
		read_color(table, "inactive_border", effects->inactive_border) &&
		read_color(table, "active_border_end", effects->active_border_end) &&
		read_color(table, "inactive_border_end", effects->inactive_border_end) &&
		read_color(table, "shadow_color", effects->shadow_color);
}

static bool read_blur(toml_datum_t table, struct effect_options *effects) {
	return check_table(table, "blur", "enabled radius passes strength noise brightness saturation") &&
		read_bool(table, "enabled", &effects->blur) &&
		read_int(table, "radius", &effects->blur_radius, 1, 30) &&
		read_int(table, "passes", &effects->blur_passes, 1, 4) &&
		read_float(table, "strength", &effects->blur_strength, 0, 1) &&
		read_float(table, "noise", &effects->blur_noise, 0, 1) &&
		read_float(table, "brightness", &effects->blur_brightness, 0, 2) &&
		read_float(table, "saturation", &effects->blur_saturation, 0, 2);
}

static bool read_general(toml_datum_t table, struct config *config) {
	if (!check_table(table, "general", "layout gaps_inner gaps_outer gaps_single gaps_inner_x gaps_inner_y gaps_outer_x gaps_outer_y cursor_theme cursor_size new_is_master reload_on_save focus master_count client_titlebars fullscreen_confine") ||
			!read_bool(table, "reload_on_save", &config->reload_on_save) ||
			!read_bool(table, "client_titlebars", &config->client_titlebars) ||
			!read_bool(table, "fullscreen_confine", &config->fullscreen_confine) ||
			!read_int(table, "gaps_inner", &config->gaps_inner, 0, 256) ||
			!read_int(table, "gaps_outer", &config->gaps_outer, 0, 256) ||
			!read_int(table, "gaps_single", &config->gaps_single, 0, 256) ||
			!read_int(table, "master_count", &config->master_count, 0, MASTER_COUNT_MAX)) {
		return false;
	}
	if (!read_int(table, "gaps_inner_x", &config->gaps_inner_x, 0, 256) ||
		!read_int(table, "gaps_inner_y", &config->gaps_inner_y, 0, 256) ||
		!read_int(table, "gaps_outer_x", &config->gaps_outer_x, 0, 256) ||
		!read_int(table, "gaps_outer_y", &config->gaps_outer_y, 0, 256) ||
		!read_int(table, "cursor_size", &config->cursor_size, 8, 128) ||
		!read_bool(table, "new_is_master", &config->new_is_master)) { return false; }
	toml_datum_t cursor = toml_get(table, "cursor_theme");
	if (cursor.type != TOML_UNKNOWN && !read_string(cursor, "cursor_theme", &config->cursor_theme)) { return false; }
	toml_datum_t value = toml_get(table, "layout");
	if (value.type != TOML_UNKNOWN) {
		enum layout_kind layout;
		if (!read_layout(value, "layout", &layout)) {
			return false;
		}
		for (size_t i = 0; i < WORKSPACE_COUNT; ++i) {
			config->layouts[i] = layout;
		}
	}
	value = toml_get(table, "focus");
	if (value.type != TOML_UNKNOWN) {
		static const char *const names[] = {"click", "pointer"};
		int choice;
		if (!read_choice(value, "focus", names, 2, &choice, "expected click or pointer")) {
			return false;
		}
		config->focus_follows_mouse = choice == 1;
	}
	return true;
}

static int workspace_index(const char *name) {
	return name[0] >= '1' && name[0] <= '9' && name[1] == '\0' ? name[0] - '1' : -1;
}

static bool read_workspaces(toml_datum_t table, struct config *config) {
	if (table.type != TOML_TABLE) {
		return invalid(table, "workspaces", "expected a table");
	}
	for (int i = 0; i < table.u.tab.size; ++i) {
		const char *key = table.u.tab.key[i];
		toml_datum_t value = table.u.tab.value[i];
		int index = workspace_index(key);
		if (index < 0) {
			return invalid(value, key, "expected a workspace number from 1 to 9");
		}
		if (!read_layout(value, key, &config->layouts[index])) {
			return false;
		}
	}
	return true;
}

static bool read_curve(toml_datum_t easing, struct animation_settings *settings) {
	if (easing.type == TOML_UNKNOWN) { return true; }
	if (easing.type == TOML_ARRAY && easing.u.arr.size == 4) {
		for (int i = 0; i < 4; ++i) {
			toml_datum_t point = easing.u.arr.elem[i];
			double value = point.type == TOML_INT64 ? (double)point.u.int64 :
				point.type == TOML_FP64 ? point.u.fp64 : NAN;
			double low = i % 2 == 0 ? 0 : -2, high = i % 2 == 0 ? 1 : 3;
			if (!isfinite(value) || value < low || value > high) {
				return invalid(point, "easing", "Bezier x coordinates must be 0..1, y coordinates -2..3");
			}
			settings->bezier[i] = value;
		}
		settings->curve = CURVE_BEZIER;
		return true;
	}
	return (is_string(easing) && animation_parse_curve(easing.u.s, &settings->curve)) ||
		invalid(easing, "easing", "expected ease-in, ease-out, ease-in-out, linear, spring, bounce, or [x1, y1, x2, y2]");
}

static bool read_animation_options(toml_datum_t table, struct animation_settings *settings,
		bool *enabled, bool *duration_set, double *speed) {
	int duration = (int)settings->duration_ms;
	if (!read_bool(table, "enabled", enabled) ||
			!read_int(table, "duration_ms", &duration, 0, 2000) ||
			!read_number(table, "speed", speed, 0.25, 4) ||
			!read_number(table, "stiffness", &settings->stiffness, 1, 900) ||
			!read_number(table, "damping", &settings->damping, 1, 30) ||
			!read_number(table, "zoom_ratio", &settings->zoom_ratio, 0.05, 1.5) ||
			!read_number(table, "initial_opacity", &settings->initial_opacity, 0, 1) ||
			!read_number(table, "end_opacity", &settings->end_opacity, 0, 1)) {
		return false;
	}
	settings->duration_ms = (unsigned int)duration;
	*duration_set = toml_get(table, "duration_ms").type != TOML_UNKNOWN;
	if (!read_curve(toml_get(table, "easing"), settings)) { return false; }
	toml_datum_t opacity = toml_get(table, "opacity_easing");
	if (opacity.type != TOML_UNKNOWN) {
		struct animation_settings separate = *settings;
		if (!read_curve(opacity, &separate)) { return false; }
		settings->opacity_custom = true;
		settings->opacity_curve = separate.curve;
		memcpy(settings->opacity_bezier, separate.bezier, sizeof(separate.bezier));
	}
	return true;
}


static bool read_animation_event(toml_datum_t value, const char *name,
		struct animation_settings *settings, bool can_slide, bool can_scale, bool *enabled, double *speed) {
	toml_datum_t style = value;
	if (value.type == TOML_TABLE) {
		const char *fields = can_slide ? "enabled duration_ms speed easing stiffness damping opacity_easing zoom_ratio initial_opacity end_opacity style direction distance" :
			"enabled duration_ms speed easing stiffness damping opacity_easing zoom_ratio initial_opacity end_opacity";
		bool duration_set, event_enabled = *enabled;
		if (!check_table(value, name, fields) ||
				!read_animation_options(value, settings, &event_enabled, &duration_set, speed) ||
				(can_slide && !read_int(value, "distance", &settings->distance, 0, 512))) {
			return false;
		}
		*enabled = event_enabled;
		style = toml_get(value, "style");
		toml_datum_t direction = toml_get(value, "direction");
		if (direction.type != TOML_UNKNOWN) {
			static const char *const names[] = {"auto", "up", "down", "left", "right"};
			int choice;
			if (!read_choice(direction, "direction", names, 5, &choice,
					"expected auto, up, down, left, or right")) {
				return false;
			}
			settings->direction = (enum animation_direction)choice;
		}
	} else if (value.type != TOML_UNKNOWN && !can_slide) {
		return invalid(value, name, "expected an animation settings table");
	}
	if (style.type != TOML_UNKNOWN) {
		if (!is_string(style) || !(strcmp(name, "workspace") == 0 ? animation_parse_workspace_style(style.u.s, &settings->style) :
				animation_parse_style(style.u.s, &settings->style)) ||
				(!can_scale && animation_window_scale(settings->style) != 1)) {
			return invalid(style, name, strcmp(name, "workspace") == 0 ?
				"expected workspace-sweep, workspace-lift, workspace-crossfade, workspace-focus, workspace-push, or workspace-cover" : can_scale ?
				"expected slide, fade, zoom, pop, scale, slide-fade, slide-zoom, or expand" : "expected slide or fade");
		}
	}
	return true;
}

static bool read_animations(toml_datum_t table, struct effect_options *effects) {
	static const char *const names[ANIM_LAUNCHER_OPEN] = {
		[ANIM_OPEN] = "window_open", [ANIM_CLOSE] = "window_close", [ANIM_MOVE] = "window_move",
		[ANIM_RESIZE] = "window_resize", [ANIM_WORKSPACE] = "workspace", [ANIM_FULLSCREEN] = "fullscreen",
		[ANIM_MAXIMIZE] = "maximize", [ANIM_FLOAT] = "floating", [ANIM_FOCUS] = "focus",
		[ANIM_SCRATCHPAD] = "scratchpad",
	};
	bool enabled = true, duration_set;
	double speed = 1;
	struct animation_settings base = effects->animations[ANIM_OPEN];
	if (!check_table(table, "animations", "enabled duration_ms speed easing stiffness damping opacity_easing zoom_ratio initial_opacity end_opacity "
			"window window_open window_close window_move window_resize workspace fullscreen maximize floating focus scratchpad "
			"launcher_open launcher_close dialog_open dialog_close") ||
			!read_animation_options(table, &base, &enabled, &duration_set, &speed)) {
		return false;
	}
	bool easing_set = toml_get(table, "easing").type != TOML_UNKNOWN;
	for (size_t i = 0; i < ANIM_LAUNCHER_OPEN; ++i) {
		struct animation_settings *event = &effects->animations[i];
		if (i != ANIM_WORKSPACE) {
			if (duration_set) {
				event->duration_ms = i == ANIM_FOCUS ? base.duration_ms / 2 : base.duration_ms;
			}
			if (easing_set) {
				event->curve = base.curve;
				memcpy(event->bezier, base.bezier, sizeof(event->bezier));
			}
			if (toml_get(table, "stiffness").type != TOML_UNKNOWN) { event->stiffness = base.stiffness; }
			if (toml_get(table, "damping").type != TOML_UNKNOWN) { event->damping = base.damping; }
			if (toml_get(table, "zoom_ratio").type != TOML_UNKNOWN) { event->zoom_ratio = base.zoom_ratio; }
			if (toml_get(table, "initial_opacity").type != TOML_UNKNOWN) { event->initial_opacity = base.initial_opacity; }
			if (toml_get(table, "end_opacity").type != TOML_UNKNOWN) { event->end_opacity = base.end_opacity; }
			if (toml_get(table, "opacity_easing").type != TOML_UNKNOWN) {
				event->opacity_custom = base.opacity_custom; event->opacity_curve = base.opacity_curve;
				memcpy(event->opacity_bezier, base.opacity_bezier, sizeof(event->opacity_bezier));
			}
		}
		bool can_slide = i == ANIM_OPEN || i == ANIM_CLOSE || i == ANIM_WORKSPACE || i == ANIM_SCRATCHPAD;
		bool event_enabled = true;
		double event_speed = i == ANIM_WORKSPACE ? 1 : speed;
		if ((i == ANIM_OPEN || i == ANIM_CLOSE) &&
				!read_animation_event(toml_get(table, "window"), "window", event, true, true,
					&event_enabled, &event_speed)) {
			return false;
		}
		toml_datum_t value = toml_get(table, names[i]);
		if (!read_animation_event(value, names[i], event, can_slide, can_slide, &event_enabled, &event_speed)) {
			return false;
		}
		event->duration_ms = enabled && event_enabled ? (unsigned int)lround(event->duration_ms / event_speed) : 0;
	}
	toml_datum_t open = toml_get(table, "launcher_open"), close = toml_get(table, "launcher_close");
	effects->launcher_open_custom |= open.type != TOML_UNKNOWN;
	effects->launcher_close_custom |= close.type != TOML_UNKNOWN;
	for (enum animation_event i = ANIM_LAUNCHER_OPEN; i <= ANIM_LAUNCHER_CLOSE; ++i) {
		bool opening = i == ANIM_LAUNCHER_OPEN;
		toml_datum_t value = opening ? open : close;
		if (value.type == TOML_UNKNOWN) {
			continue;
		}
		struct animation_settings *event = &effects->animations[i];
		unsigned int duration = event->duration_ms;
		*event = base;
		event->duration_ms = duration_set ? base.duration_ms : duration;
		event->style = STYLE_FADE;
		bool event_enabled = true;
		double event_speed = speed;
		if (!read_animation_event(value, opening ? "launcher_open" : "launcher_close", event, true,
				!opening, &event_enabled, &event_speed)) {
			return false;
		}
		event->duration_ms = enabled && event_enabled ? (unsigned int)lround(event->duration_ms / event_speed) : 0;
	}
	for (enum animation_event i = ANIM_DIALOG_OPEN; i <= ANIM_DIALOG_CLOSE; ++i) {
		bool opening = i == ANIM_DIALOG_OPEN;
		const char *name = opening ? "dialog_open" : "dialog_close";
		toml_datum_t value = toml_get(table, name);
		bool custom = value.type != TOML_UNKNOWN;
		bool inherited = opening ? effects->dialog_open_custom : effects->dialog_close_custom;
		if (opening) { effects->dialog_open_custom |= custom; }
		else { effects->dialog_close_custom |= custom; }
		if (!custom && !inherited) { continue; }
		struct animation_settings *event = &effects->animations[i];
		if (!inherited) { *event = effects->animations[opening ? ANIM_OPEN : ANIM_CLOSE]; }
		else {
			if (duration_set) { event->duration_ms = base.duration_ms; }
			if (easing_set) { event->curve = base.curve; memcpy(event->bezier, base.bezier, sizeof(event->bezier)); }
			if (toml_get(table, "stiffness").type != TOML_UNKNOWN) { event->stiffness = base.stiffness; }
			if (toml_get(table, "damping").type != TOML_UNKNOWN) { event->damping = base.damping; }
		}
		bool event_enabled = true;
		double event_speed = inherited || (value.type == TOML_TABLE &&
			toml_get(value, "duration_ms").type != TOML_UNKNOWN) ? speed : 1;
		if (!read_animation_event(value, name, event, true, true, &event_enabled, &event_speed)) {
			return false;
		}
		event->duration_ms = enabled && event_enabled ? (unsigned int)lround(event->duration_ms / event_speed) : 0;
	}

	return true;
}

const struct binding *config_binding(const struct config *config,
		bool mouse, uint32_t modifiers, uint32_t trigger) {
	for (size_t i = 0; i < config->binding_count; ++i) {
		const struct binding *binding = &config->bindings[i];
		if (binding->mouse == mouse && binding->modifiers == modifiers && binding->trigger == trigger) {
			return binding;
		}
	}
	return NULL;
}

static bool parse_trigger(struct binding *binding, const char *chord) {
	static const struct { const char *name; uint32_t bit; } modifiers[] = {
		{"Super", WLR_MODIFIER_LOGO}, {"Shift", WLR_MODIFIER_SHIFT},
		{"Ctrl", WLR_MODIFIER_CTRL}, {"Alt", WLR_MODIFIER_ALT},
	};
	const char *plus;
	while ((plus = strchr(chord, '+')) != NULL) {
		uint32_t bit = 0;
		size_t length = (size_t)(plus - chord);
		for (size_t i = 0; i < sizeof(modifiers) / sizeof(modifiers[0]); ++i) {
			if (strlen(modifiers[i].name) == length && strncmp(chord, modifiers[i].name, length) == 0) {
				bit = modifiers[i].bit;
				break;
			}
		}
		if (bit == 0 || (binding->modifiers & bit) != 0) {
			return false;
		}
		binding->modifiers |= bit;
		chord = plus + 1;
	}
	if (!binding->mouse) {
		binding->trigger = xkb_keysym_to_lower(xkb_keysym_from_name(chord, XKB_KEYSYM_CASE_INSENSITIVE));
		return binding->trigger != XKB_KEY_NoSymbol;
	}
	static const struct { const char *name; uint32_t code; } buttons[] = {
		{"left", BTN_LEFT}, {"right", BTN_RIGHT}, {"middle", BTN_MIDDLE},
		{"back", BTN_SIDE}, {"forward", BTN_EXTRA},
	};
	for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
		if (strcmp(chord, buttons[i].name) == 0) {
			binding->trigger = buttons[i].code;
			return true;
		}
	}
	return false;
}

static bool parse_action(struct binding *binding, const char *name) {
	static const struct { const char *name; enum binding_action action; } actions[] = {
		{"none", BIND_NONE}, {"terminal", BIND_TERMINAL}, {"launcher", BIND_LAUNCHER},
		{"window-overview", BIND_NONE}, /* Legacy action. */
		{"focus-next", BIND_FOCUS_NEXT}, {"close", BIND_CLOSE}, {"cycle-layout", BIND_LAYOUT},
		{"toggle-floating", BIND_FLOAT}, {"fullscreen", BIND_FULLSCREEN}, {"maximize", BIND_MAXIMIZE},
		{"scratchpad", BIND_SCRATCHPAD}, {"store-scratchpad", BIND_STORE_SCRATCHPAD},
		{"quit", BIND_QUIT}, {"reload", BIND_RELOAD}, {"drag", BIND_DRAG}, {"drag-resize", BIND_DRAG_RESIZE},
		{"keyboard-next", BIND_KEYBOARD_NEXT},
		{"focus-monitor-prev", BIND_MONITOR_PREV}, {"focus-monitor-next", BIND_MONITOR_NEXT},
		{"promote-to-master", BIND_PROMOTE}, {"master-count-increase", BIND_MASTER_INCREASE},
		{"master-count-decrease", BIND_MASTER_DECREASE},
	};
	for (size_t i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i) {
		if (strcmp(name, actions[i].name) == 0) {
			binding->action = actions[i].action;
			return (binding->action != BIND_DRAG && binding->action != BIND_DRAG_RESIZE) || binding->mouse;
		}
	}
	const char *colon = strchr(name, ':');
	if (colon == NULL || colon[1] == '\0') {
		return false;
	}
	const char *argument = colon + 1;
	size_t prefix = (size_t)(colon - name);
	if (prefix == 4 && strncmp(name, "exec", prefix) == 0) {
		binding->action = BIND_EXEC;
		binding->command = strdup(argument);
		return binding->command != NULL;
	}
	if (prefix == 9 && strncmp(name, "workspace", prefix) == 0) {
		binding->action = BIND_WORKSPACE;
	} else if (prefix == 4 && strncmp(name, "send", prefix) == 0) {
		binding->action = BIND_SEND;
	} else if (prefix == 5 && strncmp(name, "focus", prefix) == 0) {
		binding->action = BIND_FOCUS;
	} else if (prefix == 4 && strncmp(name, "move", prefix) == 0) {
		binding->action = BIND_MOVE;
	} else if (prefix == 6 && strncmp(name, "resize", prefix) == 0) {
		binding->action = BIND_RESIZE;
	} else {
		return false;
	}
	if (binding->action == BIND_WORKSPACE || binding->action == BIND_SEND) {
		binding->x = workspace_index(argument);
		return binding->x >= 0;
	}
	if (strcmp(argument, "left") == 0) {
		binding->x = -1;
	} else if (strcmp(argument, "right") == 0) {
		binding->x = 1;
	} else if (strcmp(argument, "up") == 0) {
		binding->y = -1;
	} else if (strcmp(argument, "down") == 0) {
		binding->y = 1;
	} else {
		return false;
	}
	return true;
}

static bool set_binding(struct config *config, struct binding binding) {
	for (size_t i = 0; i < config->binding_count; ++i) {
		struct binding *entry = &config->bindings[i];
		if (entry->mouse == binding.mouse && entry->trigger == binding.trigger &&
				entry->modifiers == binding.modifiers) {
			free(entry->command);
			*entry = binding;
			return true;
		}
	}
	if (config->binding_count == MAX_BINDINGS) {
		return false;
	}
	config->bindings[config->binding_count++] = binding;
	return true;
}

static bool read_bindings(toml_datum_t table, struct config *config, bool mouse) {
	if (table.type != TOML_TABLE) {
		return invalid(table, mouse ? "mouse" : "keys", "expected a table");
	}
	for (int i = 0; i < table.u.tab.size; ++i) {
		const char *chord = table.u.tab.key[i];
		toml_datum_t value = table.u.tab.value[i];
		struct binding binding = {.mouse = mouse};
		if (!parse_trigger(&binding, chord)) {
			return invalid(value, chord, "invalid shortcut; see docs/configuration.md");
		}
		if (!is_string(value) || !parse_action(&binding, value.u.s)) {
			return invalid(value, chord, "invalid action; see docs/configuration.md");
		}
		if (!set_binding(config, binding)) {
			free(binding.command);
			return invalid(value, chord, "too many bindings");
		}
	}
	return true;
}

static void default_bindings(struct config *config) {
	const char *media_keys[] = {"XF86AudioRaiseVolume", "XF86AudioLowerVolume", "XF86AudioMute"};
	const char *media_commands[] = {"wpctl set-volume -l 1.0 @DEFAULT_AUDIO_SINK@ 5%+", "wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-", "wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"};
	for (size_t i = 0; i < 3; ++i) {
		set_binding(config, (struct binding){.trigger = xkb_keysym_from_name(media_keys[i], XKB_KEYSYM_NO_FLAGS),
			.action = BIND_EXEC, .command = strdup(media_commands[i])});
	}
	static const struct { uint32_t trigger, extra; enum binding_action action; } keys[] = {
		{XKB_KEY_Return, 0, BIND_TERMINAL}, {XKB_KEY_d, 0, BIND_LAUNCHER},
		{XKB_KEY_Return, WLR_MODIFIER_SHIFT, BIND_PROMOTE},
		{XKB_KEY_comma, 0, BIND_MONITOR_PREV}, {XKB_KEY_period, 0, BIND_MONITOR_NEXT},
		{XKB_KEY_i, 0, BIND_MASTER_INCREASE}, {XKB_KEY_o, 0, BIND_MASTER_DECREASE},
		{XKB_KEY_Tab, 0, BIND_FOCUS_NEXT}, {XKB_KEY_q, 0, BIND_CLOSE},
		{XKB_KEY_space, 0, BIND_LAYOUT}, {XKB_KEY_v, 0, BIND_FLOAT},
		{XKB_KEY_space, WLR_MODIFIER_SHIFT, BIND_KEYBOARD_NEXT},
		{XKB_KEY_f, 0, BIND_FULLSCREEN}, {XKB_KEY_m, 0, BIND_MAXIMIZE},
		{XKB_KEY_s, 0, BIND_SCRATCHPAD}, {XKB_KEY_s, WLR_MODIFIER_SHIFT, BIND_STORE_SCRATCHPAD},
		{XKB_KEY_Escape, WLR_MODIFIER_SHIFT, BIND_QUIT}, {XKB_KEY_r, WLR_MODIFIER_SHIFT, BIND_RELOAD},
	};
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
		set_binding(config, (struct binding){.modifiers = WLR_MODIFIER_LOGO | keys[i].extra,
			.trigger = keys[i].trigger, .action = keys[i].action});
	}
	for (int i = 0; i < WORKSPACE_COUNT; ++i) {
		set_binding(config, (struct binding){.modifiers = WLR_MODIFIER_LOGO,
			.trigger = XKB_KEY_1 + i, .action = BIND_WORKSPACE, .x = i});
		set_binding(config, (struct binding){.modifiers = WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT,
			.trigger = XKB_KEY_1 + i, .action = BIND_SEND, .x = i});
	}
	static const struct { uint32_t symbol; int x, y; } arrows[] = {
		{XKB_KEY_Left, -1, 0}, {XKB_KEY_Right, 1, 0}, {XKB_KEY_Up, 0, -1}, {XKB_KEY_Down, 0, 1},
	};
	for (size_t i = 0; i < sizeof(arrows) / sizeof(arrows[0]); ++i) {
		struct binding binding = {.modifiers = WLR_MODIFIER_LOGO, .trigger = arrows[i].symbol,
			.action = BIND_FOCUS, .x = arrows[i].x, .y = arrows[i].y};
		set_binding(config, binding);
		binding.modifiers = WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT;
		binding.action = BIND_MOVE;
		set_binding(config, binding);
		binding.modifiers = WLR_MODIFIER_LOGO | WLR_MODIFIER_CTRL;
		binding.action = BIND_RESIZE;
		set_binding(config, binding);
	}
	set_binding(config, (struct binding){.mouse = true, .modifiers = WLR_MODIFIER_LOGO,
		.trigger = BTN_LEFT, .action = BIND_DRAG});
	set_binding(config, (struct binding){.mouse = true, .modifiers = WLR_MODIFIER_LOGO,
		.trigger = BTN_RIGHT, .action = BIND_DRAG_RESIZE});
}

static bool read_rule(toml_datum_t table, struct window_rule *rule, const struct effect_options *effects) {
	if (!check_table(table, "rules",
			"app_id title output floating titlebar border allow_fullscreen dialog workspace width height x y opacity animations")) {
		return false;
	}
	toml_datum_t app_id = toml_get(table, "app_id"), title = toml_get(table, "title");
	if (app_id.type == TOML_UNKNOWN && title.type == TOML_UNKNOWN) {
		return invalid(table, "rules", "expected app_id or title to match");
	}
	if ((app_id.type != TOML_UNKNOWN && !read_string(app_id, "app_id", &rule->app_id)) ||
			(title.type != TOML_UNKNOWN && !read_string(title, "title", &rule->title))) {
		return false;
	}
	struct placement *place = &rule->place;
	toml_datum_t output = toml_get(table, "output");
	if (output.type != TOML_UNKNOWN && !read_string(output, "output", &place->output)) {
		return false;
	}
	int workspace = 1;
	if (!read_bool(table, "floating", &place->floating) ||
			!read_bool(table, "titlebar", &place->titlebar) ||
			!read_bool(table, "border", &place->border) ||
			!read_bool(table, "allow_fullscreen", &place->allow_fullscreen) ||
			!read_bool(table, "dialog", &place->dialog) ||
			!read_int(table, "workspace", &workspace, 1, WORKSPACE_COUNT) ||
			!read_int(table, "width", &place->width, 1, 16384) ||
			!read_int(table, "height", &place->height, 1, 16384) ||
			!read_int(table, "x", &place->x, -32768, 32767) ||
			!read_int(table, "y", &place->y, -32768, 32767) ||
			!read_float(table, "opacity", &place->opacity, 0, 1)) {
		return false;
	}
	place->workspace = (unsigned int)(workspace - 1);
	static const struct { const char *name; enum rule_field bit; } fields[] = {
		{"floating", RULE_FLOATING}, {"workspace", RULE_WORKSPACE}, {"width", RULE_WIDTH},
		{"height", RULE_HEIGHT}, {"x", RULE_X}, {"y", RULE_Y}, {"opacity", RULE_OPACITY},
		{"titlebar", RULE_TITLEBAR}, {"border", RULE_BORDER}, {"allow_fullscreen", RULE_ALLOW_FULLSCREEN},
		{"dialog", RULE_DIALOG},
	};
	for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
		if (toml_get(table, fields[i].name).type != TOML_UNKNOWN) {
			place->fields |= fields[i].bit;
		}
	}
	toml_datum_t animations = toml_get(table, "animations");
	if (animations.type != TOML_UNKNOWN) {
		if (!check_table(animations, "rules.animations", "enabled duration_ms speed easing stiffness damping opacity_easing zoom_ratio initial_opacity end_opacity "
				"window window_open window_close window_move window_resize fullscreen maximize floating focus scratchpad dialog_open dialog_close")) {
			return false;
		}
		rule->animations = malloc(sizeof(*rule->animations));
		if (rule->animations == NULL) { return false; }
		*rule->animations = *effects;
		if (!read_animations(animations, rule->animations)) { return false; }
		static const char *const events[ANIM_EVENT_COUNT] = {
			[ANIM_OPEN] = "window_open", [ANIM_CLOSE] = "window_close", [ANIM_MOVE] = "window_move",
			[ANIM_RESIZE] = "window_resize", [ANIM_FULLSCREEN] = "fullscreen", [ANIM_MAXIMIZE] = "maximize",
			[ANIM_FLOAT] = "floating", [ANIM_FOCUS] = "focus", [ANIM_SCRATCHPAD] = "scratchpad",
			[ANIM_DIALOG_OPEN] = "dialog_open", [ANIM_DIALOG_CLOSE] = "dialog_close",
		};
		bool all = false;
		static const char *const common[] = {"enabled", "duration_ms", "speed", "easing", "stiffness", "damping", "zoom_ratio", "initial_opacity", "end_opacity", "opacity_easing"};
		for (size_t i = 0; i < sizeof(common) / sizeof(common[0]); ++i) {
			all |= toml_get(animations, common[i]).type != TOML_UNKNOWN;
		}
		bool window = toml_get(animations, "window").type != TOML_UNKNOWN;
		for (size_t i = 0; i < ANIM_EVENT_COUNT; ++i) {
			if (events[i] != NULL && (all || toml_get(animations, events[i]).type != TOML_UNKNOWN ||
					(window && (i == ANIM_OPEN || i == ANIM_CLOSE || i == ANIM_DIALOG_OPEN || i == ANIM_DIALOG_CLOSE)))) {
				rule->animation_mask |= 1u << i;
			}
		}
		/* Window overrides also apply to dialogs unless the dialog event is explicit. */
		if (rule->animation_mask & (1u << ANIM_OPEN)) { rule->animation_mask |= 1u << ANIM_DIALOG_OPEN; }
		if (rule->animation_mask & (1u << ANIM_CLOSE)) { rule->animation_mask |= 1u << ANIM_DIALOG_CLOSE; }
		if ((window || toml_get(animations, "window_open").type != TOML_UNKNOWN) &&
				toml_get(animations, "dialog_open").type == TOML_UNKNOWN) {
			rule->animations->dialog_open_custom = true;
			rule->animations->animations[ANIM_DIALOG_OPEN] = rule->animations->animations[ANIM_OPEN];
		}
		if ((window || toml_get(animations, "window_close").type != TOML_UNKNOWN) &&
				toml_get(animations, "dialog_close").type == TOML_UNKNOWN) {
			rule->animations->dialog_close_custom = true;
			rule->animations->animations[ANIM_DIALOG_CLOSE] = rule->animations->animations[ANIM_CLOSE];
		}
	}

	return place->fields != 0 || place->output != NULL || rule->animations != NULL ||
		invalid(table, "rules", "expected a placement, opacity, or animation setting");
}

static bool read_rules(toml_datum_t array, struct config *config) {
	if (array.type != TOML_ARRAY || array.u.arr.size > MAX_RULES) {
		return invalid(array, "rules", "expected an array of up to 128 rules");
	}
	for (int i = 0; i < array.u.arr.size; ++i) {
		if (!read_rule(array.u.arr.elem[i], &config->rules[config->rule_count++], &config->effects)) {
			return false;
		}
	}
	return true;
}

struct placement config_placement(const struct config *config, const char *app_id, const char *title) {
	struct placement place = {
		.opacity = 1, .border = true,
		.allow_fullscreen = app_id == NULL || strcasecmp(app_id, "steam") != 0,
	};
	for (size_t i = 0; i < config->rule_count; ++i) {
		const struct window_rule *rule = &config->rules[i];
		if ((rule->app_id != NULL && (app_id == NULL || fnmatch(rule->app_id, app_id, 0) != 0)) ||
				(rule->title != NULL && (title == NULL || fnmatch(rule->title, title, 0) != 0))) {
			continue;
		}
		const struct placement *match = &rule->place;
		place.fields |= match->fields;
		if (match->output != NULL) { place.output = match->output; }
		if (match->fields & RULE_FLOATING) { place.floating = match->floating; }
		if (match->fields & RULE_WORKSPACE) { place.workspace = match->workspace; }
		if (match->fields & RULE_WIDTH) { place.width = match->width; }
		if (match->fields & RULE_HEIGHT) { place.height = match->height; }
		if (match->fields & RULE_X) { place.x = match->x; }
		if (match->fields & RULE_Y) { place.y = match->y; }
		if (match->fields & RULE_OPACITY) { place.opacity = match->opacity; }
		if (match->fields & RULE_TITLEBAR) { place.titlebar = match->titlebar; }
		if (match->fields & RULE_BORDER) { place.border = match->border; }
		if (match->fields & RULE_ALLOW_FULLSCREEN) { place.allow_fullscreen = match->allow_fullscreen; }
		if (match->fields & RULE_DIALOG) { place.dialog = match->dialog; }
	}
	return place;
}

struct animation_settings config_animation(const struct config *config,
		const char *app_id, const char *title, bool dialog, enum animation_event event) {
	if (dialog && event == ANIM_OPEN) { event = ANIM_DIALOG_OPEN; }
	if (dialog && event == ANIM_CLOSE) { event = ANIM_DIALOG_CLOSE; }
	if (event == ANIM_EVENT_COUNT) { return (struct animation_settings){0}; }
	struct animation_settings settings = *effects_animation(&config->effects, event);
	if (event == ANIM_WORKSPACE) { return settings; }
	for (size_t i = 0; i < config->rule_count; ++i) {
		const struct window_rule *rule = &config->rules[i];
		if (!(rule->animation_mask & (1u << event)) ||
				(rule->app_id != NULL && (app_id == NULL || fnmatch(rule->app_id, app_id, 0) != 0)) ||
				(rule->title != NULL && (title == NULL || fnmatch(rule->title, title, 0) != 0))) {
			continue;
		}
		settings = *effects_animation(rule->animations, event);
	}
	/* A disabled global event remains disabled, including --no-animations. */
	if (effects_animation(&config->effects, event)->duration_ms == 0) { settings.duration_ms = 0; }
	return settings;
}

static bool read_output_mode(toml_datum_t value, struct output_rule *rule) {
	toml_datum_t mode = toml_get(value, "mode");
	if (mode.type == TOML_UNKNOWN) {
		return true;
	}
	if (!is_string(mode) || rule->width || rule->height || rule->refresh_mhz) {
		return invalid(mode, "mode", "use a mode string or width, height and refresh_mhz");
	}
	rule->mode_set = true;
	if (strcmp(mode.u.s, "preferred") == 0) {
		return true;
	}
	int end = 0;
	if (sscanf(mode.u.s, "%5dx%5d%n", &rule->width, &rule->height, &end) != 2 || end == 0 ||
			rule->width < 1 || rule->width > 16384 || rule->height < 1 || rule->height > 16384) {
		return invalid(mode, "mode", "expected preferred or WIDTHxHEIGHT[@HZ]");
	}
	const char *tail = mode.u.s + end;
	if (*tail != '\0') {
		char *last = NULL;
		double hz = *tail == '@' ? strtod(tail + 1, &last) : 0;
		if (hz < 0.001 || hz > 1000 || !isfinite(hz) || last == NULL || *last != '\0') {
			return invalid(mode, "mode", "expected WIDTHxHEIGHT[@HZ]");
		}
		rule->refresh_mhz = lround(hz * 1000);
		rule->refresh_rounded = strchr(tail, '.') == NULL;
	}
	return true;
}

static bool read_outputs(toml_datum_t table, struct config *config) {
	if (table.type != TOML_TABLE || table.u.tab.size > MAX_OUTPUT_RULES) {
		return invalid(table, "outputs", "expected a table of up to 32 output names");
	}
	for (int i = 0; i < table.u.tab.size; ++i) {
		const char *name = table.u.tab.key[i];
		toml_datum_t value = table.u.tab.value[i];
		struct output_rule *rule = &config->outputs[config->output_count++];
		int rotation = 0;
		if (!check_table(value, name, "mode width height refresh_mhz scale x y rotation") ||
				!read_int(value, "width", &rule->width, 1, 16384) ||
				!read_int(value, "height", &rule->height, 1, 16384) ||
				!read_int(value, "refresh_mhz", &rule->refresh_mhz, 1, 1000000) ||
				!read_float(value, "scale", &rule->scale, 0.5, 4) ||
				!read_int(value, "x", &rule->x, -32768, 32767) ||
				!read_int(value, "y", &rule->y, -32768, 32767) ||
				!read_int(value, "rotation", &rotation, 0, 270) ||
				!read_output_mode(value, rule)) {
			return false;
		}
		if ((rule->width == 0) != (rule->height == 0) || (rule->refresh_mhz != 0 && rule->width == 0)) {
			return invalid(value, name, "width and height must be given together to select a mode");
		}
		rule->mode_set |= rule->width != 0;
		bool x_set = toml_get(value, "x").type != TOML_UNKNOWN;
		bool y_set = toml_get(value, "y").type != TOML_UNKNOWN;
		if (x_set != y_set) {
			return invalid(value, name, "x and y must be given together");
		}
		if (rotation % 90 != 0) {
			return invalid(value, "rotation", "expected 0, 90, 180 or 270 degrees");
		}
		rule->transform = rotation / 90;
		rule->positioned = x_set;
		rule->name = strdup(name);
		if (rule->name == NULL) {
			return invalid(value, name, "out of memory");
		}
	}
	return true;
}

const struct output_rule *config_output(const struct config *config, const char *name) {
	for (size_t i = 0; i < config->output_count; ++i) {
		if (strcmp(config->outputs[i].name, name) == 0) {
			return &config->outputs[i];
		}
	}
	return NULL;
}

static char *path_join(const char *base, size_t length, const char *name) {
	size_t name_length = strlen(name);
	char *path = malloc(length + name_length + 2);
	if (path != NULL) {
		memcpy(path, base, length);
		path[length] = '/';
		memcpy(path + length + 1, name, name_length + 1);
	}
	return path;
}

char *config_user_path(const char *name) {
	const char *xdg = getenv("XDG_CONFIG_HOME");
	if (xdg != NULL && xdg[0] == '/') {
		return path_join(xdg, strlen(xdg), name);
	}
	const char *home = getenv("HOME");
	if (home == NULL || home[0] != '/') {
		return NULL;
	}
	char *base = path_join(home, strlen(home), ".config");
	char *path = base != NULL ? path_join(base, strlen(base), name) : NULL;
	free(base);
	return path;
}

void config_write_example(const char *path) {
	struct stat info;
	if (path == NULL || lstat(path, &info) == 0 || errno != ENOENT) {
		return;
	}
	char *directory = strdup(path);
	char *template = NULL;
	int saved = ENOMEM;
	if (directory == NULL) {
		goto fail;
	}
	for (char *slash = directory + 1; (slash = strchr(slash, '/')) != NULL; ++slash) {
		*slash = '\0';
		int made = mkdir(directory, 0700);
		saved = errno;
		*slash = '/';
		if (made != 0 && saved != EEXIST) {
			goto fail;
		}
	}
	const char *end = strrchr(directory, '/');
	template = path_join(directory, (size_t)(end - directory), ".config.toml.XXXXXX");
	if (template == NULL) {
		saved = ENOMEM;
		goto fail;
	}
	int fd = mkstemp(template);
	if (fd == -1) {
		saved = errno;
		goto fail;
	}
	static const char example[] = OPOSSUMWM_EXAMPLE_CONFIG;
	size_t offset = 0;
	saved = 0;
	while (offset < sizeof(example) - 1) {
		ssize_t count = write(fd, example + offset, sizeof(example) - 1 - offset);
		if (count < 0 && errno == EINTR) {
			continue;
		}
		if (count <= 0) {
			saved = count < 0 ? errno : EIO;
			break;
		}
		offset += (size_t)count;
	}
	if (close(fd) != 0 && saved == 0) {
		saved = errno;
	}
	if (saved == 0 && link(template, path) != 0 && errno != EEXIST) {
		saved = errno;
	}
	unlink(template);
	if (saved == 0) {
		free(template);
		free(directory);
		return;
	}
fail:
	fprintf(stderr, "%s: could not create the example configuration: %s\n", path, strerror(saved));
	free(template);
	free(directory);
}

static bool read_file(const char *path, bool allow_missing, toml_result_t *result) {
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0) {
		if (allow_missing && errno == ENOENT) {
			*result = toml_parse_named("", 0, path);
			return result->ok;
		}
		fprintf(stderr, "%s: %s\n", path, strerror(errno));
		return false;
	}
	struct stat info;
	if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size > MAX_CONFIG_BYTES) {
		fprintf(stderr, "%s: expected a regular file no larger than 256 KiB\n", path);
		close(fd);
		return false;
	}
	char *data = malloc(MAX_CONFIG_BYTES + 1);
	if (data == NULL) {
		fprintf(stderr, "%s: out of memory\n", path);
		close(fd);
		return false;
	}
	int length = 0;
	while (length <= MAX_CONFIG_BYTES) {
		ssize_t count = read(fd, data + length, MAX_CONFIG_BYTES + 1 - (size_t)length);
		if (count < 0 && errno == EINTR) {
			continue;
		}
		if (count < 0) {
			fprintf(stderr, "%s: %s\n", path, strerror(errno));
			close(fd);
			free(data);
			return false;
		}
		if (count == 0) {
			break;
		}
		length += (int)count;
	}
	close(fd);
	if (length > MAX_CONFIG_BYTES || memchr(data, '\0', (size_t)length) != NULL) {
		fprintf(stderr, "%s: expected a TOML file up to 256 KiB with no NUL bytes\n", path);
		free(data);
		return false;
	}
	*result = toml_parse_named(data, length, path);
	free(data);
	if (!result->ok) {
		fprintf(stderr, "%s: %s\n", path, result->errmsg);
	}
	return result->ok;
}

static bool merge_file(toml_result_t *config, const toml_result_t *file, const char *path) {
	toml_result_t merged = toml_merge(config, file);
	toml_free(*config);
	*config = merged;
	if (!config->ok) {
		fprintf(stderr, "%s: could not merge configuration: %s\n", path, config->errmsg);
	}
	return config->ok;
}

static bool read_includes(const char *path, toml_datum_t array, toml_result_t *config, struct config *settings) {
	if (array.type != TOML_ARRAY || array.u.arr.size > MAX_INCLUDES) {
		return invalid(array, "include", "expected an array of up to 16 paths");
	}
	const char *slash = strrchr(path, '/');
	for (int i = 0; i < array.u.arr.size; ++i) {
		toml_datum_t value = array.u.arr.elem[i];
		if (!is_string(value)) {
			return invalid(value, "include", "expected a nonempty file path");
		}
		char *relative = NULL;
		const char *name = value.u.s;
		if (slash != NULL && name[0] != '/') {
			relative = path_join(path, (size_t)(slash - path), name);
			if (relative == NULL) {
				return invalid(value, "include", "out of memory");
			}
			name = relative;
		}
		toml_result_t file = {0};
		bool ok = read_file(name, false, &file);
		if (ok) {
			toml_datum_t nested = toml_get(file.toptab, "include");
			ok = nested.type == TOML_UNKNOWN || invalid(nested, "include", "only allowed in the main file");
		}
		if (ok) {
			ok = merge_file(config, &file, name);
			if (ok) {
				char *copy = strdup(name);
				ok = copy != NULL;
				if (ok) settings->files[settings->file_count++] = copy;
			}
		}
		toml_free(file);
		free(relative);
		if (!ok) {
			return false;
		}
	}
	return true;
}

static bool read_keyboard(toml_datum_t table, struct keyboard_options *keyboard) {
	if (!check_table(table, "keyboard", "layout variant options repeat_rate repeat_delay numlock") ||
			!read_int(table, "repeat_rate", &keyboard->repeat_rate, 0, 100) ||
			!read_bool(table, "numlock", &keyboard->numlock) ||
			!read_int(table, "repeat_delay", &keyboard->repeat_delay, 0, 5000)) {
		return false;
	}
	toml_datum_t layout = toml_get(table, "layout"), variant = toml_get(table, "variant");
	toml_datum_t options = toml_get(table, "options");
	return (layout.type == TOML_UNKNOWN || read_string(layout, "layout", &keyboard->layout)) &&
		(variant.type == TOML_UNKNOWN || read_string(variant, "variant", &keyboard->variant)) &&
		(options.type == TOML_UNKNOWN || read_string(options, "options", &keyboard->options));
}

static bool read_touchpad(toml_datum_t table, struct touchpad_options *touchpad) {
	if (!check_table(table, "touchpad", "tap_to_click natural_scroll")) {
		return false;
	}
	bool tap = false, scroll = false;
	if (!read_bool(table, "tap_to_click", &tap) || !read_bool(table, "natural_scroll", &scroll)) {
		return false;
	}
	if (toml_get(table, "tap_to_click").type != TOML_UNKNOWN) {
		touchpad->tap_to_click = tap;
	}
	if (toml_get(table, "natural_scroll").type != TOML_UNKNOWN) {
		touchpad->natural_scroll = scroll;
	}
	return true;
}

static bool read_pointer(toml_datum_t table, struct pointer_options *pointer) {
	if (!check_table(table, "pointer", "accel_profile accel_speed") ||
			!read_number(table, "accel_speed", &pointer->accel_speed, -1, 1)) { return false; }
	toml_datum_t profile = toml_get(table, "accel_profile");
	if (profile.type != TOML_UNKNOWN) {
		static const char *const names[] = {"default", "flat", "adaptive"};
		int choice;
		if (!read_choice(profile, "accel_profile", names, 3, &choice, "expected default, flat, or adaptive")) { return false; }
		pointer->accel_profile = choice - 1;
	}
	return true;
}

static bool compile_keymap(struct keyboard_options *keyboard) {
	struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (context != NULL) {
		struct xkb_rule_names names = {
			.layout = keyboard->layout,
			.variant = keyboard->variant,
			.options = keyboard->options,
		};
		keyboard->keymap = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
		xkb_context_unref(context);
	}
	if (keyboard->keymap == NULL) {
		fputs("Could not compile the XKB keymap. Check [keyboard] layout, variant, and options.\n", stderr);
		return false;
	}
	return true;
}

static bool read_desktop(toml_datum_t table, struct desktop_options *desktop) {
	if (!check_table(table, "desktop", "terminal launcher bar notifications startup")) { return false; }
	const char *names[] = {"terminal", "launcher", "bar", "notifications", "startup"};
	char **values[] = {&desktop->terminal, &desktop->launcher, &desktop->bar, &desktop->notifications, &desktop->startup};
	for (size_t i = 0; i < 5; ++i) {
		toml_datum_t value = toml_get(table, names[i]);
		if (value.type == TOML_UNKNOWN) { continue; }
		if (value.type != TOML_STRING || strlen(value.u.s) != (size_t)value.u.str.len) {
			return invalid(value, names[i], "expected a command string");
		}
		*values[i] = strdup(value.u.s);
		if (*values[i] == NULL) { return invalid(value, names[i], "out of memory"); }
	}
	return true;
}

static bool read_config(toml_datum_t root, struct config *config) {
	if (!check_table(root, "root", "include desktop general workspaces theme decoration blur animations keys mouse keyboard touchpad pointer rules outputs")) {
		return false;
	}
	/* A preset supplies defaults. Explicit decoration and effect settings win. */
	toml_datum_t general = toml_get(root, "general"), workspaces = toml_get(root, "workspaces");
	toml_datum_t theme = toml_get(root, "theme"), decoration = toml_get(root, "decoration");
	toml_datum_t blur = toml_get(root, "blur"), animation = toml_get(root, "animations");
	toml_datum_t keys = toml_get(root, "keys"), mouse = toml_get(root, "mouse");
	toml_datum_t keyboard = toml_get(root, "keyboard"), touchpad = toml_get(root, "touchpad");
	toml_datum_t pointer = toml_get(root, "pointer");
	toml_datum_t rules = toml_get(root, "rules"), outputs = toml_get(root, "outputs");
	return (toml_get(root, "desktop").type == TOML_UNKNOWN || read_desktop(toml_get(root, "desktop"), &config->desktop)) &&
		(general.type == TOML_UNKNOWN || read_general(general, config)) &&
		(workspaces.type == TOML_UNKNOWN || read_workspaces(workspaces, config)) &&
		(theme.type == TOML_UNKNOWN || read_theme(theme, &config->effects)) &&
		(decoration.type == TOML_UNKNOWN || read_decoration(decoration, &config->effects)) &&
		(blur.type == TOML_UNKNOWN || read_blur(blur, &config->effects)) &&
		(animation.type == TOML_UNKNOWN || read_animations(animation, &config->effects)) &&
		(keys.type == TOML_UNKNOWN || read_bindings(keys, config, false)) &&
		(mouse.type == TOML_UNKNOWN || read_bindings(mouse, config, true)) &&
		(keyboard.type == TOML_UNKNOWN || read_keyboard(keyboard, &config->keyboard)) &&
		(touchpad.type == TOML_UNKNOWN || read_touchpad(touchpad, &config->touchpad)) &&
		(pointer.type == TOML_UNKNOWN || read_pointer(pointer, &config->pointer)) &&
		(rules.type == TOML_UNKNOWN || read_rules(rules, config)) &&
		(outputs.type == TOML_UNKNOWN || read_outputs(outputs, config));
}

bool config_load(struct config *config, const char *path, bool allow_missing) {
	*config = (struct config){
		.reload_on_save = true, .cursor_size = 24, .gaps_inner_x = -1, .gaps_inner_y = -1, .gaps_outer_x = -1, .gaps_outer_y = -1,
		.gaps_inner = 8, .gaps_outer = 8, .gaps_single = -1, .effects = effects_default_options(),
		.fullscreen_confine = true, .focus_follows_mouse = true, .master_count = 1,
		.keyboard = {.repeat_rate = 25, .repeat_delay = 600},
		.touchpad = {.tap_to_click = -1, .natural_scroll = -1},
		.pointer = {.accel_profile = -1, .accel_speed = NAN},
	};
	default_bindings(config);
	if (path == NULL) {
		return compile_keymap(&config->keyboard);
	}
	toml_option_t parser = toml_default_option();
	parser.check_utf8 = true;
	toml_set_option(parser);
	toml_result_t main_file = {0};
	config->files[0] = strdup(path);
	config->file_count = config->files[0] != NULL ? 1 : 0;
	bool ok = config->file_count != 0 && read_file(path, allow_missing, &main_file);
	if (ok) {
		toml_datum_t include = toml_get(main_file.toptab, "include");
		if (include.type == TOML_UNKNOWN) {
			ok = read_config(main_file.toptab, config);
		} else {
			toml_result_t merged = toml_parse_named("", 0, path);
			ok = merged.ok && read_includes(path, include, &merged, config) &&
				merge_file(&merged, &main_file, path) && read_config(merged.toptab, config);
			toml_free(merged);
		}
	}
	toml_free(main_file);
	ok = ok && compile_keymap(&config->keyboard);
	if (!ok) {
		config_finish(config);
	}
	return ok;
}

static void override_animations(struct effect_options *effects, const struct effect_overrides *overrides) {
	unsigned int fields = overrides->fields;
	for (size_t i = 0; i < ANIM_EVENT_COUNT; ++i) {
		struct animation_settings *event = &effects->animations[i];
		if (fields & OVERRIDE_DURATION) {
			event->duration_ms = i == ANIM_FOCUS ? overrides->duration_ms / 2 : overrides->duration_ms;
		}
		if ((fields & OVERRIDE_CURVE) && i != ANIM_FOCUS) {
			event->curve = overrides->curve;
		}
		if ((fields & OVERRIDE_WINDOW_STYLE) && (i == ANIM_OPEN || i == ANIM_CLOSE || i == ANIM_SCRATCHPAD ||
				i == ANIM_DIALOG_OPEN || i == ANIM_DIALOG_CLOSE)) {
			event->style = overrides->style;
		}
	}
}

void config_apply_overrides(struct config *config, const struct effect_overrides *overrides) {
	struct effect_options *effects = &config->effects;
	unsigned int fields = overrides->fields;
	override_animations(effects, overrides);
	for (size_t i = 0; i < config->rule_count; ++i) {
		if (config->rules[i].animations != NULL) { override_animations(config->rules[i].animations, overrides); }
	}
	if (fields & OVERRIDE_DECORATIONS) { effects->decorations = effects->background_enabled = false; }
	if (fields & OVERRIDE_SHADOWS) { effects->shadows = false; }
	if (fields & OVERRIDE_OPACITY) { effects->inactive_opacity = overrides->inactive_opacity; }
	if (fields & OVERRIDE_BLUR) { effects->blur = true; }
	if (fields & OVERRIDE_BLUR_RADIUS) { effects->blur_radius = overrides->blur_radius; }
	if (fields & OVERRIDE_BLUR_PASSES) { effects->blur_passes = overrides->blur_passes; }
	if (fields & OVERRIDE_BLUR_STRENGTH) { effects->blur_strength = overrides->blur_strength; }
#ifndef OPOSSUMWM_SCENEFX
	if (effects->blur) {
		fputs("Blur requires opossumwm-fx. Continuing with the standard renderer.\n", stderr);
		effects->blur = false;
	}
#endif
}

void config_finish(struct config *config) {
	for (size_t i = 0; i < config->file_count; ++i) free(config->files[i]);
	free(config->cursor_theme);
	free(config->desktop.terminal); free(config->desktop.launcher); free(config->desktop.bar);
	free(config->desktop.notifications); free(config->desktop.startup);
	xkb_keymap_unref(config->keyboard.keymap);
	free(config->keyboard.layout);
	free(config->keyboard.variant);
	free(config->keyboard.options);
	for (size_t i = 0; i < config->binding_count; ++i) {
		free(config->bindings[i].command);
	}
	for (size_t i = 0; i < config->rule_count; ++i) {
		free(config->rules[i].app_id);
		free(config->rules[i].title);
		free(config->rules[i].place.output);
		free(config->rules[i].animations);
	}
	for (size_t i = 0; i < config->output_count; ++i) {
		free(config->outputs[i].name);
	}
}
