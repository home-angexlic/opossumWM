/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>
#include <wlr/util/log.h>
#include "config-watch.h"
#include "server.h"

struct config_watch {
	struct server *server;
	int fd;
	struct wl_event_source *source, *timer;
	struct { int wd; char *name; } files[17];
	size_t count;
};

static int reload_saved(void *data) {
	struct config_watch *watch = data;
	/* An editor may briefly remove the file before replacing it. Keep the
	 * running configuration, rather than loading optional built-in defaults. */
	if (access(watch->server->config_path, F_OK) == 0) {
		server_reload_config(watch->server);
	}
	return 0;
}

static int changed(int fd, uint32_t mask, void *data) {
	(void)mask;
	struct config_watch *watch = data;
	union { struct inotify_event align; char bytes[8192]; } buffer;
	bool dirty = false;
	ssize_t size;
	while ((size = read(fd, buffer.bytes, sizeof(buffer.bytes))) > 0) {
		for (size_t offset = 0; offset < (size_t)size;) {
			struct inotify_event *event = (void *)(buffer.bytes + offset);
			if (event->mask & IN_Q_OVERFLOW) dirty = true;
			for (size_t i = 0; i < watch->count; ++i) {
				if (event->wd == watch->files[i].wd && event->len &&
						strcmp(event->name, watch->files[i].name) == 0) dirty = true;
			}
			offset += sizeof(*event) + event->len;
		}
	}
	if (dirty) wl_event_source_timer_update(watch->timer, 150);
	return 0;
}

void config_watch_finish(struct server *server) {
	struct config_watch *watch = server->config_watch;
	if (watch == NULL) return;
	if (watch->source) wl_event_source_remove(watch->source);
	if (watch->timer) wl_event_source_remove(watch->timer);
	if (watch->fd >= 0) close(watch->fd);
	for (size_t i = 0; i < watch->count; ++i) free(watch->files[i].name);
	free(watch);
	server->config_watch = NULL;
}

void config_watch_refresh(struct server *server) {
	/* Keep the callback's timer alive across a reload; replace only directory
	 * subscriptions. Directory watches survive atomic editor rename saves. */
	struct config_watch *watch = server->config_watch;
	if (!server->config.reload_on_save || server->config_path == NULL) {
		config_watch_finish(server);
		return;
	}
	if (watch == NULL) {
		watch = calloc(1, sizeof(*watch));
		if (watch == NULL) return;
		server->config_watch = watch;
		watch->server = server;
		watch->fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
		struct wl_event_loop *loop = wl_display_get_event_loop(server->display);
		if (watch->fd >= 0) {
			watch->source = wl_event_loop_add_fd(loop, watch->fd, WL_EVENT_READABLE, changed, watch);
			watch->timer = wl_event_loop_add_timer(loop, reload_saved, watch);
		}
		if (watch->source == NULL || watch->timer == NULL) {
			wlr_log(WLR_ERROR, "Could not watch configuration; use Super+Shift+R to reload");
			config_watch_finish(server);
			return;
		}
	}
	for (size_t i = 0; i < watch->count; ++i) {
		inotify_rm_watch(watch->fd, watch->files[i].wd);
		free(watch->files[i].name);
	}
	watch->count = 0;
	for (size_t i = 0; i < server->config.file_count; ++i) {
		char *path = strdup(server->config.files[i]);
		if (path == NULL) continue;
		char *slash = strrchr(path, '/');
		char *name = strdup(slash ? slash + 1 : path);
		if (slash) *slash = '\0';
		int wd = inotify_add_watch(watch->fd, slash ? (*path ? path : "/") : ".",
			IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_MOVED_FROM);
		free(path);
		if (wd < 0 || name == NULL) {
			free(name);
			wlr_log(WLR_ERROR, "Could not watch configuration file %s", server->config.files[i]);
			continue;
		}
		watch->files[watch->count].wd = wd;
		watch->files[watch->count++].name = name;
	}
}
