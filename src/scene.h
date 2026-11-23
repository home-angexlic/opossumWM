/* SPDX-License-Identifier: MIT */
#ifndef OPOSSUMWM_SCENE_H
#define OPOSSUMWM_SCENE_H

/* SceneFX and wlroots export the same scene symbols with different struct ABIs. */
#ifdef OPOSSUMWM_SCENEFX
#include <scenefx/types/wlr_scene.h>
#else
#include <wlr/types/wlr_scene.h>
#endif

#endif
