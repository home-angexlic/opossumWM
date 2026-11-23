/* SPDX-License-Identifier: MIT */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "config.h"

static void load(struct config *config, const char *text) {
	char path[] = "/tmp/opossum-config-unit-XXXXXX";
	int fd = mkstemp(path);
	assert(fd >= 0);
	FILE *file = fdopen(fd, "w");
	assert(file != NULL && fputs(text, file) >= 0 && fclose(file) == 0);
	bool ok = config_load(config, path, false);
	unlink(path);
	assert(ok);
}
int main(void) {
	struct config config;
	load(&config,
		"[animations.window]\nstyle='fade'\nduration_ms=300\neasing=[0.16,1.0,0.3,1.0]\n"
		"[animations.window_close]\neasing='spring'\ndamping=12\n"
		"[animations.dialog_open]\nstyle='pop'\nduration_ms=180\n"
		"[[rules]]\napp_id='foot'\n[rules.animations.window_close]\nduration_ms=600\n"
		"[[rules]]\napp_id='common'\n[rules.animations]\nduration_ms=200\n"
		"[[rules]]\napp_id='game'\n[rules.animations]\nenabled=false\n"
		"[[rules]]\napp_id='game'\ntitle='launcher'\n[rules.animations.window_open]\nduration_ms=400\n");
	struct animation_settings value = config_animation(&config, "foot", "Terminal", false, ANIM_OPEN);
	assert(value.style == STYLE_FADE && value.duration_ms == 300 && value.curve == CURVE_BEZIER);
	assert(fabs(value.bezier[0] - 0.16) < 0.00001);
	value = config_animation(&config, "foot", "Terminal", false, ANIM_CLOSE);
	assert(value.duration_ms == 600 && value.style == STYLE_FADE && value.curve == CURVE_SPRING && value.damping == 12);
	value = config_animation(&config, "foot", "Settings", true, ANIM_OPEN);
	assert(value.style == STYLE_POP && value.duration_ms == 180);
	value = config_animation(&config, "common", "Settings", true, ANIM_OPEN);
	assert(value.style == STYLE_POP && value.duration_ms == 200);
	value = config_animation(&config, "game", "Main", false, ANIM_OPEN);
	assert(value.duration_ms == 0);
	value = config_animation(&config, "game", "Settings", true, ANIM_OPEN);
	assert(value.duration_ms == 0);
	value = config_animation(&config, "game", "launcher", false, ANIM_OPEN);
	assert(value.duration_ms == 400);
	value = config_animation(&config, "game", "launcher", false, ANIM_CLOSE);
	assert(value.duration_ms == 0);
	value = config_animation(&config, "game", "Main", false, ANIM_WORKSPACE);
	assert(value.duration_ms == config.effects.animations[ANIM_WORKSPACE].duration_ms);
	struct effect_overrides overrides = {.fields = OVERRIDE_DURATION, .duration_ms = 0};
	config_apply_overrides(&config, &overrides);
	value = config_animation(&config, "game", "launcher", false, ANIM_OPEN);
	assert(value.duration_ms == 0);
	config_finish(&config);
	return 0;
}
