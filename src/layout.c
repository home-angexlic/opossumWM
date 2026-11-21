/* SPDX-License-Identifier: MIT */
#include <stdbool.h>
#include "layout.h"

enum {
	OUTER_GAP = 8,
	INNER_GAP = 8,
};

static struct wlr_box split_box(struct wlr_box *rest, bool horizontal, int percent) {
	struct wlr_box first = *rest;
	int size = horizontal ? rest->width : rest->height;
	if (size < 2) {
		return first;
	}
	int gap = size > INNER_GAP + 2 ? INNER_GAP : 0;
	int available = size - gap;
	int part = percent > 0 ? (int)((long long)available * percent / 100) : available / 2;
	part = part < 1 ? 1 : part >= available ? available - 1 : part;
	if (horizontal) {
		first.width = part;
		rest->x += part + gap;
		rest->width -= part + gap;
	} else {
		first.height = part;
		rest->y += part + gap;
		rest->height -= part + gap;
	}
	return first;
}

void layout_begin(struct layout *layout, struct wlr_box area, enum layout_kind kind,
		size_t count, int split) {
	int x = area.width > 2 * OUTER_GAP ? OUTER_GAP : 0;
	int y = area.height > 2 * OUTER_GAP ? OUTER_GAP : 0;
	*layout = (struct layout){
		.remaining = {area.x + x, area.y + y, area.width - 2 * x, area.height - 2 * y},
		.kind = kind,
		.count = count,
		.split = split,
	};
}

struct wlr_box layout_next(struct layout *layout) {
	size_t index = layout->index++;
	size_t left = layout->count - index;
	struct wlr_box *area = &layout->remaining;
	switch (layout->kind) {
	case LAYOUT_MASTER:
		if (index == 0) {
			if (left == 1) {
				return *area;
			}
			struct wlr_box master = split_box(area, true, layout->split);
			layout->stack = *area;
			return master;
		}
		area = &layout->stack;
		if (left > 1 && area->height > 1) {
			int gap = (size_t)area->height / left > INNER_GAP ? INNER_GAP : 0;
			int row = (int)(((size_t)area->height + gap) / left) - gap;
			row = row < 1 ? 1 : row;
			struct wlr_box first = *area;
			first.height = row;
			area->y += row + gap;
			area->height -= row + gap;
			return first;
		}
		return *area;
	case LAYOUT_DWINDLE:
		if (left > 1) {
			return split_box(area, area->width >= area->height, index == 0 ? layout->split : 50);
		}
		return *area;
	case LAYOUT_MONOCLE:
	case LAYOUT_COUNT:
		return *area;
	}
	return *area;
}
