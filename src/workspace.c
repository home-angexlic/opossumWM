/* SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_ext_workspace_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/util/log.h>
#include "output.h"

static void handle_commit(struct wl_listener *listener, void *data) {
	struct server *server = wl_container_of(listener, server, workspace_commit);
	struct wlr_ext_workspace_v1_commit_event *event = data;
	struct output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->workspace_group == NULL) {
			continue;
		}
		struct wlr_ext_workspace_v1_request *request;
		wl_list_for_each_reverse(request, event->requests, link) {
			if (request->type != WLR_EXT_WORKSPACE_V1_REQUEST_ACTIVATE ||
					request->activate.workspace == NULL ||
					request->activate.workspace->group != output->workspace_group) {
				continue;
			}
			for (unsigned int i = 0; i < WORKSPACE_COUNT; ++i) {
				if (output->workspaces[i].handle == request->activate.workspace) {
					view_switch_workspace(output, i, false);
					break;
				}
			}
			break;
		}
	}
}

void workspace_update_active(struct output *output) {
	if (output->workspace_group == NULL) {
		return;
	}
	for (unsigned int i = 0; i < WORKSPACE_COUNT; ++i) {
		wlr_ext_workspace_handle_v1_set_active(output->workspaces[i].handle, i == output->workspace);
	}
}

void workspace_output_added(struct output *output) {
	struct server *server = output->server;
	for (unsigned int i = 0; i < WORKSPACE_COUNT; ++i) {
		output->workspaces[i].layout = server->config.layouts[i];
		output->workspaces[i].split = server->config.layouts[i] == LAYOUT_MASTER ? 5500 : SPLIT_HALF;
		output->workspaces[i].master_count = server->config.master_count;
	}

	struct wlr_ext_workspace_manager_v1 *manager = server->workspace_manager;
	output->workspace_group = wlr_ext_workspace_group_handle_v1_create(manager, 0);
	if (output->workspace_group == NULL) {
		wlr_log(WLR_ERROR, "Could not create workspace group");
		return;
	}
	wlr_ext_workspace_group_handle_v1_output_enter(output->workspace_group, output->device);
	char name[12];
	size_t id_size = strlen(output->device->name) + 1 + sizeof(name);
	char *id = malloc(id_size);
	if (id == NULL) {
		wlr_log_errno(WLR_ERROR, "Could not allocate workspace ID");
		workspace_output_removed(output);
		return;
	}
	for (unsigned int i = 0; i < WORKSPACE_COUNT; ++i) {
		snprintf(name, sizeof(name), "%u", i + 1);
		snprintf(id, id_size, "%s:%s", output->device->name, name);
		struct wlr_ext_workspace_handle_v1 *handle = wlr_ext_workspace_handle_v1_create(manager, id,
			EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE);
		if (handle == NULL) {
			wlr_log(WLR_ERROR, "Could not create workspace handle");
			workspace_output_removed(output);
			break;
		}
		output->workspaces[i].handle = handle;
		wlr_ext_workspace_handle_v1_set_name(handle, name);
		wlr_ext_workspace_handle_v1_set_group(handle, output->workspace_group);
		uint32_t coords[] = {i};
		wlr_ext_workspace_handle_v1_set_coordinates(handle, coords, 1);
	}
	free(id);
	workspace_update_active(output);
}

void workspace_output_removed(struct output *output) {
	if (output->workspace_group == NULL) {
		return;
	}
	for (unsigned int i = 0; i < WORKSPACE_COUNT; ++i) {
		struct workspace *workspace = &output->workspaces[i];
		if (workspace->handle != NULL) {
			wlr_ext_workspace_handle_v1_destroy(workspace->handle);
			workspace->handle = NULL;
		}
	}
	wlr_ext_workspace_group_handle_v1_destroy(output->workspace_group);
	output->workspace_group = NULL;
}

bool workspaces_init(struct server *server) {
	server->workspace_manager = wlr_ext_workspace_manager_v1_create(server->display, 1);
	if (server->workspace_manager == NULL) {
		return false;
	}
	listen_for(&server->workspace_manager->events.commit, &server->workspace_commit, handle_commit);
	return true;
}

void workspaces_finish(struct server *server) {
	if (server->workspace_commit.notify != NULL) {
		wl_list_remove(&server->workspace_commit.link);
	}
}
