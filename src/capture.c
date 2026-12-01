/* SPDX-License-Identifier: MIT */
#include <drm_fourcc.h>
#include <stdlib.h>
#include <xf86drm.h>
#include <wlr/interfaces/wlr_ext_image_capture_source_v1.h>
#include <wlr/render/drm_syncobj.h>
#include <wlr/render/interface.h>
#include <wlr/render/pass.h>
#include <wlr/render/swapchain.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_ext_foreign_toplevel_list_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <wlr/types/wlr_linux_drm_syncobj_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wlr/util/transform.h>
#include "capture.h"
#include "server.h"

struct capture_window {
	struct wl_list link;
	struct server *server;
	struct wlr_surface *surface;
	struct wlr_xdg_surface *xdg;
	struct wlr_ext_foreign_toplevel_handle_v1 *handle;
	struct wlr_ext_image_capture_source_v1 source;
	struct wlr_swapchain *swapchain;
	struct wlr_buffer *cached_buffer;
	uint32_t cached_seq;
	struct wlr_drm_syncobj_timeline *render_timeline;
	uint64_t render_point;
	struct wlr_drm_syncobj_timeline_waiter render_waiter;
	struct wlr_buffer *pending_buffer;
	size_t rendered_frames, reused_frames;
	struct wl_event_source *frame_timer;
	unsigned int sessions;
	uint64_t last_capture_start;
	bool source_initialized, frame_pending;
};

struct capture_frame {
	struct wlr_ext_image_capture_source_v1_frame_event event;
	struct wlr_buffer *buffer;
	struct timespec when;
};

static struct wlr_box window_geometry(const struct capture_window *window) {
	if (window->xdg != NULL && !wlr_box_empty(&window->xdg->geometry)) {
		return window->xdg->geometry;
	}
	return (struct wlr_box){
		.width = window->surface->current.width,
		.height = window->surface->current.height,
	};
}

static bool update_swapchain(struct capture_window *window, struct wlr_box box) {
	if (wlr_box_empty(&box)) {
		return false;
	}
	if (window->swapchain != NULL && window->swapchain->width == box.width &&
			window->swapchain->height == box.height) {
		return true;
	}
	struct server *server = window->server;
	const struct wlr_renderer_impl *renderer_impl = server->renderer->WLR_PRIVATE.impl;
	const struct wlr_drm_format_set *formats = renderer_impl->get_render_formats != NULL ?
		renderer_impl->get_render_formats(server->renderer) : NULL;
	const struct wlr_drm_format *format = formats != NULL ?
		wlr_drm_format_set_get(formats, DRM_FORMAT_XRGB8888) : NULL;
	if (format == NULL) {
		return false;
	}
	struct wlr_swapchain *swapchain = wlr_swapchain_create(server->allocator, box.width, box.height, format);
	if (swapchain == NULL) {
		return false;
	}
	if (!wlr_ext_image_capture_source_v1_set_constraints_from_swapchain(
			&window->source, swapchain, server->renderer)) {
		wlr_swapchain_destroy(swapchain);
		return false;
	}
	wlr_buffer_unlock(window->cached_buffer);
	window->cached_buffer = NULL;
	wlr_swapchain_destroy(window->swapchain);
	window->swapchain = swapchain;
	return true;
}

struct window_render {
	struct wlr_render_pass *pass;
	struct wlr_box box;
};

static void render_surface(struct wlr_surface *surface, int x, int y, void *data) {
	struct window_render *render = data;
	struct wlr_texture *texture = wlr_surface_get_texture(surface);
	if (texture == NULL) {
		return;
	}
	struct wlr_fbox source;
	wlr_surface_get_buffer_source_box(surface, &source);
	const struct wlr_linux_drm_syncobj_surface_v1_state *sync =
		wlr_linux_drm_syncobj_v1_get_surface_state(surface);
	wlr_render_pass_add_texture(render->pass, &(struct wlr_render_texture_options){
		.texture = texture,
		.src_box = source,
		.dst_box = {x - render->box.x, y - render->box.y, surface->current.width, surface->current.height},
		.transform = wlr_output_transform_invert(surface->current.transform),
		.wait_timeline = sync == NULL ? NULL : sync->acquire_timeline,
		.wait_point = sync == NULL ? 0 : sync->acquire_point,
	});
}

static void release_rendered_surface(struct wlr_surface *surface, int x, int y, void *data) {
	(void)x;
	(void)y;
	struct capture_window *window = data;
	struct wlr_linux_drm_syncobj_surface_v1_state *sync =
		wlr_linux_drm_syncobj_v1_get_surface_state(surface);
	if (sync != NULL && wlr_surface_get_texture(surface) != NULL) {
		if (!wlr_linux_drm_syncobj_v1_state_add_release_point(sync, window->render_timeline,
				window->render_point, wl_display_get_event_loop(window->server->display))) {
			wlr_log(WLR_ERROR, "Could not track the release fence for a captured surface");
		}
	}
}

static struct wlr_buffer *render_window(struct capture_window *window, struct wlr_box box,
		bool *wait_for_gpu) {
	if (!update_swapchain(window, box)) {
		return NULL;
	}
	const struct wlr_surface_state *state = &window->surface->current;
	/* A root commit sequence cannot describe changes to independent subsurfaces. */
	bool cacheable = wl_list_empty(&state->subsurfaces_above) &&
		wl_list_empty(&state->subsurfaces_below);
	if (cacheable && window->cached_buffer != NULL && window->cached_seq == state->seq) {
		window->reused_frames++;
		return wlr_buffer_lock(window->cached_buffer);
	}
	wlr_buffer_unlock(window->cached_buffer);
	window->cached_buffer = NULL;

	struct wlr_renderer *renderer = window->server->renderer;
	if (window->server->explicit_sync && window->render_timeline == NULL) {
		window->render_timeline = wlr_drm_syncobj_timeline_create(wlr_renderer_get_drm_fd(renderer));
		if (window->render_timeline == NULL) {
			wlr_log(WLR_ERROR, "Could not create a window capture synchronization timeline");
			return NULL;
		}
	}
	struct wlr_buffer *buffer = wlr_swapchain_acquire(window->swapchain);
	if (buffer == NULL) {
		return NULL;
	}
	struct wlr_buffer_pass_options options = {0};
	if (window->render_timeline != NULL) {
		options.signal_timeline = window->render_timeline;
		options.signal_point = ++window->render_point;
	}
	struct wlr_render_pass *pass = wlr_renderer_begin_buffer_pass(renderer, buffer, &options);
	if (pass != NULL) {
		wlr_render_pass_add_rect(pass, &(struct wlr_render_rect_options){
			.box = {0, 0, box.width, box.height},
			.color = {0, 0, 0, 1},
			.blend_mode = WLR_RENDER_BLEND_MODE_NONE,
		});
		/* Walk only the selected client's surface tree, even if it is obscured. */
		struct window_render render = {.box = box, .pass = pass};
		wlr_surface_for_each_surface(window->surface, render_surface, &render);
		if (wlr_render_pass_submit(pass)) {
			if (window->render_timeline != NULL) {
				wlr_surface_for_each_surface(window->surface, release_rendered_surface, window);
				*wait_for_gpu = true;
			}
			window->rendered_frames++;
			if (cacheable) {
				window->cached_buffer = wlr_buffer_lock(buffer);
				window->cached_seq = state->seq;
			}
			return buffer;
		}
	}
	wlr_buffer_unlock(buffer);
	return NULL;
}

static void send_hidden_frame_done(struct wlr_surface *surface, int x, int y, void *data) {
	(void)x;
	(void)y;
	if (wl_list_empty(&surface->current_outputs)) {
		wlr_surface_send_frame_done(surface, data);
	}
}

static void publish_frame(struct capture_window *window, struct wlr_buffer *buffer) {
	struct wlr_box box = window_geometry(window);
	pixman_region32_t damage;
	pixman_region32_init_rect(&damage, 0, 0, box.width > 0 ? box.width : 1, box.height > 0 ? box.height : 1);
	struct capture_frame frame = {.event.damage = &damage, .buffer = buffer};
	clock_gettime(CLOCK_MONOTONIC, &frame.when);
	wl_signal_emit_mutable(&window->source.events.frame, &frame.event);
	if (frame.buffer != NULL) {
		wlr_buffer_unlock(frame.buffer);
		wlr_surface_for_each_surface(window->surface, send_hidden_frame_done, &frame.when);
	}
	pixman_region32_fini(&damage);
}

static void render_ready(struct wlr_drm_syncobj_timeline_waiter *waiter) {
	struct capture_window *window = wl_container_of(waiter, window, render_waiter);
	wlr_drm_syncobj_timeline_waiter_finish(waiter);
	struct wlr_buffer *buffer = window->pending_buffer;
	window->pending_buffer = NULL;
	window->frame_pending = false;
	publish_frame(window, buffer);
}

static int render_frame(void *data) {
	struct capture_window *window = data;
	window->frame_pending = false;
	if (window->sessions == 0) {
		return 0;
	}
	window->last_capture_start = animation_now();
	bool wait_for_gpu = false;
	struct wlr_buffer *buffer = render_window(window, window_geometry(window), &wait_for_gpu);
	if (wait_for_gpu) {
		/* Publish after the GPU has finished writing the shared frame. */
		struct wl_event_loop *loop = wl_display_get_event_loop(window->server->display);
		if (wlr_drm_syncobj_timeline_waiter_init(&window->render_waiter,
				window->render_timeline, window->render_point,
				DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, loop, render_ready)) {
			window->pending_buffer = buffer;
			window->frame_pending = true;
			return 0;
		}
		wlr_log(WLR_ERROR, "Could not wait for the window capture fence");
		wlr_buffer_unlock(window->cached_buffer);
		window->cached_buffer = NULL;
		wlr_buffer_unlock(buffer);
		buffer = NULL;
	}
	publish_frame(window, buffer);
	return 0;
}

static void capture_start(struct wlr_ext_image_capture_source_v1 *source, bool with_cursors) {
	(void)with_cursors;
	struct capture_window *window = wl_container_of(source, window, source);
	window->sessions++;
}

static void capture_stop(struct wlr_ext_image_capture_source_v1 *source) {
	struct capture_window *window = wl_container_of(source, window, source);
	if (--window->sessions == 0) {
		wl_event_source_timer_update(window->frame_timer, 0);
		window->frame_pending = false;
		if (window->pending_buffer != NULL) {
			wlr_drm_syncobj_timeline_waiter_finish(&window->render_waiter);
			wlr_buffer_unlock(window->pending_buffer);
			window->pending_buffer = NULL;
		}
		wlr_log(WLR_DEBUG, "Window capture rendered %zu frames and reused %zu",
			window->rendered_frames, window->reused_frames);
		window->rendered_frames = window->reused_frames = 0;
		wlr_buffer_unlock(window->cached_buffer);
		window->cached_buffer = NULL;
		wlr_swapchain_destroy(window->swapchain);
		window->swapchain = NULL;
	}
}

static void capture_request_frame(struct wlr_ext_image_capture_source_v1 *source, bool schedule_frame) {
	(void)schedule_frame;
	struct capture_window *window = wl_container_of(source, window, source);
	if (!window->frame_pending) {
		/* Coalesce subscribers and cap off-screen rendering at about 30 fps. */
		uint64_t now = animation_now();
		uint64_t deadline = window->last_capture_start + UINT64_C(33333333);
		int delay = now >= deadline ? 1 : (int)((deadline - now + 999999) / 1000000);
		window->frame_pending = wl_event_source_timer_update(window->frame_timer, delay) == 0;
	}
}

static void capture_copy_frame(struct wlr_ext_image_capture_source_v1 *source,
		struct wlr_ext_image_copy_capture_frame_v1 *destination,
		struct wlr_ext_image_capture_source_v1_frame_event *event) {
	struct capture_window *window = wl_container_of(source, window, source);
	struct capture_frame *frame = wl_container_of(event, frame, event);
	if (frame->buffer == NULL) {
		wlr_ext_image_copy_capture_frame_v1_fail(destination,
			EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_UNKNOWN);
	} else if (wlr_ext_image_copy_capture_frame_v1_copy_buffer(destination,
			frame->buffer, window->server->renderer)) {
		wlr_ext_image_copy_capture_frame_v1_ready(destination, WL_OUTPUT_TRANSFORM_NORMAL, &frame->when);
	}
}

static const struct wlr_ext_image_capture_source_v1_interface capture_source_impl = {
	.start = capture_start,
	.stop = capture_stop,
	.request_frame = capture_request_frame,
	.copy_frame = capture_copy_frame,
};

static void stop_window(struct capture_window *window) {
	if (!window->source_initialized) {
		return;
	}
	wlr_ext_image_capture_source_v1_finish(&window->source);
	wl_event_source_remove(window->frame_timer);
	wlr_swapchain_destroy(window->swapchain);
	window->frame_timer = NULL;
	window->swapchain = NULL;
	window->source_initialized = false;
}

void capture_stop_windows(struct server *server) {
	struct capture_window *window;
	wl_list_for_each(window, &server->capture_windows, link) {
		stop_window(window);
	}
}

static void handle_capture_request(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, capture_request);
	struct wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request *request = data;
	struct wlr_ext_image_capture_source_v1 *source = NULL;
	struct capture_window *window = request->toplevel_handle->data;
	if (!server->locked && !server->stopping && window != NULL) {
		if (!window->source_initialized) {
			window->frame_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->display),
				render_frame, window);
			if (window->frame_timer != NULL) {
				wlr_ext_image_capture_source_v1_init(&window->source, &capture_source_impl);
				window->source_initialized = true;
			}
		}
		if (window->source_initialized && update_swapchain(window, window_geometry(window))) {
			source = &window->source;
		} else {
			stop_window(window);
		}
	}
	wlr_ext_foreign_toplevel_image_capture_source_manager_v1_request_accept(request, source);
}

struct capture_window *capture_window_open(struct server *server, struct wlr_surface *surface,
		struct wlr_xdg_surface *xdg, const char *title, const char *app_id) {
	struct capture_window *window = calloc(1, sizeof(*window));
	if (window == NULL) {
		return NULL;
	}
	struct wlr_ext_foreign_toplevel_handle_v1_state state = {
		.title = title ? title : "",
		.app_id = app_id ? app_id : "",
	};
	window->handle = wlr_ext_foreign_toplevel_handle_v1_create(server->capture_toplevels, &state);
	if (window->handle == NULL) {
		free(window);
		return NULL;
	}
	window->server = server;
	window->surface = surface;
	window->xdg = xdg;
	window->handle->data = window;
	wl_list_insert(&server->capture_windows, &window->link);
	return window;
}

void capture_window_update(struct capture_window *window, const char *title, const char *app_id) {
	if (window != NULL) {
		wlr_ext_foreign_toplevel_handle_v1_update_state(window->handle,
			&(struct wlr_ext_foreign_toplevel_handle_v1_state){
				.title = title ? title : "",
				.app_id = app_id ? app_id : "",
			});
	}
}

void capture_window_close(struct capture_window *window) {
	if (window != NULL) {
		stop_window(window);
		wlr_ext_foreign_toplevel_handle_v1_destroy(window->handle);
		wlr_drm_syncobj_timeline_unref(window->render_timeline);
		wl_list_remove(&window->link);
		free(window);
	}
}

bool capture_init(struct server *server) {
	server->capture_toplevels = wlr_ext_foreign_toplevel_list_v1_create(server->display, 1);
	struct wlr_ext_foreign_toplevel_image_capture_source_manager_v1 *manager =
		wlr_ext_foreign_toplevel_image_capture_source_manager_v1_create(server->display, 1);
	if (server->capture_toplevels == NULL || manager == NULL) {
		wlr_log(WLR_ERROR, "Could not initialize window capture protocols");
		return false;
	}
	wl_list_init(&server->capture_windows);
	listen_for(&manager->events.new_request, &server->capture_request, handle_capture_request);
	return true;
}

void capture_finish(struct server *server) {
	if (server->capture_request.notify != NULL) {
		struct capture_window *window, *next;
		wl_list_for_each_safe(window, next, &server->capture_windows, link) {
			capture_window_close(window);
		}
		wl_list_remove(&server->capture_request.link);
	}
}
