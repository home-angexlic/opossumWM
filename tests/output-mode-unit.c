/* SPDX-License-Identifier: MIT */
#undef NDEBUG
#include <assert.h>
#include <wlr/types/wlr_output.h>
#include "output.h"
#include "scene.h"
static bool render_ok = true, test_ok = true, commit_ok = true;
static int rendered, tested, committed, scheduled;
bool __wrap_wlr_scene_output_build_state(struct wlr_scene_output *scene,
 struct wlr_output_state *state, const struct wlr_scene_output_state_options *options) {
 (void)scene; (void)options; rendered++;
 if (render_ok) state->committed |= WLR_OUTPUT_STATE_BUFFER;
 return render_ok;
}
bool __wrap_wlr_output_test_state(struct wlr_output *device, const struct wlr_output_state *state) {
 (void)device; tested++; assert(state->committed & WLR_OUTPUT_STATE_BUFFER); return test_ok;
}
bool __wrap_wlr_output_commit_state(struct wlr_output *device, const struct wlr_output_state *state) {
 committed++;
 assert(state->committed & WLR_OUTPUT_STATE_BUFFER);
 if (commit_ok && (state->committed & WLR_OUTPUT_STATE_MODE)) {
  device->current_mode = state->mode; device->refresh = state->mode->refresh;
 }
 return commit_ok;
}
void __wrap_wlr_output_schedule_frame(struct wlr_output *device) { (void)device; scheduled++; }
int main(void) {
 struct wlr_output_mode low = {.width=1920,.height=1080,.refresh=60000,.preferred=true};
 struct wlr_output_mode high = {.width=1920,.height=1080,.refresh=165003};
 struct wlr_output device = {.name="DP-2",.enabled=true,.width=1920,.height=1080,.refresh=165003,.scale=1,.current_mode=&high};
 wl_list_init(&device.modes); wl_list_insert(&device.modes,&low.link); wl_list_insert(&low.link,&high.link);
 struct wlr_scene_output scene = {0};
 wlr_damage_ring_init(&scene.damage_ring);
 struct output output = {.device=&device,.scene_output=&scene};
 struct output_rule omitted = {0}, preferred = {.mode_set=true};
 struct output_rule wanted = {.mode_set=true,.width=1920,.height=1080,.refresh_mhz=165003};
 assert(output_configured_mode(&device,&wanted) == &high);
 struct output_rule rounded = wanted; rounded.refresh_mhz=165000; rounded.refresh_rounded=true;
 assert(output_configured_mode(&device,&rounded) == &high);
 rounded.refresh_rounded=false;
 assert(output_configured_mode(&device,&rounded) == NULL);
 // Reproduces old regression: omitting/removing mode must not replace 165Hz with preferred 60Hz.
 output_reload_mode_and_scale(&output,&wanted,&omitted);
 assert(device.current_mode==&high && !rendered && !committed);
 output_reload_mode_and_scale(&output,&omitted,&preferred);
 assert(device.current_mode==&low && rendered==1 && tested==1 && committed==1 && scheduled==1);
 // Every failed transaction preserves the existing working mode.
 render_ok=false;
 output_reload_mode_and_scale(&output,&preferred,&wanted);
 assert(device.current_mode==&low && tested==1 && committed==1);
 render_ok=true; test_ok=false;
 output_reload_mode_and_scale(&output,&preferred,&wanted);
 assert(device.current_mode==&low && tested==2 && committed==1);
 test_ok=true; commit_ok=false;
 output_reload_mode_and_scale(&output,&preferred,&wanted);
 assert(device.current_mode==&low && committed==2);
 commit_ok=true;
 output_reload_mode_and_scale(&output,&preferred,&wanted);
 assert(device.current_mode==&high && committed==3 && scheduled==5);
 wlr_damage_ring_finish(&scene.damage_ring);
 return 0;
}
