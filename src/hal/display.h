// The SH8601 AMOLED panel (368x448, QSPI) driven by Arduino_GFX, registered as
// an LVGL 9 display with partial refresh in RGB565.
#pragma once

#include <lvgl.h>
#include <stdint.h>

namespace display {

#ifdef BOARD_LCD349
// Waveshare ESP32-S3-Touch-LCD-3.49: AXS15231B IPS, 172x640, used upright.
constexpr int32_t WIDTH = 172;
constexpr int32_t HEIGHT = 640;
#else
constexpr int32_t WIDTH = 368;
constexpr int32_t HEIGHT = 448;
#endif

// Starts the panel and creates the LVGL display. Call after board::begin()
// (the panel is held in reset by the expander until then) and after lv_init().
bool begin();

// Panel brightness, 0 to 255 (SH8601 register 0x51).
void set_brightness(uint8_t level);

lv_display_t *lv();
void capture_usb(); // On-demand framebuffer capture; no persistent RAM cost.
void wait_sent();    // returns once every strip LVGL handed over has reached the panel
// Draws the whole active screen into dst (WIDTH x HEIGHT pixels, RGB565 swapped,
// the panel's format) and sends nothing: the panel keeps what it shows.
void render_offscreen(uint8_t *dst);
// Sends the given windows (even x1 and y1, even width and height) without LVGL:
// fill writes each part into a buffer, as w x h pixels in the panel's format,
// and the part goes out from the other core while the next one is filled.
// LVGL must not be drawing meanwhile; call wait_sent() before handing back.
using Fill = void (*)(uint8_t *dst, const lv_area_t &part, void *ctx);
void send_frame(const lv_area_t *win, int n, Fill fill, void *ctx);

// Bring-up: every strip sent from now on is also copied into fb, a full-screen
// picture (nullptr stops it). dump_usb sends one over USB as "s" does.
void mirror(uint8_t *fb);
void dump_usb(const uint8_t *fb);
// Full-screen redraw timing: "f" over USB, "g" with send false (drawing alone).
void benchmark(int frames, bool send = true);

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
