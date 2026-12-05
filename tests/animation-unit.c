/* SPDX-License-Identifier: MIT */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include "animation.h"

int main(void) {
	/* Monotonic time is nanoseconds; border cycle settings are milliseconds. */
	assert(animation_cycle_phase(0, 3000) == 0);
	assert(fabs(animation_cycle_phase(UINT64_C(750000000), 3000) - 0.25) < 0.000001);
	assert(fabs(animation_cycle_phase(UINT64_C(1500000000), 3000) - 0.5) < 0.000001);
	assert(animation_cycle_phase(UINT64_C(3000000000), 3000) == 0);
	struct animation_settings settings = {
		.duration_ms = 1000, .curve = CURVE_BEZIER,
		.bezier = {0.42, 0, 0.58, 1},
	};
	struct animation motion;
	animation_start(&motion, 100, &settings);
	assert(animation_progress(&motion, 100) == 0);
	assert(fabs(animation_progress(&motion, 500000100) - 0.5) < 0.00001);
	double previous = 0;
	for (unsigned int i = 1; i < 1000; ++i) {
		double value = animation_progress(&motion, 100 + (uint64_t)i * 1000000);
		assert(value >= previous && value >= 0 && value <= 1);
		previous = value;
	}
	assert(animation_progress(&motion, 1000000100) == 1 && motion.duration == 0);
	settings.bezier[0] = 0; settings.bezier[1] = 0;
	settings.bezier[2] = 0; settings.bezier[3] = 1;
	animation_start(&motion, 100, &settings);
	assert(isfinite(animation_progress(&motion, 101)));
	/* CSS cubic-bezier(.25, .1, .25, 1) at x=.5 is about .8024. */
	settings.bezier[0] = 0.25; settings.bezier[1] = 0.1;
	settings.bezier[2] = 0.25; settings.bezier[3] = 1;
	animation_start(&motion, 100, &settings);
	assert(fabs(animation_progress(&motion, 500000100) - 0.802403) < 0.00001);
	settings.bezier[1] = 2; settings.bezier[3] = 2;
	animation_start(&motion, 100, &settings);
	assert(animation_progress(&motion, 500000100) > 1);
	struct appearance from = {.scale = 1}, to = {.scale = 0.5};
	assert(appearance_mix(from, to, 3).scale > 0);
	settings.curve = CURVE_SPRING; settings.stiffness = 1; settings.damping = 1;
	animation_start(&motion, 100, &settings);
	assert(fabs(animation_progress(&motion, 999999100) - 1) < 0.00001);
	settings.curve = CURVE_EASE_IN_OUT;
	animation_start(&motion, 100, &settings);
	assert(fabs(animation_progress(&motion, 500000100) - 0.5) < 0.00001);
	double last = 0;
	for (unsigned int i = 1; i < 1000; ++i) {
		double p = animation_progress(&motion, 100 + (uint64_t)i * 1000000);
		assert(p >= last && p <= 1); last = p;
	}
	for (enum animation_style style = STYLE_SLIDE; style <= STYLE_EXPAND; ++style) {
		settings.style = style;
		int dx, dy;
		animation_offset(&settings, 100, 0, &dx, &dy);
		bool slides = style == STYLE_SLIDE || style == STYLE_SLIDE_FADE || style == STYLE_SLIDE_ZOOM;
		assert(dx == (slides ? 100 : 0) && dy == 0);
		assert(animation_window_scale(style) > 0);
	}
	enum animation_style parsed;
	assert(animation_parse_workspace_style("workspace-sweep", &parsed) && parsed == STYLE_WORKSPACE_SWEEP);
	assert(!animation_parse_style("workspace-sweep", &parsed));
	assert(animation_parse_workspace_style("workspace-push", &parsed) && parsed == STYLE_WORKSPACE_PUSH);
	assert(animation_parse_workspace_style("workspace-cover", &parsed) && parsed == STYLE_WORKSPACE_COVER);
	assert(!animation_fades(STYLE_WORKSPACE_PUSH) && !animation_fades(STYLE_WORKSPACE_COVER));
	assert(!animation_parse_workspace_style("expand", &parsed));
	settings.style = STYLE_WORKSPACE_LIFT;
	int dx, dy;
	animation_offset(&settings, 160, 0, &dx, &dy);
	assert(dx == 0 && dy == 160);
	struct wlr_box bounds = {.width=1000, .height=800};
	struct appearance left = {.box={0,0,500,800}, .scale=1};
	struct appearance right = {.box={500,0,500,800}, .scale=1};
	left = appearance_workspace_scaled(left, bounds, 0.9);
	right = appearance_workspace_scaled(right, bounds, 0.9);
	assert(left.box.x == 50 && right.box.x == 500 && left.box.y == 40);
	assert(left.box.x + left.box.width * left.scale == right.box.x);
	return 0;
}
