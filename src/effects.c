/* SPDX-License-Identifier: MIT */
#include <math.h>
#include <drm_fourcc.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/render/drm_syncobj.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_linux_drm_syncobj_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/util/log.h>
#include <wlr/util/transform.h>
#ifdef OPOSSUMWM_SCENEFX
#include <scenefx/render/fx_renderer/fx_renderer.h>
#endif
#include "scene.h"
#include "server.h"

enum {
	SHADOW_TEXTURE_SIZE = 14,
	BORDER_RAMP_SIZE = 256,
	MAX_GHOSTS = 12,
	MAX_GHOST_BUFFERS = 32,
	/* Leave room for one 4K window without retaining a second full-size frame. */
	MAX_GHOST_PIXELS = 9 * 1024 * 1024,
};

struct ghost {
	struct wl_list link;
	struct wlr_scene_tree *tree;
	struct wlr_output *output;
	struct animation motion;
	int x, y, dx, dy;
	double target_scale;
	bool fade, workspace, incoming, desktop;
	struct wlr_box bounds;
	size_t count, pixels;
};

struct ghost_part {
	struct wlr_scene_buffer *buffer;
	float opacity;
	int x, y, width, height;
	struct wlr_fbox source;
	enum wl_output_transform transform;
	struct wl_listener destroy;
};

static bool ignore_input(struct wlr_scene_buffer *buffer, double *sx, double *sy) {
	(void)buffer;
	(void)sx;
	(void)sy;
	return false;
}

struct effect_options effects_default_options(void) {
	struct effect_options options = {
		.decorations = true,
		.shadows = true,
		.background_enabled = true,
		.border_size = 2,
		.gradient_cycle_ms = 3000,
		.gradient_pulse = 0.12f,
		.rounding = 10,
		.shadow_size = 14, .shadow_only_floating = true,
		.shadow_softness = 1,
		.active_opacity = 1,
		.inactive_opacity = 1,
		.active_border = {0.50f, 0.68f, 0.97f, 1},
		.inactive_border = {0.24f, 0.30f, 0.43f, 1},
		.active_border_end = {0.80f, 0.53f, 0.97f, 1},
		.inactive_border_end = {0.37f, 0.28f, 0.47f, 1},
		.background = {0.055f, 0.074f, 0.105f, 1},
		.shadow_color = {0, 0, 0, 0.5f},
		.blur_radius = 6,
		.blur_passes = 2,
		.blur_strength = 0.85f,
		.blur_brightness = 1,
		.blur_saturation = 1,
	};
	for (size_t i = 0; i < ANIM_EVENT_COUNT; ++i) {
		options.animations[i] = (struct animation_settings){
			.duration_ms = i == ANIM_FOCUS ? 90 : 180,
			.curve = CURVE_EASE_OUT,
			.style = STYLE_SLIDE,
			.stiffness = 100,
			.damping = 6, .initial_opacity = 0.18,
		};
	}
	options.animations[ANIM_OPEN].style = STYLE_ZOOM;
	options.animations[ANIM_OPEN].duration_ms = 200;
	options.animations[ANIM_CLOSE] = options.animations[ANIM_OPEN];
	options.animations[ANIM_CLOSE].style = STYLE_ZOOM;
	options.animations[ANIM_CLOSE].duration_ms = 160;
	options.animations[ANIM_CLOSE].curve = CURVE_EASE_IN;
	options.animations[ANIM_MOVE].duration_ms = 140;
	options.animations[ANIM_RESIZE].duration_ms = 140;
	options.animations[ANIM_WORKSPACE].duration_ms = 320;
	options.animations[ANIM_WORKSPACE].style = STYLE_WORKSPACE_PUSH;
	options.animations[ANIM_WORKSPACE].initial_opacity = 0;
	options.animations[ANIM_WORKSPACE].curve = CURVE_EASE_IN_OUT;
	options.animations[ANIM_SCRATCHPAD].style = STYLE_ZOOM;
	options.animations[ANIM_SCRATCHPAD].duration_ms = 230;
	options.animations[ANIM_LAUNCHER_OPEN].duration_ms = 240;
	options.animations[ANIM_LAUNCHER_CLOSE].duration_ms = 190;
	return options;
}

const struct animation_settings *effects_animation(const struct effect_options *effects,
		enum animation_event event) {
	if (event == ANIM_LAUNCHER_OPEN && !effects->launcher_open_custom) {
		event = ANIM_OPEN;
	} else if (event == ANIM_LAUNCHER_CLOSE && !effects->launcher_close_custom) {
		event = ANIM_CLOSE;
	}
	if (event == ANIM_DIALOG_OPEN && !effects->dialog_open_custom) {
		event = ANIM_OPEN;
	} else if (event == ANIM_DIALOG_CLOSE && !effects->dialog_close_custom) {
		event = ANIM_CLOSE;
	}
	return &effects->animations[event];
}

struct wlr_renderer *effects_create_renderer(struct wlr_backend *backend) {
#ifdef OPOSSUMWM_SCENEFX
	struct wlr_renderer *renderer = fx_renderer_create(backend);
	if (renderer == NULL) {
		wlr_log(WLR_ERROR, "SceneFX needs a DRM render device with GLES support. Use opossumwm for the standard renderer.");
	}
	return renderer;
#else
	return wlr_renderer_autocreate(backend);
#endif
}

struct effect_texture {
	struct wlr_buffer base;
	uint32_t pixels[];
};

static void texture_destroy(struct wlr_buffer *buffer) {
	struct effect_texture *texture = wl_container_of(buffer, texture, base);
	free(texture);
}

static bool texture_read(struct wlr_buffer *buffer, uint32_t flags,
		void **data, uint32_t *format, size_t *stride) {
	struct effect_texture *texture = wl_container_of(buffer, texture, base);
	if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE) {
		return false;
	}
	*data = texture->pixels;
	*format = DRM_FORMAT_ARGB8888;
	*stride = (size_t)buffer->width * sizeof(uint32_t);
	return true;
}

static void texture_end(struct wlr_buffer *buffer) {
	(void)buffer;
}

static const struct wlr_buffer_impl texture_impl = {
	.destroy = texture_destroy,
	.begin_data_ptr_access = texture_read,
	.end_data_ptr_access = texture_end,
};

static struct effect_texture *texture_create(int width, int height) {
	struct effect_texture *texture = malloc(sizeof(*texture) +
		(size_t)width * height * sizeof(*texture->pixels));
	if (texture != NULL) {
		wlr_buffer_init(&texture->base, &texture_impl, width, height);
	}
	return texture;
}

#ifndef OPOSSUMWM_SCENEFX
/* Clockwise from the upper left. Edges stretch along their uniform axis. */
static const int shadow_sides[8][2] = {
	{-1, -1}, {0, -1}, {1, -1}, {1, 0},
	{1, 1}, {0, 1}, {-1, 1}, {-1, 0},
};

static struct wlr_buffer *shadow_texture_create(int side_x, int side_y,
		const struct effect_options *options) {
	int width = side_x == 0 ? 1 : SHADOW_TEXTURE_SIZE;
	int height = side_y == 0 ? 1 : SHADOW_TEXTURE_SIZE;
	struct effect_texture *texture = texture_create(width, height);
	if (texture == NULL) {
		return NULL;
	}
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			double dx = side_x < 0 ? width - x - 0.5 : side_x > 0 ? x + 0.5 : 0;
			double dy = side_y < 0 ? height - y - 0.5 : side_y > 0 ? y + 0.5 : 0;
			double weight = fmax(0, 1 - hypot(dx, dy) / SHADOW_TEXTURE_SIZE);
			double alpha = 255 * pow(weight, 2 / options->shadow_softness);
			uint32_t pixel = (uint32_t)lround(alpha) << 24;
			for (int i = 0; i < 3; ++i) {
				pixel |= (uint32_t)lround(alpha * options->shadow_color[i]) << (16 - 8 * i);
			}
			texture->pixels[y * width + x] = pixel;
		}
	}
	return &texture->base;
}
#endif

static struct wlr_buffer *gradient_create(const struct effect_options *options, double focus, double phase) {
	bool vertical = options->border_gradient == GRADIENT_VERTICAL;
	struct effect_texture *texture = texture_create(vertical ? 1 : BORDER_RAMP_SIZE,
		vertical ? BORDER_RAMP_SIZE : 1);
	if (texture == NULL) {
		return NULL;
	}
	for (int i = 0; i < BORDER_RAMP_SIZE; ++i) {
		double along = (double)i / (BORDER_RAMP_SIZE - 1);
		float active[4];
		if (phase >= 0) {
			int count = options->active_border_colors_count >= 2 ? options->active_border_colors_count : 2;
			double position = fmod((along + phase) * count, count);
			int segment = (int)position;
			for (int channel = 0; channel < 4; ++channel) {
				float first = options->active_border_colors_count >= 2 ?
					options->active_border_colors[segment][channel] :
					(segment == 0 ? options->active_border[channel] : options->active_border_end[channel]);
				int next = (segment + 1) % count;
				float second = options->active_border_colors_count >= 2 ?
					options->active_border_colors[next][channel] :
					(next == 0 ? options->active_border[channel] : options->active_border_end[channel]);
				active[channel] = opacity_mix(first, second, position - segment);
			}
			float brightness = 1 + options->gradient_pulse * sin(phase * 6.283185307179586);
			for (int channel = 0; channel < 3; ++channel)
				active[channel] = fminf(1, fmaxf(0, active[channel] * brightness));
		} else if (options->active_border_colors_count >= 2) {
			double position = along * (options->active_border_colors_count - 1);
			int segment = fmin((int)position, options->active_border_colors_count - 2);
			for (int channel = 0; channel < 4; ++channel)
				active[channel] = opacity_mix(options->active_border_colors[segment][channel],
					options->active_border_colors[segment + 1][channel], position - segment);
		} else {
			for (int channel = 0; channel < 4; ++channel)
				active[channel] = opacity_mix(options->active_border[channel], options->active_border_end[channel], along);
		}
		float alpha = opacity_mix(opacity_mix(options->inactive_border[3], options->inactive_border_end[3], along), active[3], focus);
		uint32_t pixel = (uint32_t)lround(alpha * 255) << 24;
		for (size_t channel = 0; channel < 3; ++channel) {
			float inactive = opacity_mix(options->inactive_border[channel], options->inactive_border_end[channel], along);
			pixel |= (uint32_t)lround(opacity_mix(inactive, active[channel], focus) * alpha * 255) << (16 - 8 * channel);
		}
		texture->pixels[i] = pixel;
	}
	return &texture->base;
}

/* Update one 256-pixel texture for the focused border; never repaint idle windows. */
static int animate_gradient(void *data) {
	struct server *server = data;
	const struct effect_options *options = &server->config.effects;
	if (!options->gradient_animate || options->border_gradient == GRADIENT_NONE ||
		!options->decorations || options->border_size == 0 ||
		server->focused_view == NULL || server->locked) {
		return 0;
	}
	if (!view_gradient_visible(server)) {
		wl_event_source_timer_update(server->gradient_timer, 250);
		return 0;
	}
	uint64_t now = animation_now();
	double phase = (double)(now % (uint64_t)options->gradient_cycle_ms) / options->gradient_cycle_ms;
	struct wlr_buffer *ramp = gradient_create(options, 1, phase);
	if (ramp != NULL) {
		view_animate_gradient(server, ramp);
		if (server->animated_border_gradient != NULL) {
			wlr_buffer_drop(server->animated_border_gradient);
		}
		server->animated_border_gradient = ramp;
	}
	/* A timer caps animation below fast monitor refresh rates. */
	wl_event_source_timer_update(server->gradient_timer, 33);
	return 0;
}

void effects_gradient_wake(struct server *server) {
	if (server->gradient_timer != NULL && server->config.effects.gradient_animate &&
		server->config.effects.border_gradient != GRADIENT_NONE && server->focused_view != NULL) {
		wl_event_source_timer_update(server->gradient_timer, 1);
	}
}

static void drop_gradients(struct wlr_buffer *ramps[BORDER_GRADIENT_STEPS]) {
	for (size_t i = 0; i < BORDER_GRADIENT_STEPS; ++i) {
		if (ramps[i] != NULL) {
			wlr_buffer_drop(ramps[i]);
		}
	}
}

static bool effects_use_clip(const struct effect_options *options) {
	if (options->decorations || options->shadows || options->blur) {
		return true;
	}
	for (size_t i = 0; i < ANIM_EVENT_COUNT; ++i) {
		if (effects_animation(options, i)->duration_ms != 0) {
			return true;
		}
	}
	return false;
}

static bool configure_renderer_effects(struct server *server, const struct effect_options *options) {
#ifdef OPOSSUMWM_SCENEFX
	if (options->blur) {
		wlr_scene_set_blur_data(server->scene, options->blur_passes, options->blur_radius,
			options->blur_noise, options->blur_brightness, 1, options->blur_saturation);
	}
#else
	if (!options->shadows) {
		for (size_t i = 0; i < 8; ++i) {
			if (server->shadow_textures[i] != NULL) {
				wlr_buffer_drop(server->shadow_textures[i]);
				server->shadow_textures[i] = NULL;
			}
		}
		return true;
	}
	if (server->shadow_textures[0] != NULL &&
			memcmp(server->shadow_rgb, options->shadow_color, sizeof(server->shadow_rgb)) == 0 &&
			server->shadow_softness == options->shadow_softness) {
		return true;
	}
	struct wlr_buffer *textures[8];
	for (size_t i = 0; i < 8; ++i) {
		textures[i] = shadow_texture_create(shadow_sides[i][0], shadow_sides[i][1], options);
		if (textures[i] == NULL) {
			for (size_t j = 0; j < i; ++j) {
				wlr_buffer_drop(textures[j]);
			}
			wlr_log(WLR_ERROR, "Could not allocate the shadow textures");
			return false;
		}
	}
	for (size_t i = 0; i < 8; ++i) {
		if (server->shadow_textures[i] != NULL) {
			wlr_buffer_drop(server->shadow_textures[i]);
		}
		server->shadow_textures[i] = textures[i];
	}
	memcpy(server->shadow_rgb, options->shadow_color, sizeof(server->shadow_rgb));
	server->shadow_softness = options->shadow_softness;
#endif
	return true;
}

bool effects_configure(struct server *server, const struct effect_options *options) {
	bool gradient = options->decorations && options->border_size > 0 && options->border_gradient != GRADIENT_NONE;
	const struct effect_options *old = &server->config.effects;
	bool cached = server->border_gradients[0] != NULL;
	bool update = cached != gradient || (gradient && (old->border_gradient != options->border_gradient ||
		memcmp(old->active_border, options->active_border, sizeof(old->active_border)) != 0 ||
		memcmp(old->inactive_border, options->inactive_border, sizeof(old->inactive_border)) != 0 ||
		memcmp(old->active_border_end, options->active_border_end, sizeof(old->active_border_end)) != 0 ||
		memcmp(old->inactive_border_end, options->inactive_border_end, sizeof(old->inactive_border_end)) != 0));
	if (gradient && (old->active_border_colors_count != options->active_border_colors_count ||
			memcmp(old->active_border_colors, options->active_border_colors, sizeof(old->active_border_colors)) != 0))
		update = true;
	struct wlr_buffer *ramps[BORDER_GRADIENT_STEPS] = {0};
	if (update && gradient) {
		for (size_t i = 0; i < BORDER_GRADIENT_STEPS; ++i) {
			ramps[i] = gradient_create(options, (double)i / (BORDER_GRADIENT_STEPS - 1), -1);
			if (ramps[i] == NULL) {
				wlr_log(WLR_ERROR, "Could not allocate the border gradients");
				drop_gradients(ramps);
				return false;
			}
		}
	}
	if (!configure_renderer_effects(server, options)) {
		drop_gradients(ramps);
		return false;
	}
	if (update) {
		drop_gradients(server->border_gradients);
		memcpy(server->border_gradients, ramps, sizeof(ramps));
	}
	return true;
}

bool effects_init(struct server *server) {
	wl_list_init(&server->ghosts);
	server->view_layer = wlr_scene_tree_create(server->desktop_layer);
	if (server->view_layer == NULL) {
		wlr_log(WLR_ERROR, "Could not create the window scene layer");
		return false;
	}
	server->dialog_layer = wlr_scene_tree_create(server->desktop_layer);
	server->ghost_layer = wlr_scene_tree_create(server->desktop_layer);
	if (server->dialog_layer == NULL || server->ghost_layer == NULL) {
		wlr_log(WLR_ERROR, "Could not create the animation scene layer");
		return false;
	}
	server->gradient_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display), animate_gradient, server);
	if (server->gradient_timer == NULL) {
		return false;
	}
	return effects_configure(server, &server->config.effects);
}

void effects_finish(struct server *server) {
	if (server->gradient_timer != NULL) {
		wl_event_source_remove(server->gradient_timer);
		server->gradient_timer = NULL;
	}
	if (server->animated_border_gradient != NULL) {
		wlr_buffer_drop(server->animated_border_gradient);
		server->animated_border_gradient = NULL;
	}
	effects_clear_snapshots(server, NULL);
	drop_gradients(server->border_gradients);
#ifndef OPOSSUMWM_SCENEFX
	for (size_t i = 0; i < 8; i++) {
		if (server->shadow_textures[i] != NULL) {
			wlr_buffer_drop(server->shadow_textures[i]);
		}
	}
#endif
}

#ifndef OPOSSUMWM_SCENEFX
static void create_shadow(struct window_style *style, struct wlr_scene_tree *tree) {
	style->shadow = wlr_scene_tree_create(tree);
	if (style->shadow == NULL) {
		return;
	}
	wlr_scene_node_lower_to_bottom(&style->shadow->node);
	for (size_t i = 0; i < 8; i++) {
		style->shadow_parts[i] = wlr_scene_buffer_create(style->shadow, NULL);
		if (style->shadow_parts[i] == NULL) {
			wlr_scene_node_destroy(&style->shadow->node);
			style->shadow = NULL;
			return;
		}
		style->shadow_parts[i]->point_accepts_input = ignore_input;
	}
}
#endif

#ifdef OPOSSUMWM_SCENEFX
static int corner_radius(const struct effect_options *options, struct wlr_box size, bool framed) {
	if (!options->decorations || !framed) {
		return 0;
	}
	int half = (size.width < size.height ? size.width : size.height) / 2;
	return half < options->rounding ? half : options->rounding;
}
#endif

static struct wlr_box surface_geometry(struct wlr_scene_surface *scene_surface) {
	struct wlr_surface *surface = scene_surface->surface;
	/* The pinned wlroots and SceneFX versions keep the effective crop here. */
	struct wlr_box clip = scene_surface->WLR_PRIVATE.clip;
	if (wlr_box_empty(&clip)) {
		return (struct wlr_box){0, 0, surface->current.width, surface->current.height};
	}
	clip.width = clip.width < surface->current.width - clip.x ? clip.width : surface->current.width - clip.x;
	clip.height = clip.height < surface->current.height - clip.y ? clip.height : surface->current.height - clip.y;
	return clip;
}

static int scaled_size(int size, double scale) {
	int pixels = (int)lround(size * scale);
	return pixels > 0 ? pixels : 1;
}

static void surface_local_coords(struct wlr_scene_buffer *buffer, struct wlr_box geometry,
		double *sx, double *sy) {
	*sx = *sx * geometry.width / buffer->dst_width + geometry.x;
	*sy = *sy * geometry.height / buffer->dst_height + geometry.y;
}

static bool scaled_surface_accepts_input(struct wlr_scene_buffer *buffer, double *sx, double *sy) {
	if (buffer->dst_width <= 0 || buffer->dst_height <= 0) {
		return false;
	}
	struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
	surface_local_coords(buffer, surface_geometry(scene_surface), sx, sy);
	return wlr_surface_point_accepts_input(scene_surface->surface, *sx, *sy);
}

struct surface_pick {
	struct wlr_surface *surface;
	double x, y, sx, sy;
	bool found;
};

static void find_surface_coords(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
	struct surface_pick *pick = data;
	struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
	if (scene_surface == NULL || scene_surface->surface != pick->surface ||
			buffer->dst_width <= 0 || buffer->dst_height <= 0) {
		return;
	}
	pick->sx = pick->x - x;
	pick->sy = pick->y - y;
	surface_local_coords(buffer, surface_geometry(scene_surface), &pick->sx, &pick->sy);
	pick->found = true;
}

bool effects_surface_coords(struct wlr_scene_tree *content, struct wlr_surface *surface,
		double x, double y, double *sx, double *sy) {
	int tx, ty;
	if (!wlr_scene_node_coords(&content->node, &tx, &ty)) {
		return false;
	}
	struct surface_pick pick = {.surface = surface, .x = x - tx + content->node.x,
		.y = y - ty + content->node.y};
	wlr_scene_node_for_each_buffer(&content->node, find_surface_coords, &pick);
	if (!pick.found) {
		return false;
	}
	*sx = pick.sx;
	*sy = pick.sy;
	return true;
}

static void scale_surface(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
	struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
	if (scene_surface == NULL) {
		return;
	}
	struct wlr_box geometry = surface_geometry(scene_surface);
	if (wlr_box_empty(&geometry)) {
		return;
	}
	double scale = *(double *)data;
	/* Keep surface trees in client coordinates. Only their scene buffers move. */
	int parent_x = x - buffer->node.x, parent_y = y - buffer->node.y;
	int left = (int)lround((parent_x + geometry.x) * scale);
	int top = (int)lround((parent_y + geometry.y) * scale);
	wlr_scene_node_set_position(&buffer->node, left - parent_x, top - parent_y);
	wlr_scene_buffer_set_dest_size(buffer, scaled_size(geometry.width, scale), scaled_size(geometry.height, scale));
	buffer->point_accepts_input = scaled_surface_accepts_input;

	/* The scene's opaque region is in destination pixels. Restore it at rest. */
	pixman_region32_t opaque;
	pixman_region32_init(&opaque);
	if (scale == 1) {
		pixman_region32_copy(&opaque, &scene_surface->surface->opaque_region);
		pixman_region32_translate(&opaque, -geometry.x, -geometry.y);
		pixman_region32_intersect_rect(&opaque, &opaque, 0, 0, geometry.width, geometry.height);
	}
	wlr_scene_buffer_set_opaque_region(buffer, &opaque);
	pixman_region32_fini(&opaque);
}

static void update_gradient(struct window_style *style, struct wlr_scene_tree *content,
		struct wlr_buffer *ramp, const struct wlr_box edges[4], float opacity) {
	for (size_t i = 0; i < 4; ++i) {
		struct wlr_scene_buffer *part = style->gradient_parts[i];
		if (ramp == NULL) {
			if (part != NULL) {
				wlr_scene_node_destroy(&part->node);
				style->gradient_parts[i] = NULL;
			}
			continue;
		}
		if (part == NULL) {
			part = wlr_scene_buffer_create(content->node.parent, ramp);
			if (part == NULL) {
				continue;
			}
			style->gradient_parts[i] = part;
			part->point_accepts_input = ignore_input;
			wlr_scene_node_place_below(&part->node, &content->node);
		} else if (part->buffer != ramp) {
			wlr_scene_buffer_set_buffer(part, ramp);
		}
		/* The edges along the gradient use the whole ramp. The other two use its endpoints. */
		struct wlr_fbox source = {0, 0, ramp->width, ramp->height};
		if (ramp->width == 1 && i < 2) {
			source.y = i == 0 ? 0 : ramp->height - 1;
			source.height = 1;
		} else if (ramp->height == 1 && i >= 2) {
			source.x = i == 2 ? 0 : ramp->width - 1;
			source.width = 1;
		}
		wlr_scene_buffer_set_source_box(part, &source);
		wlr_scene_buffer_set_dest_size(part, edges[i].width, edges[i].height);
		wlr_scene_node_set_position(&part->node, edges[i].x, edges[i].y);
		wlr_scene_buffer_set_opacity(part, opacity);
	}
}

static void update_surface_buffers(const struct effect_options *options, struct wlr_scene_tree *content,
	struct wlr_box geometry, float life, float focus, float opacity, bool framed, bool floating,
	bool rescale, double scale);

void effects_window_update(struct server *server, struct window_style *style,
		struct wlr_scene_tree *content, struct wlr_box geometry, double scale, float life, float focus,
		float opacity, bool framed, bool floating, bool show_border, bool tiled) {
	const struct effect_options *options = &server->config.effects;
	struct wlr_box clip = geometry;
	if (!tiled && !effects_use_clip(options)) {
		clip = (struct wlr_box){0};
	}
	if (!wlr_box_equal(&style->clip, &clip)) {
		style->clip = clip;
		wlr_scene_subsurface_tree_set_clip(&content->node, &clip);
	}
	bool rescale = style->scaled || scale != 1;
	style->scaled = scale != 1;
	if (rescale && !wlr_box_empty(&geometry)) {
		geometry.width = scaled_size(geometry.width, scale);
		geometry.height = scaled_size(geometry.height, scale);
	}
	int width = geometry.width, height = geometry.height;
	if (width <= 0 || height <= 0) {
		return;
	}

	float color[4];
	color[3] = opacity_mix(options->inactive_border[3], options->active_border[3], focus) * life;
	for (size_t i = 0; i < 3; ++i) {
		color[i] = opacity_mix(options->inactive_border[i], options->active_border[i], focus) * color[3];
	}
	int border_size = options->decorations && show_border ? options->border_size : 0;
	struct wlr_scene_tree *tree = content->node.parent;
	bool gradient = border_size > 0 && options->border_gradient != GRADIENT_NONE;
	bool bordered = framed && border_size > 0 && !gradient && color[3] > 0;
	const struct wlr_box borders[4] = {
		{-border_size, -border_size, width + 2 * border_size, border_size},
		{-border_size, height, width + 2 * border_size, border_size},
		{-border_size, 0, border_size, height},
		{width, 0, border_size, height},
	};
	struct wlr_buffer *ramp = NULL;
	if (gradient && framed) {
		ramp = server->border_gradients[lroundf(focus * (BORDER_GRADIENT_STEPS - 1))];
	}
	update_gradient(style, content, ramp, borders, life);
	int shadow_size = options->shadow_size;
	bool shadowed = framed && (floating || !options->shadow_only_floating) && options->shadows && shadow_size > 0 && options->shadow_color[3] > 0;
#ifdef OPOSSUMWM_SCENEFX
	int radius = corner_radius(options, geometry, framed);
	if (bordered && style->border == NULL) {
		style->border = wlr_scene_rect_create(tree, 0, 0, color);
		if (style->border != NULL) {
			style->border->accepts_input = false;
			wlr_scene_node_place_below(&style->border->node, &content->node);
		}
	} else if ((border_size == 0 || gradient) && style->border != NULL) {
		wlr_scene_node_destroy(&style->border->node);
		style->border = NULL;
	}
	if (style->border != NULL) {
		wlr_scene_node_set_enabled(&style->border->node, bordered);
		if (bordered) {
			wlr_scene_rect_set_size(style->border, width + 2 * border_size, height + 2 * border_size);
			wlr_scene_node_set_position(&style->border->node, -border_size, -border_size);
			wlr_scene_rect_set_color(style->border, color);
			wlr_scene_rect_set_corner_radii(style->border, corner_radii_all(radius + border_size));
			wlr_scene_rect_set_clipped_region(style->border, (struct clipped_region){
				.area = {border_size, border_size, width, height},
				.corners = corner_radii_all(radius),
			});
		}
	}
	if (shadowed && style->shadow == NULL) {
		const float clear[4] = {0};
		style->shadow = wlr_scene_shadow_create(tree, 0, 0, 0, 0, clear);
		if (style->shadow != NULL) {
			wlr_scene_node_lower_to_bottom(&style->shadow->node);
		}
	} else if (!shadowed && style->shadow != NULL) {
		wlr_scene_node_destroy(&style->shadow->node);
		style->shadow = NULL;
	}
	if (style->shadow != NULL) {
		int spread = shadow_size + border_size;
		wlr_scene_node_set_position(&style->shadow->node, -spread + options->shadow_offset_x, -spread + options->shadow_offset_y);
		wlr_scene_shadow_set_size(style->shadow, width + spread * 2, height + spread * 2);
		wlr_scene_shadow_set_corner_radius(style->shadow, radius + border_size);
		wlr_scene_shadow_set_blur_sigma(style->shadow, shadow_size * options->shadow_softness);
		float alpha = options->shadow_color[3] * life;
		wlr_scene_shadow_set_color(style->shadow, (float[4]){
			options->shadow_color[0] * alpha, options->shadow_color[1] * alpha,
			options->shadow_color[2] * alpha, alpha});
		wlr_scene_shadow_set_clipped_region(style->shadow, (struct clipped_region){
			.area = {shadow_size - options->shadow_offset_x, shadow_size - options->shadow_offset_y, width + 2 * border_size, height + 2 * border_size},
			.corners = corner_radii_all(radius + border_size),
		});
	}
	bool blurred = framed && floating && options->blur && options->blur_strength > 0;
	if (blurred && style->blur == NULL) {
		style->blur = wlr_scene_blur_create(tree, 0, 0);
		if (style->blur != NULL) {
			struct wlr_scene_node *above = style->border != NULL ? &style->border->node : &content->node;
			wlr_scene_node_place_below(&style->blur->node, above);
		}
	} else if (!blurred && style->blur != NULL) {
		wlr_scene_node_destroy(&style->blur->node);
		style->blur = NULL;
	}
	if (style->blur != NULL) {
		wlr_scene_blur_set_size(style->blur, width, height);
		wlr_scene_blur_set_corner_radii(style->blur, corner_radii_all(radius));
		wlr_scene_blur_set_alpha(style->blur, life);
		wlr_scene_blur_set_strength(style->blur, options->blur_strength * life);
	}
#else
	for (size_t i = 0; i < 4; i++) {
		struct wlr_scene_rect *border = style->borders[i];
		if (bordered && border == NULL) {
			border = wlr_scene_rect_create(tree, 0, 0, color);
			style->borders[i] = border;
			if (border != NULL) {
				wlr_scene_node_place_below(&border->node, &content->node);
			}
		} else if ((border_size == 0 || gradient) && border != NULL) {
			wlr_scene_node_destroy(&border->node);
			style->borders[i] = NULL;
			continue;
		}
		if (border == NULL) {
			continue;
		}
		wlr_scene_node_set_enabled(&border->node, bordered);
		if (bordered) {
			wlr_scene_rect_set_size(border, borders[i].width, borders[i].height);
			wlr_scene_node_set_position(&border->node, borders[i].x, borders[i].y);
			wlr_scene_rect_set_color(border, color);
		}
	}
	if (shadowed && style->shadow == NULL) {
		create_shadow(style, tree);
	} else if (!shadowed && style->shadow != NULL) {
		wlr_scene_node_destroy(&style->shadow->node);
		style->shadow = NULL;
	}
	if (style->shadow != NULL) {
		width += 2 * border_size;
		height += 2 * border_size;
		for (size_t i = 0; i < 8; i++) {
			struct wlr_scene_buffer *part = style->shadow_parts[i];
			int side_x = shadow_sides[i][0], side_y = shadow_sides[i][1];
			int x = side_x < 0 ? -shadow_size : side_x > 0 ? width : 0;
			int y = side_y < 0 ? -shadow_size : side_y > 0 ? height : 0;
			if (part->buffer != server->shadow_textures[i]) {
				wlr_scene_buffer_set_buffer(part, server->shadow_textures[i]);
			}
			wlr_scene_node_set_position(&part->node, x - border_size + options->shadow_offset_x, y - border_size + options->shadow_offset_y);
			wlr_scene_buffer_set_dest_size(part, side_x == 0 ? width : shadow_size,
				side_y == 0 ? height : shadow_size);
			wlr_scene_buffer_set_opacity(part, options->shadow_color[3] * life);
		}
	}
#endif
	update_surface_buffers(options, content, geometry, life, focus, opacity, framed, floating, rescale, scale);
}

struct surface_style {
	float opacity;
	bool rescale;
	double scale;
	int root_x, root_y;
#ifdef OPOSSUMWM_SCENEFX
	int radius;
	int width, height;
#endif
};

static void style_buffer(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
	struct surface_style *style = data;
	x -= style->root_x;
	y -= style->root_y;
	if (style->rescale) {
		int old_x = buffer->node.x, old_y = buffer->node.y;
		scale_surface(buffer, x, y, &style->scale);
		x += buffer->node.x - old_x;
		y += buffer->node.y - old_y;
	}
	wlr_scene_buffer_set_opacity(buffer, style->opacity);
#ifdef OPOSSUMWM_SCENEFX
	bool left = x == 0, top = y == 0;
	bool right = x + buffer->dst_width == style->width;
	bool bottom = y + buffer->dst_height == style->height;
	int radius = style->radius;
	wlr_scene_buffer_set_corner_radii(buffer, corner_radii_new(
		top && left ? radius : 0, top && right ? radius : 0,
		bottom && right ? radius : 0, bottom && left ? radius : 0));
#else
	(void)x;
	(void)y;
#endif
}

static void update_surface_buffers(const struct effect_options *options, struct wlr_scene_tree *content,
		struct wlr_box geometry, float life, float focus, float opacity, bool framed, bool floating,
		bool rescale, double scale) {
	if (framed) {
		opacity *= opacity_mix(options->inactive_opacity, options->active_opacity, focus);
	}
#ifdef OPOSSUMWM_SCENEFX
	if (options->blur && options->blur_strength > 0 && framed && floating) {
		opacity *= 0.88f;
	}
	struct surface_style style = {
		.opacity = opacity * life, .rescale = rescale, .scale = scale,
		.root_x = content->node.x, .root_y = content->node.y,
		.radius = corner_radius(options, geometry, framed),
		.width = geometry.width,
		.height = geometry.height,
	};
#else
	(void)geometry;
	(void)floating;
	struct surface_style style = {
		.opacity = opacity * life, .rescale = rescale, .scale = scale,
		.root_x = content->node.x, .root_y = content->node.y,
	};
#endif
	wlr_scene_node_for_each_buffer(&content->node, style_buffer, &style);
}

void effects_window_buffers(const struct effect_options *options, struct wlr_scene_tree *content,
		struct wlr_box geometry, float life, float focus, float opacity, bool framed, bool floating) {
	update_surface_buffers(options, content, geometry, life, focus, opacity, framed, floating, false, 1);
}

static void ghost_part_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct ghost_part *part = wl_container_of(listener, part, destroy);
	wl_list_remove(&part->destroy.link);
	free(part);
}

struct snapshot {
	struct ghost *ghost;
	size_t remaining_pixels;
	bool failed;
};

static void snapshot_buffer(struct wlr_scene_buffer *source, int x, int y, void *data) {
	struct snapshot *snapshot = data;
	struct ghost *ghost = snapshot->ghost;
	if (snapshot->failed || source->opacity == 0) {
		return;
	}
	struct wlr_buffer *buffer = source->buffer;
	struct effect_texture *copy = NULL;
	struct wlr_scene_surface *surface = wlr_scene_surface_try_from_buffer(source);
	bool needs_copy = false;
	if (surface != NULL) {
		const struct wlr_linux_drm_syncobj_surface_v1_state *sync =
			wlr_linux_drm_syncobj_v1_get_surface_state(surface->surface);
		if (sync != NULL && sync->acquire_timeline != NULL) {
			bool ready = false;
			if (!wlr_drm_syncobj_timeline_check(sync->acquire_timeline, sync->acquire_point, 0, &ready) || !ready) {
				snapshot->failed = true;
				return;
			}
			/* Copy completed GPU frames before the client's release fence can be reused. */
			needs_copy = true;
		}
	}
	if (buffer == NULL && surface != NULL && surface->surface->buffer != NULL) {
		buffer = &surface->surface->buffer->base;
	}
	if (buffer == NULL || needs_copy) {
		struct wlr_texture *texture = source->WLR_PRIVATE.texture;
		if (texture == NULL && surface != NULL) {
			texture = wlr_surface_get_texture(surface->surface);
		}
		if (texture == NULL || texture->width == 0 || texture->height == 0 ||
				texture->width > 16384 || texture->height > 16384 ||
				(size_t)texture->width * texture->height > snapshot->remaining_pixels ||
				ghost->count == MAX_GHOST_BUFFERS) {
			snapshot->failed = true;
			return;
		}
		copy = texture_create(texture->width, texture->height);
		if (copy == NULL) {
			snapshot->failed = true;
			return;
		}
		if (!wlr_texture_read_pixels(texture, &(struct wlr_texture_read_pixels_options){
				.data = copy->pixels, .format = DRM_FORMAT_ARGB8888,
				.stride = texture->width * 4,
			})) {
			wlr_buffer_drop(&copy->base);
			snapshot->failed = true;
			return;
		}
		buffer = &copy->base;
	}
	size_t pixels = (size_t)buffer->width * buffer->height;
	if (ghost->count == MAX_GHOST_BUFFERS || pixels > snapshot->remaining_pixels) {
		if (copy != NULL) {
			wlr_buffer_drop(&copy->base);
		}
		snapshot->failed = true;
		return;
	}
	struct ghost_part *part = calloc(1, sizeof(*part));
	if (part == NULL) {
		if (copy != NULL) {
			wlr_buffer_drop(&copy->base);
		}
		snapshot->failed = true;
		return;
	}
	part->buffer = wlr_scene_buffer_create(ghost->tree, buffer);
	if (copy != NULL) {
		wlr_buffer_drop(&copy->base);
	}
	if (part->buffer == NULL) {
		free(part);
		snapshot->failed = true;
		return;
	}
	part->opacity = source->opacity;
	part->x = x;
	part->y = y;
	part->source = source->src_box;
	if (wlr_fbox_empty(&part->source)) part->source = (struct wlr_fbox){0, 0, buffer->width, buffer->height};
	part->transform = source->transform;
	part->width = source->dst_width;
	part->height = source->dst_height;
	part->buffer->node.data = part;
	part->buffer->point_accepts_input = ignore_input;
	listen_for(&part->buffer->node.events.destroy, &part->destroy, ghost_part_destroy);
	wlr_scene_node_set_position(&part->buffer->node, x, y);
	wlr_scene_buffer_set_source_box(part->buffer, &source->src_box);
	wlr_scene_buffer_set_dest_size(part->buffer, source->dst_width, source->dst_height);
	wlr_scene_buffer_set_transform(part->buffer, source->transform);
	wlr_scene_buffer_set_opacity(part->buffer, part->opacity);
	wlr_scene_buffer_set_transfer_function(part->buffer, source->transfer_function);
	wlr_scene_buffer_set_primaries(part->buffer, source->primaries);
	wlr_scene_buffer_set_color_encoding(part->buffer, source->color_encoding);
	wlr_scene_buffer_set_color_range(part->buffer, source->color_range);
#ifdef OPOSSUMWM_SCENEFX
	wlr_scene_buffer_set_corner_radii(part->buffer, source->corners);
#endif
	ghost->count++;
	ghost->pixels += pixels;
	snapshot->remaining_pixels -= pixels;
}

static void snapshot_tree(struct wlr_scene_node *node, int x, int y, struct snapshot *snapshot) {
	if (!node->enabled || snapshot->failed) return;
	x += node->x; y += node->y;
	if (node->type == WLR_SCENE_NODE_TREE) {
		struct wlr_scene_tree *tree = wlr_scene_tree_from_node(node);
		struct wlr_scene_node *child;
		wl_list_for_each(child, &tree->children, link) snapshot_tree(child, x, y, snapshot);
	} else if (node->type == WLR_SCENE_NODE_BUFFER) {
		snapshot_buffer(wlr_scene_buffer_from_node(node), x, y, snapshot);
	} else if (node->type == WLR_SCENE_NODE_RECT) {
		struct wlr_scene_rect *rect = wlr_scene_rect_from_node(node);
		if (rect->width <= 0 || rect->height <= 0 || rect->color[3] == 0) return;
		struct ghost *ghost = snapshot->ghost;
		if (ghost->count >= MAX_GHOST_BUFFERS || snapshot->remaining_pixels == 0) { snapshot->failed = true; return; }
		struct effect_texture *texture = texture_create(1, 1);
		struct ghost_part *part = calloc(1, sizeof(*part));
		if (texture == NULL || part == NULL) {
			if (texture) wlr_buffer_drop(&texture->base);
			free(part); snapshot->failed = true; return;
		}
		uint32_t color = (uint32_t)lround(rect->color[3] * 255) << 24;
		for (int i = 0; i < 3; ++i) color |= (uint32_t)lround(rect->color[i] * rect->color[3] * 255) << (16 - 8 * i);
		texture->pixels[0] = color;
		part->buffer = wlr_scene_buffer_create(ghost->tree, &texture->base);
		wlr_buffer_drop(&texture->base);
		if (part->buffer == NULL) { free(part); snapshot->failed = true; return; }
		part->x = x; part->y = y; part->width = rect->width; part->height = rect->height;
		part->source = (struct wlr_fbox){0, 0, 1, 1}; part->opacity = 1;
		part->buffer->node.data = part;
		part->buffer->point_accepts_input = ignore_input;
		listen_for(&part->buffer->node.events.destroy, &part->destroy, ghost_part_destroy);
		wlr_scene_node_set_position(&part->buffer->node, x, y);
		wlr_scene_buffer_set_dest_size(part->buffer, rect->width, rect->height);
		ghost->count++; ghost->pixels++; snapshot->remaining_pixels--;
	}
}

void effects_schedule(struct wlr_output *output) {
	if (output != NULL && output->enabled) {
		wlr_output_schedule_frame(output);
	}
}

static void destroy_ghost(struct server *server, struct ghost *ghost);

static void expire_ghosts(struct server *server, uint64_t now) {
	struct ghost *ghost, *next;
	wl_list_for_each_safe(ghost, next, &server->ghosts, link) {
		if (now >= ghost->motion.started && now - ghost->motion.started >= ghost->motion.duration) {
			destroy_ghost(server, ghost);
		}
	}
}

bool effects_snapshot(struct server *server, struct wlr_output *output,
		struct wlr_scene_tree *content, struct appearance from, int dx, int dy,
		enum animation_event event, struct wlr_scene_tree *parent,
		const struct animation_settings *override) {
	const struct animation_settings *settings = override != NULL ? override : effects_animation(&server->config.effects, event);
	uint64_t now = animation_now();
	if (settings->duration_ms == 0 || server->ghost_layer == NULL || now == 0 || server->stopping || output == NULL ||
			!output->enabled || from.opacity == 0) {
		return false;
	}
	expire_ghosts(server, now);
	if (server->ghost_count >= MAX_GHOSTS) {
		return false;
	}
	struct ghost *ghost = calloc(1, sizeof(*ghost));
	if (ghost == NULL) {
		return false;
	}
	ghost->tree = wlr_scene_tree_create(parent != NULL ? parent : server->ghost_layer);
	if (ghost->tree == NULL) {
		free(ghost);
		return false;
	}
	ghost->output = output;
	ghost->workspace = event == ANIM_WORKSPACE;
	ghost->x = from.box.x;
	ghost->y = from.box.y;
	ghost->dx = dx;
	ghost->dy = dy;
	ghost->target_scale = 1;
	ghost->fade = animation_fades(settings->style);
	double scale = settings->zoom_ratio > 0 && animation_window_scale(settings->style) != 1 ? settings->zoom_ratio : animation_window_scale(settings->style);
	if (event == ANIM_WORKSPACE && scale > 1) { scale = 1; }
	if (scale != 1) {
		struct appearance target = appearance_scaled(from, scale);
		if (ghost->workspace && settings->style == STYLE_WORKSPACE_FOCUS) {
			struct wlr_box bounds;
			wlr_output_layout_get_box(server->output_layout, output, &bounds);
			target = appearance_workspace_scaled(from, bounds, scale);
		}
		ghost->dx += target.box.x - from.box.x;
		ghost->dy += target.box.y - from.box.y;
		ghost->target_scale = scale / from.scale;
	}
	wlr_scene_node_set_position(&ghost->tree->node, ghost->x, ghost->y);
	struct snapshot snapshot = {
		.ghost = ghost,
		.remaining_pixels = MAX_GHOST_PIXELS - server->ghost_pixels,
	};
	if (event == ANIM_WORKSPACE) snapshot_tree(&content->node, 0, 0, &snapshot);
	else wlr_scene_node_for_each_buffer(&content->node, snapshot_buffer, &snapshot);
	if (snapshot.failed || ghost->count == 0) {
		wlr_scene_node_destroy(&ghost->tree->node);
		free(ghost);
		return false;
	}
	wlr_log(WLR_DEBUG, "Retained %zu buffers for animation event %u", ghost->count, (unsigned int)event);
	server->ghost_count++;
	server->ghost_pixels += ghost->pixels;
	wl_list_insert(&server->ghosts, &ghost->link);
	animation_start(&ghost->motion, now, settings);
	effects_schedule(output);
	return true;
}

bool effects_workspace_snapshot(struct server *server, struct wlr_output *output,
		struct wlr_scene_tree *tree, struct appearance from, int dx, int dy,
		const struct animation_settings *settings, bool incoming, uint64_t started) {
	if (!effects_snapshot(server, output, tree, from, dx, dy, ANIM_WORKSPACE, NULL, settings)) return false;
	struct ghost *ghost = wl_container_of(server->ghosts.next, ghost, link);
	ghost->desktop = true;
	ghost->incoming = incoming;
	ghost->motion.started = started;
	wlr_output_layout_get_box(server->output_layout, output, &ghost->bounds);
	/* The iterator includes the root node's own position, but no ancestors. */
	struct wlr_scene_node *node;
	wl_list_for_each(node, &ghost->tree->children, link) {
		struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(node);
		struct ghost_part *part = buffer->node.data;
		part->x -= tree->node.x;
		part->y -= tree->node.y;
	}
	return true;
}

static void destroy_ghost(struct server *server, struct ghost *ghost) {
	wlr_scene_node_destroy(&ghost->tree->node);
	wl_list_remove(&ghost->link);
	server->ghost_count--;
	server->ghost_pixels -= ghost->pixels;
	free(ghost);
}

void effects_clear_snapshots(struct server *server, struct wlr_output *output) {
	if (server->ghost_layer == NULL) {
		return;
	}
	struct ghost *ghost, *next;
	wl_list_for_each_safe(ghost, next, &server->ghosts, link) {
		if (output == NULL || output == ghost->output) {
			destroy_ghost(server, ghost);
		}
	}
}

struct ghost_frame {
	double progress, scale, opacity, end_opacity;
	bool fade;
	struct ghost *ghost;
};

static void animate_ghost_buffer(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
	(void)x; (void)y;
	struct ghost_part *part = buffer->node.data;
	struct ghost_frame *frame = data;
	struct ghost *ghost = frame->ghost;
	float opacity = frame->fade ? opacity_mix(part->opacity, frame->end_opacity, frame->opacity) : part->opacity;
	if (ghost->desktop && ghost->incoming && frame->fade) {
		opacity = opacity_mix(part->opacity * ghost->motion.initial_opacity, part->opacity, frame->opacity);
	}
	struct wlr_box full = {
		.x = (int)lround(part->x * frame->scale), .y = (int)lround(part->y * frame->scale),
		.width = scaled_size(part->width, frame->scale), .height = scaled_size(part->height, frame->scale),
	};
	struct wlr_box shown = full;
	struct wlr_fbox source = part->source;
	if (ghost->desktop) {
		struct wlr_box bounds = ghost->bounds;
		bounds.x -= ghost->tree->node.x;
		bounds.y -= ghost->tree->node.y;
		if (!wlr_box_intersection(&shown, &full, &bounds)) {
			wlr_scene_buffer_set_opacity(buffer, 0);
			return;
		}
		struct wlr_fbox crop = {
			(double)(shown.x - full.x) / full.width, (double)(shown.y - full.y) / full.height,
			(double)shown.width / full.width, (double)shown.height / full.height,
		};
		wlr_fbox_transform(&crop, &crop, wlr_output_transform_invert(part->transform), 1, 1);
		source.x += crop.x * source.width;
		source.y += crop.y * source.height;
		source.width *= crop.width;
		source.height *= crop.height;
	}
	wlr_scene_node_set_position(&buffer->node, shown.x, shown.y);
	wlr_scene_buffer_set_source_box(buffer, &source);
	wlr_scene_buffer_set_dest_size(buffer, shown.width, shown.height);
	wlr_scene_buffer_set_opacity(buffer, opacity);
}

bool effects_frame(struct server *server, struct wlr_output *output, uint64_t now) {
	if (server->ghost_layer == NULL) {
		return false;
	}
	bool more = false;
	struct ghost *ghost, *next;
	wl_list_for_each_safe(ghost, next, &server->ghosts, link) {
		if (output != ghost->output) {
			continue;
		}
		double progress = animation_progress(&ghost->motion, now);
		if (ghost->workspace) { progress = fmax(0, fmin(1, progress)); }
		if (ghost->motion.duration == 0) {
			destroy_ghost(server, ghost);
			continue;
		}
		wlr_scene_node_set_position(&ghost->tree->node,
			ghost->x + (int)lround(ghost->dx * (ghost->incoming ? 1 - progress : progress)),
			ghost->y + (int)lround(ghost->dy * (ghost->incoming ? 1 - progress : progress)));
		struct ghost_frame frame = {
			.progress = progress,
			.scale = fmax(0.01, 1 + (ghost->target_scale - 1) * (ghost->incoming ? 1 - progress : progress)),
			.ghost = ghost,
			.fade = ghost->fade,
			.opacity = animation_opacity_progress(&ghost->motion, now),
			.end_opacity = ghost->motion.end_opacity,
		};
		wlr_scene_node_for_each_buffer(&ghost->tree->node, animate_ghost_buffer, &frame);
		more = true;
	}
	return more;
}
