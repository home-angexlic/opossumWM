/* SPDX-License-Identifier: MIT */
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client.h"
#include "pointer-client.h"
#include "relative-client.h"
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct xdg_wm_base *shell;
static struct wl_surface *surface;
static struct wl_buffer *buffer;
static struct wl_pointer *pointer;
static struct zwp_relative_pointer_manager_v1 *relative_manager;
static struct zwp_relative_pointer_v1 *relative;
static void relative_motion(void *data, struct zwp_relative_pointer_v1 *proxy,
		uint32_t hi, uint32_t lo, wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t rawx, wl_fixed_t rawy) {
	(void)data; (void)proxy; (void)hi; (void)lo; (void)dx; (void)dy;
	printf("relative %.3f %.3f\n", wl_fixed_to_double(rawx), wl_fixed_to_double(rawy)); fflush(stdout);
}
static const struct zwp_relative_pointer_v1_listener relative_listener = {.relative_motion = relative_motion};
static struct zwp_pointer_constraints_v1 *constraints;
static struct zwp_locked_pointer_v1 *lock;
static struct zwp_confined_pointer_v1 *confined;
static volatile sig_atomic_t change;
static bool confine;
static void request_change(int sig) { (void)sig; change = 1; }
static void confine_on(void *d, struct zwp_confined_pointer_v1 *p) { puts("confined"); fflush(stdout); }
static void confine_off(void *d, struct zwp_confined_pointer_v1 *p) { puts("unconfined"); fflush(stdout); }
static const struct zwp_confined_pointer_v1_listener confine_listener = {.confined = confine_on, .unconfined = confine_off};
static void locked(void *d, struct zwp_locked_pointer_v1 *lock) { puts("locked"); fflush(stdout); }
static void unlocked(void *d, struct zwp_locked_pointer_v1 *lock) { puts("unlocked"); fflush(stdout); }
static const struct zwp_locked_pointer_v1_listener lock_listener = {.locked = locked, .unlocked = unlocked};
static void enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *w,
		wl_fixed_t x, wl_fixed_t y) {
	if (w == surface && confine && confined == NULL) {
		confined = zwp_pointer_constraints_v1_confine_pointer(constraints, surface, pointer, NULL,
			ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
		zwp_confined_pointer_v1_add_listener(confined, &confine_listener, NULL);
	} else if (w == surface && !confine && lock == NULL) {
		lock = zwp_pointer_constraints_v1_lock_pointer(constraints, surface, pointer, NULL,
			ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
		zwp_locked_pointer_v1_add_listener(lock, &lock_listener, NULL);
	}
}
static void leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *w) {}
static void motion(void *d, struct wl_pointer *p, uint32_t time, wl_fixed_t x, wl_fixed_t y) { printf("absolute %.3f %.3f\n", wl_fixed_to_double(x), wl_fixed_to_double(y)); fflush(stdout); }
static void button(void *d, struct wl_pointer *p, uint32_t sn, uint32_t tm, uint32_t b, uint32_t st) {}
static void axis(void *d, struct wl_pointer *p, uint32_t time, uint32_t axis, wl_fixed_t value) {}
static const struct wl_pointer_listener pointer_listener = {
	.enter = enter, .leave = leave, .motion = motion, .button = button, .axis = axis,
};
static void ping(void *d, struct xdg_wm_base *wm, uint32_t serial) { xdg_wm_base_pong(wm, serial); }
static const struct xdg_wm_base_listener wm_listener = {.ping = ping};
static void caps(void *d, struct wl_seat *seat, uint32_t value) {
	if (pointer == NULL && (value & WL_SEAT_CAPABILITY_POINTER)) {
		pointer = wl_seat_get_pointer(seat);
		wl_pointer_add_listener(pointer, &pointer_listener, NULL);
		if (relative_manager != NULL) {
			relative = zwp_relative_pointer_manager_v1_get_relative_pointer(relative_manager, pointer);
			zwp_relative_pointer_v1_add_listener(relative, &relative_listener, NULL);
		}
	}
}
static const struct wl_seat_listener seat_listener = {.capabilities = caps};
static void global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
	if (!strcmp(i, "wl_compositor")) compositor = wl_registry_bind(r, n, &wl_compositor_interface, 4);
	if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
	if (!strcmp(i, "xdg_wm_base")) {
		shell = wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
		xdg_wm_base_add_listener(shell, &wm_listener, NULL);
	}
	if (!strcmp(i, "zwp_relative_pointer_manager_v1")) {
		relative_manager = wl_registry_bind(r, n, &zwp_relative_pointer_manager_v1_interface, 1);
	}
	if (!strcmp(i, "zwp_pointer_constraints_v1")) {
		constraints = wl_registry_bind(r, n, &zwp_pointer_constraints_v1_interface, 1);
	}
	if (!strcmp(i, "wl_seat")) {
		struct wl_seat *seat = wl_registry_bind(r, n, &wl_seat_interface, 1);
		wl_seat_add_listener(seat, &seat_listener, NULL);
	}
}
static const struct wl_registry_listener registry_listener = {.global = global};
static void configure(void *d, struct xdg_surface *s, uint32_t serial) {
	xdg_surface_ack_configure(s, serial);
	wl_surface_attach(surface, buffer, 0, 0);
	wl_surface_damage_buffer(surface, 0, 0, 320, 180);
	wl_surface_commit(surface);
}
static const struct xdg_surface_listener surface_listener = {.configure = configure};
static void top_configure(void *d, struct xdg_toplevel *s, int32_t w, int32_t h, struct wl_array *states) {}
static void close_top(void *d, struct xdg_toplevel *s) { exit(0); }
static const struct xdg_toplevel_listener top_listener = {.configure = top_configure, .close = close_top};
int main(int argc, char **argv) {
	confine = argc > 1 && strcmp(argv[1], "--confine") == 0;
	signal(SIGUSR1, request_change);
	struct wl_display *display = wl_display_connect(NULL);
	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &registry_listener, NULL);
	wl_display_roundtrip(display);
	char file[] = "/tmp/opossum-fixed-XXXXXX";
	int fd = mkstemp(file);
	unlink(file);
	size_t size = 320 * 180 * 4;
	if (ftruncate(fd, size) != 0) return 1;
	uint32_t *pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	for (size_t i = 0; i < size / 4; ++i) pixels[i] = 0x00dd3300;
	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
	buffer = wl_shm_pool_create_buffer(pool, 0, 320, 180, 320 * 4, WL_SHM_FORMAT_XRGB8888);
	wl_shm_pool_destroy(pool);
	close(fd);
	surface = wl_compositor_create_surface(compositor);
	struct xdg_surface *xdg = xdg_wm_base_get_xdg_surface(shell, surface);
	xdg_surface_add_listener(xdg, &surface_listener, NULL);
	struct xdg_toplevel *top = xdg_surface_get_toplevel(xdg);
	xdg_toplevel_add_listener(top, &top_listener, NULL);
	xdg_toplevel_set_app_id(top, "proof.fixed");
	xdg_toplevel_set_fullscreen(top, NULL);
	wl_surface_commit(surface);
	while (true) {
		if (wl_display_roundtrip(display) < 0) { break; }
		if (change) {
			change = 0;
			if (confine && confined != NULL) {
				struct wl_region *region = wl_compositor_create_region(compositor);
				wl_region_add(region, 10, 10, 30, 30);
				zwp_confined_pointer_v1_set_region(confined, region);
				wl_region_destroy(region);
				wl_surface_commit(surface);
			} else if (lock != NULL) {
				zwp_locked_pointer_v1_set_cursor_position_hint(lock, wl_fixed_from_int(100), wl_fixed_from_int(50));
				wl_surface_commit(surface);
				if (wl_display_roundtrip(display) < 0) { break; }
				zwp_locked_pointer_v1_destroy(lock);
			}
		}
		wl_display_flush(display);
		struct pollfd wait = {.fd = wl_display_get_fd(display), .events = POLLIN};
		poll(&wait, 1, 20);
	}
	return 0;
}
