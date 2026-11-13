// Screen changes: the new screen fades in over the old one in 170 ms, the same
// look as LVGL's LV_SCREEN_LOAD_ANIM_FADE_IN, pixel for pixel.
#pragma once
#include <lvgl.h>

namespace ui {
// Loads scr in place of the active screen, which is deleted, and fades to it.
// Returns once the fade is over (touch waits meanwhile, as with LVGL's fade).
void fade_to(lv_obj_t *scr);

// What the last fade took, for the bring-up probe.
struct FadeStats {
  uint32_t count;       // fades so far
  uint32_t old_us;      // the old screen drawn into its picture
  uint32_t new_us;      // the new screen drawn into its picture
  uint32_t compare_us;  // finding where they differ
  uint32_t fade_us;     // the fade itself, until the last frame reached the panel
  int frames, windows, area_pct;
  uint32_t last_mix;    // the last frame's opacity, in LVGL's 32 steps (32: the new screen)
};
const FadeStats &fade_stats();

// Bring-up: the next fade stops after stop_after frames (0: it runs to the
// end), and its last frame is also copied into mirror, laid over the old
// picture: what the panel shows. The pictures are 0 the old screen, 1 the new.
struct FadeTest {
  int stop_after;
  uint8_t *mirror;
};
extern FadeTest fade_test;
const uint8_t *fade_picture(int i);
}  // namespace ui
