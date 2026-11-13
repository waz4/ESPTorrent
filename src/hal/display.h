// The SH8601 AMOLED panel (368x448, QSPI) driven by Arduino_GFX, registered as
// an LVGL 9 display with partial refresh in RGB565.
#pragma once

#include <lvgl.h>
#include <stdint.h>

namespace display {

constexpr int32_t WIDTH = 368;
constexpr int32_t HEIGHT = 448;

// Starts the panel and creates the LVGL display. Call after board::begin()
// (the panel is held in reset by the expander until then) and after lv_init().
bool begin();

// Panel brightness, 0 to 255 (SH8601 register 0x51).
void set_brightness(uint8_t level);

lv_display_t *lv();

// Counters since the last call, for the serial stats line.
struct Stats {
  uint32_t frames;      // refresh cycles that drew something
  uint32_t flushes;     // flush calls (a frame is one or more)
  uint32_t pixels;      // pixels sent to the panel
  uint32_t flush_us;    // time spent sending them
  uint32_t frame_us;    // time from refresh start to last flush, summed over frames
  uint32_t frame_us_max;
};
Stats take_stats();

}  // namespace display
