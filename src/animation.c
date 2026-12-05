/* SPDX-License-Identifier: MIT */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "animation.h"

uint64_t animation_time(const struct timespec *time) {
	return (uint64_t)time->tv_sec * UINT64_C(1000000000) + (uint64_t)time->tv_nsec;
}

uint64_t animation_now(void) {
	struct timespec now;
	return clock_gettime(CLOCK_MONOTONIC, &now) == 0 ? animation_time(&now) : 0;
}

double animation_cycle_phase(uint64_t now_ns, uint32_t cycle_ms) {
	if (cycle_ms == 0) {
		return 0;
	}
	uint64_t period_ns = (uint64_t)cycle_ms * UINT64_C(1000000);
	return (double)(now_ns % period_ns) / (double)period_ns;
}

bool animation_parse_curve(const char *name, enum animation_curve *curve) {
	static const char *const names[] = {"ease-out", "linear", "spring", "bounce"};
	if (strcmp(name, "ease-in") == 0) { *curve = CURVE_EASE_IN; return true; }
	if (strcmp(name, "ease-in-out") == 0) { *curve = CURVE_EASE_IN_OUT; return true; }
	if (strcmp(name, "ease_out_cubic") == 0) {
		*curve = CURVE_EASE_OUT;
		return true;
	}
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
		if (strcmp(names[i], name) == 0) {
			*curve = (enum animation_curve)i;
			return true;
		}
	}
	return false;
}

bool animation_parse_style(const char *name, enum animation_style *style) {
	static const char *const names[] = {"slide", "fade", "zoom", "pop", "scale",
		"slide-fade", "slide-zoom", "expand"};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
		if (strcmp(names[i], name) == 0) {
			*style = (enum animation_style)i;
			return true;
		}
	}
	return false;
}

bool animation_parse_workspace_style(const char *name, enum animation_style *style) {
	static const char *const names[] = {"workspace-sweep", "workspace-lift", "workspace-crossfade", "workspace-focus", "workspace-push", "workspace-cover"};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
		if (strcmp(name, names[i]) == 0) {
			*style = STYLE_WORKSPACE_SWEEP + (enum animation_style)i;
			return true;
		}
	}
	/* Existing configurations keep working; window-only effects are replaced
	 * by workspace transitions rather than being applied to each tile. */
	enum animation_style old;
	if (!animation_parse_style(name, &old) || old == STYLE_EXPAND) return false;
	*style = old == STYLE_FADE ? STYLE_WORKSPACE_CROSSFADE :
		(old == STYLE_SLIDE || old == STYLE_SLIDE_FADE || old == STYLE_SLIDE_ZOOM) ?
		STYLE_WORKSPACE_SWEEP : STYLE_WORKSPACE_FOCUS;
	return true;
}

void animation_start(struct animation *animation, uint64_t now,
		const struct animation_settings *settings) {
	*animation = (struct animation){
		.started = now,
		.duration = now != 0 ? (uint64_t)settings->duration_ms * UINT64_C(1000000) : 0,
		.curve = settings->curve,
		.stiffness = settings->stiffness,
		.damping = settings->damping,
	};
	animation->opacity_custom = settings->opacity_custom;
	animation->opacity_curve = settings->opacity_curve;
	animation->initial_opacity = settings->initial_opacity;
	animation->end_opacity = settings->end_opacity;
	memcpy(animation->opacity_bezier, settings->opacity_bezier, sizeof(animation->opacity_bezier));
	memcpy(animation->bezier, settings->bezier, sizeof(animation->bezier));
}

void animation_offset(const struct animation_settings *settings, int auto_x, int auto_y,
		int *dx, int *dy) {
	*dx = *dy = 0;
	if (settings->style != STYLE_SLIDE && settings->style != STYLE_SLIDE_FADE &&
			settings->style != STYLE_SLIDE_ZOOM && settings->style != STYLE_WORKSPACE_SWEEP &&
			settings->style != STYLE_WORKSPACE_LIFT) {
		return;
	}
	if (settings->style == STYLE_WORKSPACE_LIFT) { auto_y = auto_x; auto_x = 0; }
	int natural_distance = abs(auto_x) + abs(auto_y);
	int distance = settings->distance > 0 ? settings->distance : natural_distance;
	switch (settings->direction) {
	case DIR_AUTO:
		if (natural_distance > 0) {
			*dx = auto_x * distance / natural_distance;
			*dy = auto_y * distance / natural_distance;
		}
		break;
	case DIR_UP: *dy = distance; break;
	case DIR_DOWN: *dy = -distance; break;
	case DIR_LEFT: *dx = distance; break;
	case DIR_RIGHT: *dx = -distance; break;
	}
}

double animation_window_scale(enum animation_style style) {
	switch (style) {
	case STYLE_ZOOM: return 0.92;
	case STYLE_POP: return 0.88;
	case STYLE_SCALE: return 0.82;
	case STYLE_SLIDE_ZOOM: return 0.92;
	case STYLE_EXPAND: return 1.06;
	case STYLE_WORKSPACE_FOCUS: return 0.92;
	default: return 1;
	}
}

bool animation_fades(enum animation_style style) {
	return style != STYLE_SLIDE && style != STYLE_WORKSPACE_PUSH && style != STYLE_WORKSPACE_COVER;
}

/* Invert x(t) with bounded bisection, including flat endpoint tangents. */
static double cubic(double t, double a, double b) {
	double u = 1 - t;
	return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
}

static double bezier_progress(double x, const double points[4]) {
	double lo = 0, hi = 1, t = x;
	for (int i = 0; i < 16; ++i) {
		double value = cubic(t, points[0], points[2]);
		if (fabs(value - x) < 0.000001) { break; }
		if (value < x) { lo = t; } else { hi = t; }
		t = (lo + hi) * 0.5;
	}
	return cubic(t, points[1], points[3]);
}

struct appearance appearance_scaled(struct appearance appearance, double scale) {
	double change = appearance.scale - scale;
	appearance.box.x += (int)lround(appearance.box.width * change / 2);
	appearance.box.y += (int)lround(appearance.box.height * change / 2);
	appearance.scale = scale;
	return appearance;
}

struct appearance appearance_workspace_scaled(struct appearance appearance, struct wlr_box output, double scale) {
	/* All tiles share the monitor center: the layout moves as one surface,
	 * rather than every window independently opening in its own tile. */
	double ratio = scale / appearance.scale;
	double cx = output.x + output.width / 2.0, cy = output.y + output.height / 2.0;
	appearance.box.x = (int)lround(cx + (appearance.box.x - cx) * ratio);
	appearance.box.y = (int)lround(cy + (appearance.box.y - cy) * ratio);
	appearance.scale = scale;
	return appearance;
}

static double bounce(double t) {
	const double factor = 7.5625, span = 2.75;
	if (t < 1 / span) {
		return factor * t * t;
	}
	if (t < 2 / span) {
		t -= 1.5 / span;
		return factor * t * t + 0.75;
	}
	if (t < 2.5 / span) {
		t -= 2.25 / span;
		return factor * t * t + 0.9375;
	}
	t -= 2.625 / span;
	return factor * t * t + 0.984375;
}

double animation_progress(struct animation *animation, uint64_t now) {
	if (animation->duration == 0 || now == 0 ||
			(now >= animation->started && now - animation->started >= animation->duration)) {
		animation->duration = 0;
		return 1;
	}
	if (now <= animation->started) {
		return 0;
	}
	double t = (double)(now - animation->started) / animation->duration;
	switch (animation->curve) {
	case CURVE_EASE_IN:
		return t * t * t;
	case CURVE_EASE_IN_OUT:
		return t * t * t * (10 + t * (-15 + 6 * t));
	case CURVE_LINEAR:
		return t;
	case CURVE_SPRING:
		{
		/* Envelope reaches zero with zero velocity at the deadline. */
		double envelope = exp(-animation->damping * t) * (1 - t) * (1 - t);
		return 1 - envelope * cos(sqrt(animation->stiffness) * t);
		}
	case CURVE_BOUNCE:
		return bounce(t);
	case CURVE_POP:
		t -= 1;
		return 1 + t * t * (3.2 * t + 2.2);
	case CURVE_BEZIER:
		return bezier_progress(t, animation->bezier);
	case CURVE_EASE_OUT:
		break;
	}
	double remaining = 1 - t;
	return 1 - remaining * remaining * remaining;
}

double animation_opacity_progress(const struct animation *animation, uint64_t now) {
	struct animation opacity = *animation;
	if (!opacity.opacity_custom && (opacity.curve == CURVE_SPRING || opacity.curve == CURVE_POP || opacity.curve == CURVE_BOUNCE)) { opacity.curve = CURVE_EASE_OUT; }
	if (opacity.opacity_custom) {
		opacity.curve = opacity.opacity_curve;
		memcpy(opacity.bezier, opacity.opacity_bezier, sizeof(opacity.bezier));
	}
	return animation_progress(&opacity, now);
}

float opacity_mix(float from, float to, double progress) {
	return (float)fmin(1, fmax(0, from + (to - from) * progress));
}

static int mix_int(int from, int to, double progress) {
	return (int)lround(from + ((double)to - from) * progress);
}

struct appearance appearance_mix(struct appearance from, struct appearance to, double progress) {
	int width = mix_int(from.box.width, to.box.width, progress);
	int height = mix_int(from.box.height, to.box.height, progress);
	return (struct appearance){
		.box = {
			.x = mix_int(from.box.x, to.box.x, progress),
			.y = mix_int(from.box.y, to.box.y, progress),
			.width = width > 0 ? width : 1,
			.height = height > 0 ? height : 1,
		},
		.opacity = opacity_mix(from.opacity, to.opacity, progress),
		.scale = fmax(0.01, from.scale + (to.scale - from.scale) * progress),
	};
}
