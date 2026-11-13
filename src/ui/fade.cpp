// The fade between screens.
//
// LVGL's own FADE_IN draws the old screen and the new one, the new one into a
// separate layer, on every frame of the fade: 70 to 80 ms a frame here, so a
// 170 ms fade got about 3 frames. Here each screen is drawn once, into a
// picture in PSRAM, and every frame of the fade is the two pictures mixed and
// sent, which LVGL takes no part in.
//
// The mix is LVGL's own (lv_color_16_16_mix_inlined: the opacity rounded to
// 32 steps, the three channels mixed in one go), with the opacity going from 0
// to 255 in 170 ms, linear, as FADE_IN's animation does, so a frame is what
// FADE_IN would show at that moment, pixel for pixel. Where the two screens
// have the same pixel the mix is that pixel at every opacity, so only windows
// around the differences are mixed and sent.
#include "fade.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include "../hal/display.h"

namespace ui {

static constexpr uint32_t FADE_MS = 170;
static constexpr int32_t W = display::WIDTH, H = display::HEIGHT;
static constexpr size_t BYTES = (size_t)W * H * 2;
static constexpr int32_t BAND = 16;  // rows; even, so windows start and end where the panel wants
static constexpr int MAX_WINDOWS = H / BAND;

// Kept for good once allocated (2 x 322 KB of the 8 MB PSRAM): 0 is the old
// screen, 1 the new one. Pixels are in the panel's byte order, two to a word.
static uint8_t *pics[2] = {nullptr, nullptr};
static FadeStats stats = {};
FadeTest fade_test = {};

const FadeStats &fade_stats() { return stats; }
const uint8_t *fade_picture(int i) { return pics[i]; }

static bool buffers() {
  for (auto &p : pics)
    if (!p) p = (uint8_t *)heap_caps_aligned_alloc(64, BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return pics[0] && pics[1];
}

// The windows that hold every pixel where the two pictures differ: one per
// band of rows, from the first to the last differing pixel pair, with a band
// joined to the one above when that adds little. Returns how many.
static int differences(lv_area_t *out) {
  const uint32_t *a = (const uint32_t *)pics[0], *b = (const uint32_t *)pics[1];
  constexpr int32_t WORDS = W / 2;  // two pixels a word, so x starts even and ends odd
  int n = 0;
  for (int32_t y0 = 0; y0 < H; y0 += BAND) {
    int32_t lo = WORDS, hi = -1;
    for (int32_t y = y0; y < y0 + BAND; y++) {
      const uint32_t *ra = a + y * WORDS, *rb = b + y * WORDS;
      int32_t i = 0;
      while (i < lo && ra[i] == rb[i]) i++;
      if (i == WORDS) continue;  // the whole row is the same
      if (i < lo) lo = i;
      int32_t j = WORDS - 1;
      while (j > hi && ra[j] == rb[j]) j--;
      if (j > hi) hi = j;
    }
    if (hi < 0) continue;
    lv_area_t r = {2 * lo, y0, 2 * hi + 1, y0 + BAND - 1};
    if (n > 0 && out[n - 1].y2 == y0 - 1) {
      lv_area_t &p = out[n - 1];
      lv_area_t u = {LV_MIN(p.x1, r.x1), p.y1, LV_MAX(p.x2, r.x2), r.y2};
      const uint32_t sum = lv_area_get_size(&p) + lv_area_get_size(&r);
      if (lv_area_get_size(&u) <= sum + sum / 8) {
        p = u;
        continue;
      }
    }
    out[n++] = r;
  }
  return n;
}

static inline uint32_t swap16(uint32_t c) { return ((c >> 8) | (c << 8)) & 0xFFFF; }

// lv_color_16_16_mix_inlined, on pixels in RGB565's own byte order.
static inline uint32_t mix(uint32_t fg, uint32_t bg, uint32_t mix5) {
  if (fg == bg) return fg;
  const uint32_t b = (bg | (bg << 16)) & 0x7E0F81F;
  const uint32_t f = (fg | (fg << 16)) & 0x7E0F81F;
  const uint32_t r = ((((f - b) * mix5) >> 5) + b) & 0x7E0F81F;
  return ((r >> 16) | r) & 0xFFFF;
}

// Two pixels in the panel's byte order, as LVGL blends them: swapped to
// RGB565, mixed, swapped back.
static inline uint32_t mix2(uint32_t fg, uint32_t bg, uint32_t mix5) {
  const uint32_t lo = swap16(mix(swap16(fg & 0xFFFF), swap16(bg & 0xFFFF), mix5));
  const uint32_t hi = swap16(mix(swap16(fg >> 16), swap16(bg >> 16), mix5));
  return lo | (hi << 16);
}

static void IRAM_ATTR fill(uint8_t *dst, const lv_area_t &p, void *ctx) {
  const uint32_t mix5 = *(const uint32_t *)ctx;
  const int32_t words = lv_area_get_width(&p) / 2;
  uint32_t *out = (uint32_t *)dst;
  for (int32_t y = p.y1; y <= p.y2; y++) {
    const uint32_t *ra = (const uint32_t *)(pics[0] + (y * W + p.x1) * 2);
    const uint32_t *rb = (const uint32_t *)(pics[1] + (y * W + p.x1) * 2);
    uint32_t la = 0, lb = 0, lr = 0;  // the last pair mixed: flat areas mix once
    for (int32_t i = 0; i < words; i++) {
      const uint32_t wa = ra[i], wb = rb[i];
      if (wa == wb) {
        out[i] = wa;
        continue;
      }
      if (wa != la || wb != lb) {
        la = wa;
        lb = wb;
        lr = mix2(wb, wa, mix5);
      }
      out[i] = lr;
    }
    out += words;
  }
}

void fade_to(lv_obj_t *scr) {
  lv_obj_t *old = lv_screen_active();
  if (!old || !buffers()) {
    lv_screen_load_anim(scr, LV_SCREEN_LOAD_ANIM_NONE, 0, 0, true);
    return;
  }
  lv_display_t *disp = display::lv();

  // The old picture must be what the panel shows, so anything still waiting to
  // be drawn on the old screen goes out first.
  lv_refr_now(disp);
  const uint32_t t0 = micros();
  display::render_offscreen(pics[0]);
  const uint32_t t1 = micros();
  lv_screen_load(scr);
  lv_obj_delete(old);
  display::render_offscreen(pics[1]);  // also leaves nothing for LVGL to redraw after the fade
  const uint32_t t2 = micros();
  lv_area_t win[MAX_WINDOWS];
  const int n = differences(win);
  const uint32_t t3 = micros();

  // Frames go out as fast as the panel takes them, each at the opacity the
  // animation has reached when it starts. A frame that would round to the same
  // 32nd as the last one looks the same and is skipped.
  int frames = 0;
  uint32_t shown = 0;  // the 32nd on the panel: 0 the old screen, 32 the new one
  if (n == 0) shown = 32;
  const uint32_t start = millis();
  while (shown < 32) {
    const uint32_t e = millis() - start;
    const uint32_t opa = e >= FADE_MS ? 255 : e * 255 / FADE_MS;
    uint32_t mix5 = (opa + 4) >> 3;
    if (mix5 == shown) continue;
    const bool stop = fade_test.stop_after && frames + 1 == fade_test.stop_after;
    if (fade_test.mirror && (stop || mix5 == 32)) {
      display::wait_sent();
      memcpy(fade_test.mirror, pics[0], BYTES);
      display::mirror(fade_test.mirror);
    }
    display::send_frame(win, n, fill, &mix5);
    shown = mix5;
    frames++;
    if (stop) break;
  }
  display::wait_sent();
  display::mirror(nullptr);
  fade_test = {};
  stats.last_mix = shown;
  const uint32_t t4 = micros();

  uint32_t area = 0;
  for (int i = 0; i < n; i++) area += lv_area_get_size(&win[i]);
  stats.count++;
  stats.old_us = t1 - t0;
  stats.new_us = t2 - t1;
  stats.compare_us = t3 - t2;
  stats.fade_us = t4 - t3;
  stats.frames = frames;
  stats.windows = n;
  stats.area_pct = (int)(area * 100 / (W * H));
}

}  // namespace ui
