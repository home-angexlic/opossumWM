/* SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <wlr/types/wlr_ext_workspace_v1.h>
#include "server.h"

static void handle_commit(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, workspace_commit);
	struct wlr_ext_workspace_v1_commit_event *event = data;
	unsigned int index = server->workspace;
	struct wlr_ext_workspace_v1_request *request;
	wl_list_for_each(request, event->requests, link) {
		if (request->type != WLR_EXT_WORKSPACE_V1_REQUEST_ACTIVATE || request->activate.workspace == NULL) {
			continue;
		}
		for (unsigned int i = 0; i < WORKSPACE_COUNT; ++i) {
			if (server->workspaces[i].handle == request->activate.workspace) {
				index = i;
				break;
			}
		}
	}
	view_switch_workspace(server, index);
}

void workspace_update_active(struct server *server) {
	for (unsigned int i = 0; i < WORKSPACE_COUNT; ++i) {
		wlr_ext_workspace_handle_v1_set_active(server->workspaces[i].handle, i == server->workspace);
	}
}

void workspace_output_added(struct server *server, struct wlr_output *output) {
	if (server->workspace_group != NULL) {
		wlr_ext_workspace_group_handle_v1_output_enter(server->workspace_group, output);
	}
}

void workspace_output_removed(struct server *server, struct wlr_output *output) {
	if (server->workspace_group != NULL) {
		wlr_ext_workspace_group_handle_v1_output_leave(server->workspace_group, output);
	}
}

bool workspaces_init(struct server *server) {
	struct wlr_ext_workspace_manager_v1 *manager = wlr_ext_workspace_manager_v1_create(server->display, 1);
	if (manager == NULL) {
		return false;
	}
	server->workspace_group = wlr_ext_workspace_group_handle_v1_create(manager, 0);
	if (server->workspace_group == NULL) {
		return false;
	}
	for (unsigned int i = 0; i < WORKSPACE_COUNT; ++i) {
		char name[12];
		snprintf(name, sizeof(name), "%u", i + 1);
		struct wlr_ext_workspace_handle_v1 *handle = wlr_ext_workspace_handle_v1_create(manager, name,
			EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE);
		if (handle == NULL) {
			return false;
		}
		server->workspaces[i].handle = handle;
		wlr_ext_workspace_handle_v1_set_name(handle, name);
		wlr_ext_workspace_handle_v1_set_group(handle, server->workspace_group);
		uint32_t coords[] = {i};
		wlr_ext_workspace_handle_v1_set_coordinates(handle, coords, 1);
	}
	workspace_update_active(server);
	listen_for(&manager->events.commit, &server->workspace_commit, handle_commit);
	return true;
}

void workspaces_finish(struct server *server) {
	if (server->workspace_commit.notify != NULL) {
		wl_list_remove(&server->workspace_commit.link);
	}
}
