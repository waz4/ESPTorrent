#include "display.h"

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <esp_heap_caps.h>

#include "../pin_config.h"

namespace display {

// QSPI clock. 40 MHz is Arduino_GFX's default for the ESP32 QSPI bus, which
// is what Waveshare's examples run at (they call gfx->begin() with no speed).
static constexpr int32_t QSPI_HZ = 40000000;

// Partial render buffers: 56 lines each (1/8 of the screen), two of them, in
// internal DMA-capable RAM. 56 is even, so a rounded area always fits.
static constexpr int32_t BUF_LINES = 56;
static constexpr uint32_t BUF_BYTES = WIDTH * BUF_LINES * 2;

static Arduino_DataBus *bus = nullptr;
static Arduino_SH8601 *panel = nullptr;
static lv_display_t *disp = nullptr;

static Stats stats = {};
static uint32_t refr_start_us = 0;

// The SH8601 only accepts windows that start on an even column and row and
// have an even width and height: x1 and y1 even, x2 and y2 odd.
static void rounder_cb(lv_event_t *e) {
  lv_area_t *a = (lv_area_t *)lv_event_get_param(e);
  a->x1 &= ~1;
  a->y1 &= ~1;
  a->x2 |= 1;
  a->y2 |= 1;
}

static void refr_start_cb(lv_event_t *e) {
  (void)e;
  refr_start_us = micros();
}

// LVGL renders in RGB565_SWAPPED (big-endian), which is the byte order the
// panel takes, so the buffer goes out as raw bytes with no conversion pass.
static void flush_cb(lv_display_t *d, const lv_area_t *area, uint8_t *px_map) {
  const uint32_t t0 = micros();
  const int32_t w = lv_area_get_width(area);
  const int32_t h = lv_area_get_height(area);
  panel->draw16bitBeRGBBitmap(area->x1, area->y1, (uint16_t *)px_map, w, h);
  const uint32_t t1 = micros();

  stats.flushes++;
  stats.pixels += (uint32_t)(w * h);
  stats.flush_us += t1 - t0;
  if (lv_display_flush_is_last(d)) {
    const uint32_t f = t1 - refr_start_us;
    stats.frames++;
    stats.frame_us += f;
    if (f > stats.frame_us_max) stats.frame_us_max = f;
  }
  lv_display_flush_ready(d);
}

bool begin() {
  // Waveshare's display objects, unchanged (same as their V1 examples).
  bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
  panel = new Arduino_SH8601(bus, GFX_NOT_DEFINED, 0, LCD_WIDTH, LCD_HEIGHT);
  if (!panel->begin(QSPI_HZ)) {
    Serial.println("[display] SH8601 begin failed");
    return false;
  }
  panel->fillScreen(0x0000);

  void *buf1 = heap_caps_aligned_alloc(4, BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  void *buf2 = heap_caps_aligned_alloc(4, BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!buf1 || !buf2) {
    Serial.println("[display] no internal DMA RAM for the render buffers");
    return false;
  }

  disp = lv_display_create(WIDTH, HEIGHT);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);
  lv_display_set_buffers(disp, buf1, buf2, BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(disp, flush_cb);
  lv_display_add_event_cb(disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, nullptr);
  lv_display_add_event_cb(disp, refr_start_cb, LV_EVENT_REFR_START, nullptr);

  Serial.printf("[display] SH8601 %dx%d, QSPI %d MHz, 2 x %u B buffers (%d lines)\n",
                (int)WIDTH, (int)HEIGHT, (int)(QSPI_HZ / 1000000), (unsigned)BUF_BYTES,
                (int)BUF_LINES);
  return true;
}

void set_brightness(uint8_t level) {
  if (panel) panel->setBrightness(level);
}

lv_display_t *lv() { return disp; }

Stats take_stats() {
  Stats s = stats;
  stats = {};
  return s;
}

}  // namespace display
