/* SPDX-License-Identifier: MIT */
#include <math.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/util/region.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <linux/input-event-codes.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <wlr/backend.h>
#include <wlr/backend/wayland.h>
#include <wlr/config.h>
#ifdef WLR_HAS_LIBINPUT_BACKEND
#include <wlr/backend/libinput.h>
#endif
#include <wlr/interfaces/wlr_keyboard.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/util/edges.h>
#include <wlr/util/log.h>
#include <xkbcommon/xkbcommon.h>
#include "desktop.h"
#include "scene.h"
#include "output.h"

struct input_keyboard {
	struct wl_list link;
	struct server *server;
	struct wlr_keyboard *device;
	bool consumed[KEY_CNT];
	struct wl_listener key;
	struct wl_listener modifiers;
	struct wl_listener destroy;
};

struct input_pointer {
	struct wl_list link;
	struct server *server;
	struct wlr_input_device *device;
	struct wl_listener destroy;
};

void input_focus_surface(struct server *server, struct wlr_surface *surface) {
	struct input_keyboard *keyboard = server->active_keyboard;
	if (surface == NULL || keyboard == NULL || !lock_allows_surface(server, surface)) {
		wlr_seat_keyboard_notify_clear_focus(server->seat);
		return;
	}

	uint32_t keys[WLR_KEYBOARD_KEYS_CAP];
	size_t count = 0;
	for (size_t i = 0; i < keyboard->device->num_keycodes; ++i) {
		uint32_t code = keyboard->device->keycodes[i];
		if (code >= KEY_CNT || !keyboard->consumed[code]) {
			keys[count++] = code;
		}
	}
	wlr_seat_keyboard_notify_enter(server->seat, surface, keys, count, &keyboard->device->modifiers);
}

void input_reset_focus(struct server *server) {
	struct input_keyboard *keyboard;
	wl_list_for_each(keyboard, &server->keyboards, link) {
		for (size_t i = 0; i < keyboard->device->num_keycodes; ++i) {
			uint32_t code = keyboard->device->keycodes[i];
			if (code < KEY_CNT) {
				keyboard->consumed[code] = true;
			}
		}
	}
	wlr_seat_keyboard_end_grab(server->seat);
	wlr_seat_pointer_end_grab(server->seat);
	wlr_seat_keyboard_clear_focus(server->seat);
	input_cancel_pointer_grab(server);
}

static void update_capabilities(struct server *server) {
	uint32_t capabilities = 0;
	if (!wl_list_empty(&server->keyboards)) {
		capabilities |= WL_SEAT_CAPABILITY_KEYBOARD;
	}
	if (!wl_list_empty(&server->pointers)) {
		capabilities |= WL_SEAT_CAPABILITY_POINTER;
	}
	wlr_seat_set_capabilities(server->seat, capabilities);
}

static void activate_keyboard(struct server *server, struct input_keyboard *keyboard) {
	server->active_keyboard = keyboard;
	wlr_seat_set_keyboard(server->seat, keyboard != NULL ? keyboard->device : NULL);
}

static void set_keyboard_group(struct wlr_keyboard *keyboard, xkb_layout_index_t group) {
	struct wlr_keyboard_modifiers mods = keyboard->modifiers;
	wlr_keyboard_notify_modifiers(keyboard, mods.depressed, mods.latched, mods.locked, group);
}

static void cycle_keyboard_layout(struct server *server) {
	if (server->active_keyboard == NULL) {
		return;
	}
	struct wlr_keyboard *active = server->active_keyboard->device;
	xkb_layout_index_t count = xkb_keymap_num_layouts(active->keymap);
	if (count < 2) {
		return;
	}
	server->keyboard_group = (active->modifiers.group + 1) % count;
	struct input_keyboard *keyboard;
	wl_list_for_each(keyboard, &server->keyboards, link) {
		set_keyboard_group(keyboard->device, server->keyboard_group);
	}
	wlr_log(WLR_INFO, "Keyboard layout: %s", xkb_keymap_layout_get_name(active->keymap, server->keyboard_group));
}

static uint32_t binding_modifiers(struct wlr_keyboard *device) {
	return device == NULL ? 0 : wlr_keyboard_get_modifiers(device) &
		~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2);
}

static bool execute_binding(struct server *server, const struct binding *binding, struct view *view) {
	switch (binding->action) {
	case BIND_NONE: return false;
	case BIND_EXEC: server_shell(binding->command); break;
	case BIND_TERMINAL: desktop_terminal(&server->config, false); break;
	case BIND_LAUNCHER: desktop_launcher(&server->config, false); break;
	case BIND_KEYBOARD_NEXT: cycle_keyboard_layout(server); break;
	case BIND_FOCUS_NEXT: view_focus_next(server); break;
	case BIND_CLOSE: view_close_focused(server); break;
	case BIND_LAYOUT: view_cycle_layout(server); break;
	case BIND_MONITOR_PREV: view_focus_monitor(server, false); break;
	case BIND_MONITOR_NEXT: view_focus_monitor(server, true); break;
	case BIND_PROMOTE: view_promote_to_master(server); break;
	case BIND_MASTER_INCREASE: view_adjust_master_count(server, 1); break;
	case BIND_MASTER_DECREASE: view_adjust_master_count(server, -1); break;
	case BIND_FLOAT: view_toggle_floating(server); break;
	case BIND_FULLSCREEN: view_toggle_fullscreen(server); break;
	case BIND_MAXIMIZE: view_toggle_maximized(server); break;
	case BIND_SCRATCHPAD: view_toggle_scratchpad(server); break;
	case BIND_STORE_SCRATCHPAD: view_store_scratchpad(server); break;
	case BIND_QUIT: wl_display_terminate(server->display); break;
	case BIND_RELOAD: server_reload_config(server); break;
	case BIND_WORKSPACE:
		view_switch_workspace_key(server, (unsigned int)binding->x);
		break;
	case BIND_SEND: view_send_to_workspace(server, (unsigned int)binding->x); break;
	case BIND_FOCUS:
	case BIND_MOVE:
	case BIND_RESIZE:
		view_direction(server, binding->x, binding->y, binding->action == BIND_MOVE,
			binding->action == BIND_RESIZE);
		break;
	case BIND_DRAG:
		return view != NULL && view_start_drag(view, 0, true);
	case BIND_DRAG_RESIZE:
		if (view_start_split_drag(server, view)) {
			return true;
		}
		return view != NULL && view_start_drag(view, WLR_EDGE_RIGHT | WLR_EDGE_BOTTOM, false);
	}
	return true;
}

static const struct binding *base_key_binding(struct input_keyboard *keyboard, uint32_t code,
		xkb_layout_index_t layout, uint32_t modifiers) {
	const xkb_keysym_t *symbols;
	int count = xkb_keymap_key_get_syms_by_level(keyboard->device->keymap, code + 8, layout, 0, &symbols);
	return count == 1 ? config_binding(&keyboard->server->config,
		false, modifiers, xkb_keysym_to_lower(symbols[0])) : NULL;
}

static bool run_binding(struct input_keyboard *keyboard, uint32_t code) {
	struct wlr_keyboard *device = keyboard->device;
	struct server *server = keyboard->server;
	uint32_t modifiers = binding_modifiers(device);
	xkb_layout_index_t layout = xkb_state_key_get_layout(device->xkb_state, code + 8);
	const struct binding *binding = base_key_binding(keyboard, code, layout, modifiers);
	/* Preserve the number-row shortcuts on keymaps with digits on a shifted level. */
	if (binding == NULL && code >= KEY_1 && code <= KEY_9) {
		binding = config_binding(&server->config, false, modifiers, XKB_KEY_1 + code - KEY_1);
	}
	if (binding == NULL) {
		xkb_keysym_t symbol = xkb_state_key_get_one_sym(device->xkb_state, code + 8);
		binding = config_binding(&server->config, false, modifiers, xkb_keysym_to_lower(symbol));
	}
	/* Keep the first layout's shortcuts reachable in another writing system. */
	if (binding == NULL && layout != 0 && layout != XKB_LAYOUT_INVALID) {
		binding = base_key_binding(keyboard, code, 0, modifiers);
	}
	if (binding == NULL || binding->action == BIND_NONE) {
		return false;
	}
	/* Mark the press before an action can send a keyboard enter event. */
	keyboard->consumed[code] = true;
	return execute_binding(server, binding, NULL);
}

static void handle_key(struct wl_listener *listener, void *data) {
	struct input_keyboard *keyboard = wl_container_of(listener, keyboard, key);
	struct wlr_keyboard_key_event *event = data;
	struct server *server = keyboard->server;
	wlr_idle_notifier_v1_notify_activity(server->idle_notifier, server->seat);
	activate_keyboard(server, keyboard);
	if (event->keycode < KEY_CNT) {
		if (keyboard->consumed[event->keycode]) {
			if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
				keyboard->consumed[event->keycode] = false;
			}
			return;
		}
		if (!server->locked && event->state == WL_KEYBOARD_KEY_STATE_PRESSED && run_binding(keyboard, event->keycode)) {
			return;
		}
	}
	wlr_seat_keyboard_notify_key(server->seat, event->time_msec, event->keycode, event->state);
}

static void handle_modifiers(struct wl_listener *listener, void *data) {
	(void)data;
	struct input_keyboard *keyboard = wl_container_of(listener, keyboard, modifiers);
	struct server *server = keyboard->server;
	/* The nested backend forwards the parent's group with each modifier change. */
	if (server->nested && server->config.keyboard.layout != NULL &&
			keyboard->device->modifiers.group != server->keyboard_group &&
			server->keyboard_group < xkb_keymap_num_layouts(keyboard->device->keymap)) {
		set_keyboard_group(keyboard->device, server->keyboard_group);
		return;
	}
	if (server->active_keyboard == keyboard) {
		wlr_seat_keyboard_notify_modifiers(server->seat, &keyboard->device->modifiers);
	}
}

static void handle_keyboard_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct input_keyboard *keyboard = wl_container_of(listener, keyboard, destroy);
	struct server *server = keyboard->server;
	wl_list_remove(&keyboard->link);
	wl_list_remove(&keyboard->key.link);
	wl_list_remove(&keyboard->modifiers.link);
	wl_list_remove(&keyboard->destroy.link);
	if (server->active_keyboard == keyboard) {
		struct input_keyboard *replacement = NULL;
		if (!wl_list_empty(&server->keyboards)) {
			replacement = wl_container_of(server->keyboards.next, replacement, link);
		} else {
			input_focus_surface(server, NULL);
		}
		activate_keyboard(server, replacement);
	}
	free(keyboard);
	update_capabilities(server);
}

static void add_keyboard(struct server *server, struct wlr_input_device *device) {
	struct input_keyboard *keyboard = calloc(1, sizeof(*keyboard));
	if (keyboard == NULL) {
		wlr_log_errno(WLR_ERROR, "Could not allocate keyboard state for %s", device->name);
		return;
	}
	keyboard->server = server;
	keyboard->device = wlr_keyboard_from_input_device(device);
	const struct keyboard_options *options = &server->config.keyboard;
	if (!wlr_keyboard_set_keymap(keyboard->device, options->keymap)) {
		wlr_log(WLR_ERROR, "Could not apply the XKB keymap to %s", device->name);
		free(keyboard);
		return;
	}
	if (server->keyboard_group < xkb_keymap_num_layouts(options->keymap)) {
		set_keyboard_group(keyboard->device, server->keyboard_group);
	}
	if (options->numlock) {
		xkb_mod_index_t index = xkb_keymap_mod_get_index(options->keymap, XKB_MOD_NAME_NUM);
		if (index != XKB_MOD_INVALID && index < 32) {
			wlr_keyboard_notify_modifiers(keyboard->device, 0, 0, (uint32_t)1 << index, server->keyboard_group);
		}
	}
	wlr_keyboard_set_repeat_info(keyboard->device, options->repeat_rate, options->repeat_delay);
	listen_for(&keyboard->device->events.key, &keyboard->key, handle_key);
	listen_for(&keyboard->device->events.modifiers, &keyboard->modifiers, handle_modifiers);
	listen_for(&device->events.destroy, &keyboard->destroy, handle_keyboard_destroy);
	wl_list_insert(&server->keyboards, &keyboard->link);
	if (server->active_keyboard == NULL) {
		activate_keyboard(server, keyboard);
		update_capabilities(server);
		if (server->locked) {
			input_focus_surface(server, lock_keyboard_surface(server));
		} else if (server->focused_layer != NULL) {
			input_focus_surface(server, layer_keyboard_surface(server));
		} else {
			view_focus(server, server->focused_view);
		}
	}
}

static void handle_pointer_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct input_pointer *pointer = wl_container_of(listener, pointer, destroy);
	struct server *server = pointer->server;
	wl_list_remove(&pointer->link);
	wl_list_remove(&pointer->destroy.link);
	free(pointer);
	update_capabilities(server);
	if (wl_list_empty(&server->pointers)) {
		wlr_seat_pointer_notify_clear_focus(server->seat);
	}
}

static void configure_touchpad(struct wlr_input_device *device, const struct touchpad_options *options) {
#ifdef WLR_HAS_LIBINPUT_BACKEND
	if (!wlr_input_device_is_libinput(device)) {
		return;
	}
	struct libinput_device *handle = wlr_libinput_get_device_handle(device);
	if (libinput_device_config_tap_get_finger_count(handle) == 0) {
		return;
	}
	enum libinput_config_tap_state tap = libinput_device_config_tap_get_default_enabled(handle);
	if (options->tap_to_click >= 0) {
		tap = options->tap_to_click ? LIBINPUT_CONFIG_TAP_ENABLED : LIBINPUT_CONFIG_TAP_DISABLED;
	}
	libinput_device_config_tap_set_enabled(handle, tap);
	if (libinput_device_config_scroll_has_natural_scroll(handle)) {
		int natural = options->natural_scroll >= 0 ? options->natural_scroll :
			libinput_device_config_scroll_get_default_natural_scroll_enabled(handle);
		libinput_device_config_scroll_set_natural_scroll_enabled(handle, natural);
	}
#else
	(void)device;
	(void)options;
#endif
}

static void configure_pointer(struct wlr_input_device *device, const struct pointer_options *options) {
#ifdef WLR_HAS_LIBINPUT_BACKEND
	if (!wlr_input_device_is_libinput(device)) { return; }
	struct libinput_device *handle = wlr_libinput_get_device_handle(device);
	/* Mouse controls leave touchpads with their separate driver settings. */
	if (libinput_device_config_tap_get_finger_count(handle) > 0 ||
			!libinput_device_config_accel_is_available(handle)) { return; }
	enum libinput_config_accel_profile profile = libinput_device_config_accel_get_default_profile(handle);
	if (options->accel_profile >= 0) {
		profile = options->accel_profile == 0 ? LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT : LIBINPUT_CONFIG_ACCEL_PROFILE_ADAPTIVE;
	}
	if (libinput_device_config_accel_get_profiles(handle) & profile) {
		libinput_device_config_accel_set_profile(handle, profile);
	}
	libinput_device_config_accel_set_speed(handle, isfinite(options->accel_speed) ? options->accel_speed :
		libinput_device_config_accel_get_default_speed(handle));
#else
	(void)device; (void)options;
#endif
}

static void add_pointer(struct server *server, struct wlr_input_device *device) {
	struct input_pointer *pointer = calloc(1, sizeof(*pointer));
	if (pointer == NULL) {
		wlr_log_errno(WLR_ERROR, "Could not allocate pointer state for %s", device->name);
		return;
	}
	pointer->server = server;
	pointer->device = device;
	configure_touchpad(device, &server->config.touchpad);
	configure_pointer(device, &server->config.pointer);
	wlr_cursor_attach_input_device(server->cursor, device);
	if (wlr_input_device_is_wl(device)) {
		const char *name = wlr_pointer_from_input_device(device)->output_name;
		struct output *output;
		wl_list_for_each(output, &server->outputs, link) {
			if (name != NULL && strcmp(name, output->device->name) == 0) {
				/* Its absolute coordinates are relative to one host window. */
				wlr_cursor_map_input_to_output(server->cursor, device, output->device);
				break;
			}
		}
	}
	listen_for(&device->events.destroy, &pointer->destroy, handle_pointer_destroy);
	wl_list_insert(&server->pointers, &pointer->link);
	update_capabilities(server);
}

static void export_cursor_settings(const struct config *config) {
	char size[16];
	snprintf(size, sizeof(size), "%d", config->cursor_size);
	setenv("XCURSOR_SIZE", size, 1);
	if (config->cursor_theme != NULL) { setenv("XCURSOR_THEME", config->cursor_theme, 1); }
}

void input_update_config(struct server *server, const struct config *previous) {
	if (previous->cursor_theme != NULL && server->config.cursor_theme == NULL) { unsetenv("XCURSOR_THEME"); }
	export_cursor_settings(&server->config);
	if (previous->cursor_size != server->config.cursor_size ||
			strcmp(previous->cursor_theme ? previous->cursor_theme : "", server->config.cursor_theme ? server->config.cursor_theme : "") != 0) {
		struct wlr_xcursor_manager *theme = wlr_xcursor_manager_create(server->config.cursor_theme, server->config.cursor_size);
		if (theme != NULL) {
			wlr_xcursor_manager_destroy(server->cursor_theme); server->cursor_theme = theme;
			wlr_cursor_set_xcursor(server->cursor, theme, "default");
		}
	}

	const struct keyboard_options *before = &previous->keyboard;
	const struct keyboard_options *after = &server->config.keyboard;
	bool remap = strcmp(before->layout ? before->layout : "", after->layout ? after->layout : "") != 0 ||
		strcmp(before->variant ? before->variant : "", after->variant ? after->variant : "") != 0 ||
		strcmp(before->options ? before->options : "", after->options ? after->options : "") != 0;
	if (remap) {
		server->keyboard_group = 0;
	}
	struct input_keyboard *keyboard;
	wl_list_for_each(keyboard, &server->keyboards, link) {
		if (remap && !wlr_keyboard_set_keymap(keyboard->device, after->keymap)) {
			wlr_log(WLR_ERROR, "Could not reload the XKB keymap for %s", keyboard->device->base.name);
		}
		if (before->numlock != after->numlock) {
			xkb_mod_index_t index = xkb_keymap_mod_get_index(after->keymap, XKB_MOD_NAME_NUM);
			if (index != XKB_MOD_INVALID && index < 32) {
				struct wlr_keyboard_modifiers mods = keyboard->device->modifiers;
				uint32_t bit = (uint32_t)1 << index;
				wlr_keyboard_notify_modifiers(keyboard->device, mods.depressed, mods.latched,
					after->numlock ? mods.locked | bit : mods.locked & ~bit, mods.group);
			}
		}
		wlr_keyboard_set_repeat_info(keyboard->device, after->repeat_rate, after->repeat_delay);
	}
	if (previous->touchpad.tap_to_click != server->config.touchpad.tap_to_click ||
			previous->touchpad.natural_scroll != server->config.touchpad.natural_scroll) {
		struct input_pointer *pointer;
		wl_list_for_each(pointer, &server->pointers, link) {
			configure_touchpad(pointer->device, &server->config.touchpad);
		}
	}
	if (previous->pointer.accel_profile != server->config.pointer.accel_profile ||
			isfinite(previous->pointer.accel_speed) != isfinite(server->config.pointer.accel_speed) ||
			(isfinite(previous->pointer.accel_speed) && previous->pointer.accel_speed != server->config.pointer.accel_speed)) {
		struct input_pointer *pointer;
		wl_list_for_each(pointer, &server->pointers, link) {
			configure_pointer(pointer->device, &server->config.pointer);
		}
	}

}

static void handle_new_input(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, new_input);
	struct wlr_input_device *device = data;
	switch (device->type) {
	case WLR_INPUT_DEVICE_KEYBOARD: add_keyboard(server, device); break;
	case WLR_INPUT_DEVICE_POINTER: add_pointer(server, device); break;
	default: break;
	}
}

/* Convert a surface-local cursor hint back through fullscreen/animation scaling. */
static bool warp_surface_point(struct server *server, struct wlr_surface *surface, double x, double y) {
	double sx, sy, tx, ty, unused;
	struct wlr_surface *at;
	struct view *view = view_at(server, server->cursor->x, server->cursor->y, &at, &sx, &sy);
	if (!view_surface_coords(view, surface, server->cursor->x, server->cursor->y, &sx, &sy) ||
			!view_surface_coords(view, surface, server->cursor->x + 1, server->cursor->y, &tx, &unused) ||
			!view_surface_coords(view, surface, server->cursor->x, server->cursor->y + 1, &unused, &ty) ||
			tx == sx || ty == sy) {
		return false;
	}
	wlr_cursor_warp_closest(server->cursor, NULL, server->cursor->x + (x - sx) / (tx - sx),
		server->cursor->y + (y - sy) / (ty - sy));
	return true;
}

static void restore_cursor_hint(struct server *server) {
	struct wlr_pointer_constraint_v1 *constraint = server->active_constraint;
	if (constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED &&
			constraint->current.cursor_hint.enabled && !server->stopping && !server->locked &&
			server->seat->pointer_state.focused_surface == constraint->surface &&
			server->seat->keyboard_state.focused_surface == constraint->surface &&
			pixman_region32_contains_point(&constraint->surface->input_region,
				floor(constraint->current.cursor_hint.x), floor(constraint->current.cursor_hint.y), NULL)) {
		warp_surface_point(server, constraint->surface,
			constraint->current.cursor_hint.x, constraint->current.cursor_hint.y);
		input_refresh_pointer(server);
	}
}

static void handle_constraint_region(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, active_constraint_region);
	struct wlr_pointer_constraint_v1 *constraint = server->active_constraint;
	if (constraint->type != WLR_POINTER_CONSTRAINT_V1_CONFINED) { return; }
	double sx = server->seat->pointer_state.sx, sy = server->seat->pointer_state.sy;
	if (pixman_region32_contains_point(&constraint->region, floor(sx), floor(sy), NULL)) { return; }
	int count = 0;
	pixman_box32_t *boxes = pixman_region32_rectangles(&constraint->region, &count);
	double nearest = INFINITY, x = sx, y = sy;
	for (int i = 0; i < count; ++i) {
		double cx = fmax(boxes[i].x1, fmin(sx, boxes[i].x2 - 0.01));
		double cy = fmax(boxes[i].y1, fmin(sy, boxes[i].y2 - 0.01));
		double distance = (cx - sx) * (cx - sx) + (cy - sy) * (cy - sy);
		if (distance < nearest) { nearest = distance; x = cx; y = cy; }
	}
	if (count > 0 && warp_surface_point(server, constraint->surface, x, y)) {
		input_refresh_pointer(server);
	}
}

static void handle_constraint_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, active_constraint_destroy);
	restore_cursor_hint(server);
	wl_list_remove(&server->active_constraint_destroy.link);
	wl_list_remove(&server->active_constraint_region.link);
	server->active_constraint = NULL;
}

static bool pointer_has_keyboard_focus(struct server *server, struct wlr_surface *surface) {
	struct wlr_surface *keyboard = server->seat->keyboard_state.focused_surface;
	return surface != NULL && keyboard != NULL &&
		wlr_surface_get_root_surface(surface) == wlr_surface_get_root_surface(keyboard);
}

static void update_pointer_constraint(struct server *server, struct wlr_surface *surface, double sx, double sy) {
	struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
	struct wlr_pointer_constraint_v1 *constraint = NULL;
	if (!server->locked && !(binding_modifiers(keyboard) & WLR_MODIFIER_LOGO) && pointer_has_keyboard_focus(server, surface)) {
		constraint = wlr_pointer_constraints_v1_constraint_for_surface(server->pointer_constraints, surface, server->seat);
		if (constraint != NULL && constraint != server->active_constraint &&
				!pixman_region32_contains_point(&constraint->region, floor(sx), floor(sy), NULL)) {
			constraint = NULL;
		}
	}
	if (constraint == server->active_constraint) {
		return;
	}
	if (server->active_constraint != NULL) {
		struct wlr_pointer_constraint_v1 *previous = server->active_constraint;
		handle_constraint_destroy(&server->active_constraint_destroy, NULL);
		wlr_pointer_constraint_v1_send_deactivated(previous);
	}
	if (constraint != NULL) {
		server->active_constraint = constraint;
		listen_for(&constraint->events.destroy, &server->active_constraint_destroy, handle_constraint_destroy);
		listen_for(&constraint->events.set_region, &server->active_constraint_region, handle_constraint_region);
		wlr_pointer_constraint_v1_send_activated(constraint);
	}
}

static void handle_new_constraint(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, new_pointer_constraint);
	struct wlr_seat_pointer_state *pointer = &server->seat->pointer_state;
	update_pointer_constraint(server, pointer->focused_surface, pointer->sx, pointer->sy);
}

static void route_pointer(struct server *server, uint32_t time, bool moved) {
	if (server->stopping || wl_list_empty(&server->pointers)) {
		return;
	}
	if (moved) {
		server->keyboard_monitor_selected = false;
	}
	if (server->split_drag_output != NULL) {
		view_split_drag_motion(server);
		return;
	}
	if (server->drag_view != NULL) {
		view_drag_motion(server);
		return;
	}
	double x = server->cursor->x, y = server->cursor->y;
	if (server->drag_icon != NULL) {
		wlr_scene_node_set_position(&server->drag_icon->node, (int)floor(x), (int)floor(y));
	}
	if (server->pointer_grab && !wlr_seat_pointer_has_grab(server->seat)) {
		struct wlr_surface *grabbed = server->seat->pointer_state.focused_surface;
		if (grabbed != NULL && grabbed->mapped && lock_allows_surface(server, grabbed)) {
			double sx = x - server->pointer_origin_x, sy = y - server->pointer_origin_y;
			view_surface_coords(server->pointer_view, grabbed, x, y, &sx, &sy);
			wlr_seat_pointer_notify_motion(server->seat, time, sx, sy);
			return;
		}
		input_cancel_pointer_grab(server);
	}
	if (server->seat->pointer_state.button_count > 0 &&
			!wlr_seat_pointer_has_grab(server->seat)) {
		return;
	}

	struct wlr_surface *surface = NULL;
	double sx, sy;
	struct view *view = view_at(server, x, y, &surface, &sx, &sy);
	if (moved && server->config.focus_follows_mouse && view != NULL &&
			view != server->focused_view && !wlr_seat_pointer_has_grab(server->seat)) {
		view_focus(server, view);
	}
	if (surface == NULL || view_blocks_input(view)) {
		wlr_seat_pointer_notify_clear_focus(server->seat);
	} else {
		wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
		wlr_seat_pointer_notify_motion(server->seat, time, sx, sy);
		update_pointer_constraint(server, surface, sx, sy);
	}
}

void input_cancel_pointer_grab(struct server *server) {
	server->pointer_view = NULL;
	server->pointer_grab = false;
	wlr_seat_pointer_notify_clear_focus(server->seat);
}

static void refresh_pointer(void *data) {
	struct server *server = data;
	server->pointer_refresh = NULL;
	struct timespec now;
	if (clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
		uint32_t time = (uint32_t)((uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000);
		route_pointer(server, time, false);
		wlr_seat_pointer_notify_frame(server->seat);
	}
}

void input_refresh_pointer(struct server *server) {
	if (!server->stopping && server->pointer_refresh == NULL &&
			!wl_list_empty(&server->pointers)) {
		/* Scene buffers from a map event are visible after the commit finishes. */
		server->pointer_refresh = wl_event_loop_add_idle(
			wl_display_get_event_loop(server->display), refresh_pointer, server);
		if (server->pointer_refresh == NULL) {
			wlr_log_errno(WLR_ERROR, "Could not schedule a pointer focus update");
		}
	}
}

static void confine_fullscreen_cursor(struct server *server) {
	struct wlr_box bounds;
	struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
	if ((binding_modifiers(keyboard) & WLR_MODIFIER_LOGO) ||
			!view_fullscreen_cursor_box(server, &bounds)) {
		return;
	}
	double x = fmin(fmax(server->cursor->x, bounds.x), bounds.x + bounds.width - 1);
	double y = fmin(fmax(server->cursor->y, bounds.y), bounds.y + bounds.height - 1);
	if (x != server->cursor->x || y != server->cursor->y) {
		wlr_cursor_warp_closest(server->cursor, NULL, x, y);
	}
}

static bool locked_game_pointer(struct server *server) {
	if (server->active_constraint == NULL) {
		return false;
	}
	if (binding_modifiers(wlr_seat_get_keyboard(server->seat)) & WLR_MODIFIER_LOGO) {
		update_pointer_constraint(server, NULL, 0, 0);
		return false;
	}
	return server->active_constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED;
}

static void apply_pointer_constraint(struct server *server, double x, double y) {
	struct wlr_pointer_constraint_v1 *constraint = server->active_constraint;
	if (constraint == NULL) {
		return;
	}
	double nx = server->cursor->x, ny = server->cursor->y;
	double x1, y1, x2, y2, sx, sy;
	struct wlr_surface *surface;
	struct view *view = view_at(server, x, y, &surface, &sx, &sy);
	if (!view_surface_coords(view, constraint->surface, x, y, &x1, &y1) ||
			!view_surface_coords(view, constraint->surface, nx, ny, &x2, &y2)) {
		x1 = server->seat->pointer_state.sx;
		y1 = server->seat->pointer_state.sy;
		x2 = x1 + nx - x;
		y2 = y1 + ny - y;
	}
	if (!wlr_region_confine(&constraint->region, x1, y1, x2, y2, &sx, &sy)) {
		wlr_cursor_warp_closest(server->cursor, NULL, x, y);
		return;
	}
	if (sx != x2 || sy != y2) {
		double fraction_x = x2 == x1 ? 0 : (sx - x1) / (x2 - x1);
		double fraction_y = y2 == y1 ? 0 : (sy - y1) / (y2 - y1);
		wlr_cursor_warp_closest(server->cursor, NULL, x + (nx - x) * fraction_x, y + (ny - y) * fraction_y);
	}
}

static void handle_motion(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, motion);
	struct wlr_pointer_motion_event *event = data;
	bool captured = locked_game_pointer(server);
	if (!server->locked && pointer_has_keyboard_focus(server, server->seat->pointer_state.focused_surface) &&
			!(binding_modifiers(wlr_seat_get_keyboard(server->seat)) & WLR_MODIFIER_LOGO)) {
		wlr_relative_pointer_manager_v1_send_relative_motion(server->relative_pointer, server->seat,
			(uint64_t)event->time_msec * 1000, event->delta_x, event->delta_y,
			event->unaccel_dx, event->unaccel_dy);
	}
	/* The nested backend supplies absolute motion for the same host movement. */
	if (wlr_input_device_is_wl(&event->pointer->base)) {
		return;
	}
	wlr_idle_notifier_v1_notify_activity(server->idle_notifier, server->seat);
	if (captured) {
		return;
	}
	double x = server->cursor->x, y = server->cursor->y;
	wlr_cursor_move(server->cursor, &event->pointer->base, event->delta_x, event->delta_y);
	apply_pointer_constraint(server, x, y);
	confine_fullscreen_cursor(server);
	route_pointer(server, event->time_msec, true);
}

static void handle_absolute_motion(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, motion_absolute);
	struct wlr_pointer_motion_absolute_event *event = data;
	wlr_idle_notifier_v1_notify_activity(server->idle_notifier, server->seat);
	if (locked_game_pointer(server)) {
		return;
	}
	double x = server->cursor->x, y = server->cursor->y;
	wlr_cursor_warp_absolute(server->cursor, &event->pointer->base, event->x, event->y);
	apply_pointer_constraint(server, x, y);
	confine_fullscreen_cursor(server);
	route_pointer(server, event->time_msec, true);
}

static void handle_button(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, button);
	struct wlr_pointer_button_event *event = data;
	wlr_idle_notifier_v1_notify_activity(server->idle_notifier, server->seat);
	struct wlr_seat_pointer_state *pointer = &server->seat->pointer_state;
	if (event->state == WL_POINTER_BUTTON_STATE_PRESSED) {
		server->keyboard_monitor_selected = false;
	}

	if (server->blocked_button != 0) {
		if (event->button == server->blocked_button && event->state == WL_POINTER_BUTTON_STATE_RELEASED) {
			server->blocked_button = 0;
			view_end_drag(server, true);
			route_pointer(server, event->time_msec, false);
		}
		return;
	}

	if (event->state == WL_POINTER_BUTTON_STATE_PRESSED &&
			pointer->button_count == 0 && !wlr_seat_pointer_has_grab(server->seat)) {
		struct wlr_surface *surface = NULL;
		double sx, sy;
		struct view *view = view_at(server, server->cursor->x, server->cursor->y, &surface, &sx, &sy);
		struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
		const struct binding *binding = config_binding(&server->config, true,
			binding_modifiers(keyboard), event->button);
		if (!server->locked && binding != NULL && execute_binding(server, binding, view)) {
			server->blocked_button = event->button;
			wlr_seat_pointer_notify_clear_focus(server->seat);
			if (server->split_drag_output != NULL) {
				wlr_cursor_set_xcursor(server->cursor, server->cursor_theme,
					server->split_drag_horizontal ? "col-resize" : "row-resize");
			}
			return;
		}
		if (view_blocks_input(view)) {
			view_focus(server, view);
			server->blocked_button = event->button;
			wlr_seat_pointer_notify_clear_focus(server->seat);
			return;
		}
		if (surface != NULL) {
			wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
			layer_pointer_focus(server, surface);
			if (view != NULL) {
				view_focus(server, view);
			}
			server->pointer_origin_x = server->cursor->x - sx;
			server->pointer_origin_y = server->cursor->y - sy;
			server->pointer_view = view;
			server->pointer_grab = true;
		} else {
			wlr_seat_pointer_notify_clear_focus(server->seat);
		}
	}
	wlr_seat_pointer_notify_button(server->seat, event->time_msec, event->button, event->state);
	if (event->state == WL_POINTER_BUTTON_STATE_RELEASED && pointer->button_count == 0) {
		wlr_seat_pointer_notify_frame(server->seat);
		server->pointer_view = NULL;
		server->pointer_grab = false;
		view_end_drag(server, true);
		route_pointer(server, event->time_msec, false);
	}
}

static void handle_axis(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, axis);
	struct wlr_pointer_axis_event *event = data;
	wlr_idle_notifier_v1_notify_activity(server->idle_notifier, server->seat);
	wlr_seat_pointer_notify_axis(server->seat, event->time_msec, event->orientation,
		event->delta, event->delta_discrete, event->source, event->relative_direction);
}

static void handle_frame(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, pointer_frame);
	wlr_seat_pointer_notify_frame(server->seat);
}

static void handle_keyboard_focus(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, keyboard_focus);
	struct wlr_seat_pointer_state *pointer = &server->seat->pointer_state;
	update_pointer_constraint(server, pointer->focused_surface, pointer->sx, pointer->sy);
}

static void handle_pointer_focus(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, pointer_focus);
	struct wlr_seat_pointer_focus_change_event *event = data;
	update_pointer_constraint(server, event->new_surface, event->sx, event->sy);
	server->pointer_view = NULL;
	server->pointer_grab = false;
	wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");
}

static void handle_request_cursor(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, request_cursor);
	struct wlr_seat_pointer_request_set_cursor_event *event = data;
	if (server->seat->pointer_state.focused_client == event->seat_client &&
			wlr_seat_client_validate_event_serial(event->seat_client, event->serial)) {
		wlr_cursor_set_surface(server->cursor, event->surface, event->hotspot_x, event->hotspot_y);
	}
}

static void handle_drag_icon_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct server *server = wl_container_of(listener, server, drag_icon_destroy);
	wl_list_remove(&server->drag_icon_destroy.link);
	server->drag_icon = NULL;
}

static void handle_request_start_drag(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, request_start_drag);
	struct wlr_seat_request_start_drag_event *event = data;
	if (!server->locked && server->drag_view == NULL && server->split_drag_output == NULL &&
			wlr_seat_validate_pointer_grab_serial(server->seat, event->origin, event->serial)) {
		/* The data-device grab must route motion to drop targets instead of retaining
		 * the file manager's implicit pointer grab. */
		server->pointer_grab = false;
		server->pointer_view = NULL;
		if (server->drag_icon != NULL) { wlr_scene_node_destroy(&server->drag_icon->node); }
		if (event->drag->icon != NULL) {
			server->drag_icon = wlr_scene_drag_icon_create(server->shell_layers[3], event->drag->icon);
			if (server->drag_icon != NULL) {
				listen_for(&server->drag_icon->node.events.destroy, &server->drag_icon_destroy, handle_drag_icon_destroy);
				wlr_scene_node_set_position(&server->drag_icon->node, (int)floor(server->cursor->x), (int)floor(server->cursor->y));
			}
		}
		wlr_seat_start_pointer_drag(server->seat, event->drag, event->serial);
	} else if (event->drag->source != NULL) {
		wlr_data_source_destroy(event->drag->source);
	}
}

static void handle_request_selection(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, request_selection);
	struct wlr_seat_request_set_selection_event *event = data;
	if (!server->locked) {
		wlr_seat_set_selection(server->seat, event->source, event->serial);
	}
}

static void handle_request_primary_selection(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, request_primary_selection);
	struct wlr_seat_request_set_primary_selection_event *event = data;
	if (!server->locked) {
		wlr_seat_set_primary_selection(server->seat, event->source, event->serial);
	}
}

bool input_init(struct server *server) {
	export_cursor_settings(&server->config);
	wl_list_init(&server->keyboards);
	wl_list_init(&server->pointers);
	server->seat = wlr_seat_create(server->display, "seat0");
	server->cursor = wlr_cursor_create();
	server->cursor_theme = wlr_xcursor_manager_create(server->config.cursor_theme, server->config.cursor_size);
	if (server->seat == NULL || server->cursor == NULL || server->cursor_theme == NULL) {
		wlr_log(WLR_ERROR, "Could not create the input seat and cursor");
		return false;
	}
	server->relative_pointer = wlr_relative_pointer_manager_v1_create(server->display);
	server->pointer_constraints = wlr_pointer_constraints_v1_create(server->display);
	if (server->pointer_constraints == NULL || server->relative_pointer == NULL || wlr_primary_selection_v1_device_manager_create(server->display) == NULL) {
		wlr_log(WLR_ERROR, "Could not initialize relative pointer or primary selection");
		return false;
	}
	wlr_cursor_attach_output_layout(server->cursor, server->output_layout);
	wlr_cursor_set_xcursor(server->cursor, server->cursor_theme, "default");

	listen_for(&server->pointer_constraints->events.new_constraint, &server->new_pointer_constraint,
		handle_new_constraint);
	listen_for(&server->cursor->events.motion, &server->motion, handle_motion);
	listen_for(&server->cursor->events.motion_absolute, &server->motion_absolute, handle_absolute_motion);
	listen_for(&server->cursor->events.button, &server->button, handle_button);
	listen_for(&server->cursor->events.axis, &server->axis, handle_axis);
	listen_for(&server->cursor->events.frame, &server->pointer_frame, handle_frame);
	listen_for(&server->seat->keyboard_state.events.focus_change, &server->keyboard_focus, handle_keyboard_focus);
	listen_for(&server->seat->pointer_state.events.focus_change, &server->pointer_focus, handle_pointer_focus);
	listen_for(&server->seat->events.request_set_cursor, &server->request_cursor, handle_request_cursor);
	listen_for(&server->seat->events.request_start_drag, &server->request_start_drag, handle_request_start_drag);
	listen_for(&server->seat->events.request_set_selection, &server->request_selection, handle_request_selection);
	listen_for(&server->seat->events.request_set_primary_selection, &server->request_primary_selection,
		handle_request_primary_selection);
	listen_for(&server->backend->events.new_input, &server->new_input, handle_new_input);
	return true;
}

void input_finish(struct server *server) {
	if (server->pointer_refresh != NULL) {
		wl_event_source_remove(server->pointer_refresh);
	}
	if (server->motion.notify != NULL) {
		wl_list_remove(&server->new_pointer_constraint.link);
		update_pointer_constraint(server, NULL, 0, 0);
		wl_list_remove(&server->motion.link);
		wl_list_remove(&server->motion_absolute.link);
		wl_list_remove(&server->button.link);
		wl_list_remove(&server->axis.link);
		wl_list_remove(&server->pointer_frame.link);
		wl_list_remove(&server->pointer_focus.link);
		wl_list_remove(&server->keyboard_focus.link);
		wl_list_remove(&server->request_cursor.link);
		wl_list_remove(&server->request_start_drag.link);
		wl_list_remove(&server->request_selection.link);
		wl_list_remove(&server->request_primary_selection.link);
	}
	if (server->cursor != NULL) {
		wlr_cursor_destroy(server->cursor);
	}
	if (server->cursor_theme != NULL) {
		wlr_xcursor_manager_destroy(server->cursor_theme);
	}
}
