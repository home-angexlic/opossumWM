/* SPDX-License-Identifier: MIT */
#include <math.h>
#include "animation.h"

uint64_t animation_time(const struct timespec *time) {
	return (uint64_t)time->tv_sec * UINT64_C(1000000000) + (uint64_t)time->tv_nsec;
}

uint64_t animation_now(void) {
	struct timespec now;
	return clock_gettime(CLOCK_MONOTONIC, &now) == 0 ? animation_time(&now) : 0;
}

void animation_start(struct animation *animation, uint64_t now,
		unsigned int milliseconds, enum animation_curve curve) {
	*animation = (struct animation){
		.started = now,
		.duration = now != 0 ? (uint64_t)milliseconds * UINT64_C(1000000) : 0,
		.curve = curve,
	};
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
	case CURVE_LINEAR:
		return t;
	case CURVE_SPRING:
		return 1 - exp(-6 * t) * cos(10 * t);
	case CURVE_BOUNCE:
		return bounce(t);
	case CURVE_EASE_OUT:
		break;
	}
	double remaining = 1 - t;
	return 1 - remaining * remaining * remaining;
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
	};
}
