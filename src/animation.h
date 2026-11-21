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
};

struct animation {
	uint64_t started;
	uint64_t duration;
	enum animation_curve curve;
};

struct appearance {
	struct wlr_box box;
	float opacity;
};

uint64_t animation_time(const struct timespec *time);
uint64_t animation_now(void);
void animation_start(struct animation *animation, uint64_t now,
	unsigned int milliseconds, enum animation_curve curve);
double animation_progress(struct animation *animation, uint64_t now);
struct appearance appearance_mix(struct appearance from, struct appearance to, double progress);
float opacity_mix(float from, float to, double progress);

#endif
