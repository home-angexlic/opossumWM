/* SPDX-License-Identifier: MIT */
#include <stdbool.h>
#include "layout.h"

static struct wlr_box split_box(struct wlr_box *rest, bool horizontal, int ratio, int inner_gap) {
	struct wlr_box first = *rest;
	int size = horizontal ? rest->width : rest->height;
	if (size < 2) {
		return first;
	}
	int gap = size > inner_gap + 2 ? inner_gap : 0;
	int available = size - gap;
	int part = ratio > 0 ? (int)((long long)available * ratio / SPLIT_SCALE) : available / 2;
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

struct wlr_box layout_inset(struct wlr_box area, int outer_gap) {
	int x = area.width > 2 * outer_gap ? outer_gap : 0;
	int y = area.height > 2 * outer_gap ? outer_gap : 0;
	return (struct wlr_box){area.x + x, area.y + y, area.width - 2 * x, area.height - 2 * y};
}

void layout_begin(struct layout *layout, struct wlr_box area, enum layout_kind kind,
		size_t count, size_t master_count, int split, int inner_gap, int outer_gap) {
	*layout = (struct layout){
		.remaining = layout_inset(area, outer_gap),
		.kind = kind,
		.count = count,
		.master_count = master_count < count ? master_count : count,
		.split = split,
		.inner_gap = inner_gap, .inner_gap_y = inner_gap,
	};
	if (kind == LAYOUT_MASTER) {
		layout->stack = layout->remaining;
		if (layout->master_count > 0 && layout->master_count < count) {
			layout->remaining = split_box(&layout->stack, true, split, inner_gap);
		}
	}
}

static struct wlr_box take_row(struct wlr_box *column, size_t rows, int inner_gap) {
	struct wlr_box row = *column;
	if (rows > 1 && column->height > 1) {
		int gap = (size_t)column->height / rows > (size_t)inner_gap ? inner_gap : 0;
		int height = (int)(((size_t)column->height + gap) / rows) - gap;
		row.height = height > 0 ? height : 1;
		column->y += row.height + gap;
		column->height -= row.height + gap;
	}
	return row;
}

struct wlr_box layout_next(struct layout *layout) {
	size_t index = layout->index++;
	size_t left = layout->count - index;
	struct wlr_box *area = &layout->remaining;
	switch (layout->kind) {
	case LAYOUT_MASTER:
		if (index < layout->master_count) {
			return take_row(area, layout->master_count - index, layout->inner_gap_y);
		}
		return take_row(&layout->stack, left, layout->inner_gap_y);
	case LAYOUT_DWINDLE:
		if (left > 1) {
			return split_box(area, area->width >= area->height, index == 0 ? layout->split : SPLIT_HALF,
				(area->width >= area->height) ? layout->inner_gap : layout->inner_gap_y);
		}
		return *area;
	case LAYOUT_MONOCLE:
	case LAYOUT_COUNT:
		return *area;
	}
	return *area;
}
