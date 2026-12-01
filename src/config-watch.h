/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_CONFIG_WATCH_H
#define OPOSSUMWM_CONFIG_WATCH_H
struct server;
void config_watch_refresh(struct server *server);
void config_watch_finish(struct server *server);
#endif
