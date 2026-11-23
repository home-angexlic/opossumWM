/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_DESKTOP_H
#define OPOSSUMWM_DESKTOP_H

#include <stdbool.h>

struct config;

bool desktop_on_vt(void);
bool desktop_terminal(const struct config *config, bool replace);
bool desktop_launcher(const struct config *config, bool replace);
bool desktop_has_xwayland(void);
bool desktop_start(const struct config *config, bool nested);
bool desktop_doctor(const char *config_path, const struct config *config);

#endif
