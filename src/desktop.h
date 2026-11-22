/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_DESKTOP_H
#define OPOSSUMWM_DESKTOP_H

#include <stdbool.h>

struct config;

bool desktop_on_vt(void);
bool desktop_terminal(bool replace);
bool desktop_launcher(bool replace);
bool desktop_window_overview(void);
bool desktop_has_xwayland(void);
bool desktop_start(bool nested);
bool desktop_doctor(const char *config_path, const struct config *config);

#endif
