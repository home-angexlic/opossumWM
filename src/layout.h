/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_LAYOUT_H
#define OPOSSUMWM_LAYOUT_H

#include <stddef.h>
#include <wlr/util/box.h>

enum layout_kind {
	LAYOUT_DWINDLE,
	LAYOUT_MASTER,
	LAYOUT_MONOCLE,
	LAYOUT_COUNT,
};

enum { MASTER_COUNT_MAX = 32, SPLIT_SCALE = 10000, SPLIT_HALF = SPLIT_SCALE / 2 };

struct layout {
	struct wlr_box remaining;
	struct wlr_box stack;
	enum layout_kind kind;
	size_t count, index, master_count;
	int split, inner_gap, inner_gap_y;
};

struct wlr_box layout_inset(struct wlr_box area, int outer_gap);
void layout_begin(struct layout *layout, struct wlr_box area, enum layout_kind kind,
	size_t count, size_t master_count, int split, int inner_gap, int outer_gap);
struct wlr_box layout_next(struct layout *layout);

#endif
