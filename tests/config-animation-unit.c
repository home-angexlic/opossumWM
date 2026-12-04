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
	load(&config, "[decoration]\ngradient='horizontal'\nactive_border_colors=['#ff0000','#00ff00','#0000ff']\n");
	assert(config.effects.active_border_colors_count == 3);
	assert(config.effects.active_border_colors[1][1] == 1.0f);
	config_finish(&config);
	load(&config,
		"[general]\ngaps_inner_x=5\ngaps_inner_y=12\ngaps_outer_x=15\ngaps_outer_y=20\ncursor_size=32\ncursor_theme='Adwaita'\nnew_is_master=true\n"
		"[keyboard]\nnumlock=true\n"
		"[decoration]\nshadow_offset_x=3\nshadow_offset_y=7\nshadow_only_floating=false\n"
		"[animations.window]\nzoom_ratio=0.6\ninitial_opacity=0.4\nend_opacity=0.1\nopacity_easing=[0.2,0.0,0.4,1.0]\n");
	assert(config.gaps_inner_x == 5 && config.gaps_inner_y == 12 && config.cursor_size == 32);
	assert(config.keyboard.numlock && config.new_is_master && config.effects.shadow_offset_y == 7);
	value = config_animation(&config, "foot", "Terminal", false, ANIM_OPEN);
	assert(value.zoom_ratio == 0.6 && value.initial_opacity == 0.4 && value.opacity_custom);
	const struct binding *volume = config_binding(&config, false, 0,
		xkb_keysym_from_name("XF86AudioRaiseVolume", XKB_KEYSYM_NO_FLAGS));
	assert(volume != NULL && volume->action == BIND_EXEC && volume->command != NULL);
	config_finish(&config);
	load(&config, "[animations]\nduration_ms=900\nspeed=2\neasing='bounce'\n[animations.window]\nstyle='pop'\n");
	value = config.effects.animations[ANIM_WORKSPACE];
	assert(value.style == STYLE_WORKSPACE_PUSH && value.duration_ms == 320 && value.curve == CURVE_EASE_IN_OUT);
	config_finish(&config);
	load(&config, "[animations.workspace]\nstyle='workspace-lift'\nduration_ms=420\n");
	assert(config.effects.animations[ANIM_WORKSPACE].style == STYLE_WORKSPACE_LIFT);
	assert(config.effects.animations[ANIM_WORKSPACE].duration_ms == 420);
	config_finish(&config);
	load(&config, "[outputs.'DP-2']\nscale=1.0\nx=0\ny=0\n[outputs.'HDMI-A-1']\nmode='preferred'\n");
	assert(!config.outputs[0].mode_set && config.outputs[1].mode_set);
	config_finish(&config);
	load(&config, "[outputs.'DP-2']\nmode='1920x1080@165.003'\n");
	assert(config.outputs[0].mode_set && config.outputs[0].refresh_mhz == 165003);
	config_finish(&config);
	return 0;
}
