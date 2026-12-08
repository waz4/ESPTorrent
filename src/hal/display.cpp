#include "display.h"

#include <Arduino.h>
#include <atomic>
#include <Arduino_GFX_Library.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "../pin_config.h"

namespace display {

// QSPI clock. 40 MHz is Arduino_GFX's default for the ESP32 QSPI bus, which
// is what Waveshare's examples run at (they call gfx->begin() with no speed).
static constexpr int32_t QSPI_HZ = 40000000;

// Partial render buffers: 112 lines each (1/4 of the screen), two of them, in
// internal DMA-capable RAM. 112 is even, so a rounded area always fits.
// Fewer, taller strips cut LVGL's per-strip work: 56 lines drew a full Home
// screen in 53.7 ms, 112 lines in 42.9 ms. They cost 2 x 82 KB of internal RAM.
// A build that needs that RAM more than frame time (aria2-embedded's examples) sets
// DISPLAY_BUF_LINES lower; keep it even.
#ifndef DISPLAY_BUF_LINES
#define DISPLAY_BUF_LINES 112
#endif
static constexpr int32_t BUF_LINES = DISPLAY_BUF_LINES;
static constexpr uint32_t BUF_BYTES = WIDTH * BUF_LINES * 2;

static Arduino_DataBus *bus = nullptr;
static Arduino_SH8601 *panel = nullptr;
static lv_display_t *disp = nullptr;
static uint8_t *capture = nullptr; // Optional PSRAM framebuffer for USB visual QA.
static uint8_t *volatile mirror_fb = nullptr;  // bring-up: sent strips are also copied here

static Stats stats = {};
static portMUX_TYPE stats_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t refr_start_us = 0;

// Strips are sent by a task on the other core, so LVGL draws the next strip
// into the second buffer while the first one goes out over QSPI.
struct Job {
  int32_t x, y, w, h;
  uint8_t *px;
  bool last;
  uint8_t *copy_to;  // set: the strip is copied into this full-screen picture, not sent
  bool lvgl;         // the strip is LVGL's, which waits for flush_ready
};
static QueueHandle_t jobs = nullptr;
static SemaphoreHandle_t panel_lock = nullptr;  // one user of the panel at a time
static std::atomic<uint32_t> pending{0};  // strips handed over and not sent yet
static constexpr BaseType_t SEND_CORE = 0;  // Arduino's loop() runs on core 1
static constexpr UBaseType_t SEND_PRIORITY = 5;
static volatile bool dry = false;  // benchmark only: strips are not sent, to time drawing alone
static uint8_t *offscreen = nullptr;  // while render_offscreen runs: strips are kept here, not sent
static uint8_t *bufs[2] = {nullptr, nullptr};  // LVGL's render buffers, which send_frame borrows
static int next_buf = 0;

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
static void send_task(void *) {
  Job j;
  for (;;) {
    if (xQueueReceive(jobs, &j, portMAX_DELAY) != pdTRUE) continue;
    if (j.copy_to) {
      for (int row = 0; row < j.h; row++)
        memcpy(j.copy_to + ((j.y + row) * WIDTH + j.x) * 2, j.px + row * j.w * 2, j.w * 2);
      if (j.lvgl) lv_display_flush_ready(disp);
      pending--;
      continue;
    }
    const uint32_t t0 = micros();
    xSemaphoreTake(panel_lock, portMAX_DELAY);
    panel->draw16bitBeRGBBitmap(j.x, j.y, (uint16_t *)j.px, j.w, j.h);
    xSemaphoreGive(panel_lock);
    if (capture)
      for (int row = 0; row < j.h; row++)
        memcpy(capture + ((j.y + row) * WIDTH + j.x) * 2, j.px + row * j.w * 2, j.w * 2);
    if (uint8_t *m = mirror_fb)
      for (int row = 0; row < j.h; row++)
        memcpy(m + ((j.y + row) * WIDTH + j.x) * 2, j.px + row * j.w * 2, j.w * 2);
    const uint32_t t1 = micros();

    taskENTER_CRITICAL(&stats_mux);
    stats.flushes++;
    stats.pixels += (uint32_t)(j.w * j.h);
    stats.flush_us += t1 - t0;
    if (j.last) {
      const uint32_t f = t1 - refr_start_us;
      stats.frames++;
      stats.frame_us += f;
      if (f > stats.frame_us_max) stats.frame_us_max = f;
    }
    taskEXIT_CRITICAL(&stats_mux);

    if (j.lvgl) lv_display_flush_ready(disp);
    pending--;
  }
}

static void flush_cb(lv_display_t *d, const lv_area_t *area, uint8_t *px_map) {
  if (dry) {
    lv_display_flush_ready(d);
    return;
  }
  // While render_offscreen runs the strip goes to the other core all the same,
  // which copies it into the picture while this core draws the next one.
  const Job j = {area->x1, area->y1, lv_area_get_width(area), lv_area_get_height(area), px_map,
                 lv_display_flush_is_last(d), offscreen, true};
  pending++;
  xQueueSend(jobs, &j, portMAX_DELAY);
}

void wait_sent() {
  while (pending) vTaskDelay(1);
}

void render_offscreen(uint8_t *dst) {
  wait_sent();
  offscreen = dst;
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(disp);
  wait_sent();
  offscreen = nullptr;
}

void send_frame(const lv_area_t *win, int n, Fill fill, void *ctx) {
  refr_start_us = micros();
  for (int i = 0; i < n; i++) {
    const int32_t w = lv_area_get_width(&win[i]);
    const int32_t rows = (int32_t)(BUF_BYTES / (w * 2)) & ~1;  // even, as the panel wants
    for (int32_t y = win[i].y1; y <= win[i].y2; y += rows) {
      const lv_area_t part = {win[i].x1, y, win[i].x2, LV_MIN(y + rows - 1, win[i].y2)};
      while (pending > 1) vTaskDelay(1);  // the strip before last used this buffer
      uint8_t *dst = bufs[next_buf];
      next_buf ^= 1;
      fill(dst, part, ctx);
      const Job j = {part.x1, part.y1, w, lv_area_get_height(&part), dst,
                     i == n - 1 && part.y2 == win[i].y2, nullptr, false};
      pending++;
      xQueueSend(jobs, &j, portMAX_DELAY);
    }
  }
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

  jobs = xQueueCreate(1, sizeof(Job));
  panel_lock = xSemaphoreCreateMutex();
  if (!jobs || !panel_lock ||
      xTaskCreatePinnedToCore(send_task, "lcd_send", 4096, nullptr, SEND_PRIORITY, nullptr, SEND_CORE) != pdPASS) {
    Serial.println("[display] could not start the send task");
    return false;
  }

  void *buf1 = heap_caps_aligned_alloc(4, BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  void *buf2 = heap_caps_aligned_alloc(4, BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!buf1 || !buf2) {
    Serial.println("[display] no internal DMA RAM for the render buffers");
    return false;
  }
  bufs[0] = (uint8_t *)buf1;
  bufs[1] = (uint8_t *)buf2;

  disp = lv_display_create(WIDTH, HEIGHT);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);
  lv_display_set_buffers(disp, buf1, buf2, BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(disp, flush_cb);
  lv_display_add_event_cb(disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, nullptr);
  lv_display_add_event_cb(disp, refr_start_cb, LV_EVENT_REFR_START, nullptr);

  Serial.printf("[display] SH8601 %dx%d, QSPI %d MHz, 2 x %u B buffers (%d lines), sent from core %d\n",
                (int)WIDTH, (int)HEIGHT, (int)(QSPI_HZ / 1000000), (unsigned)BUF_BYTES,
                (int)BUF_LINES, (int)SEND_CORE);
  return true;
}

void set_brightness(uint8_t level) {
  if (!panel) return;
  xSemaphoreTake(panel_lock, portMAX_DELAY);
  panel->setBrightness(level);
  xSemaphoreGive(panel_lock);
}

lv_display_t *lv() { return disp; }

void mirror(uint8_t *fb) { mirror_fb = fb; }

void dump_usb(const uint8_t *fb) {
  Serial.setTxTimeoutMs(1000);
  Serial.printf("FRAME %d %d\n", (int)WIDTH, (int)HEIGHT);
  for (size_t offset = 0; offset < WIDTH * HEIGHT * 2;) {
    size_t count = WIDTH * HEIGHT * 2 - offset;
    if (count > 1024) count = 1024;
    const size_t sent = Serial.write(fb + offset, count);
    if (!sent) break;
    offset += sent;
  }
  Serial.flush();
  Serial.setTxTimeoutMs(0);
}

void capture_usb() {
  if(!capture){
    capture=(uint8_t*)heap_caps_calloc(WIDTH*HEIGHT,2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!capture){Serial.println("[capture] allocation failed");return;}
  }
  lv_obj_invalidate(lv_screen_active());lv_refr_now(disp);wait_sent();
  Serial.setTxTimeoutMs(1000);
  Serial.printf("FRAME %d %d\n",(int)WIDTH,(int)HEIGHT);
  for(size_t offset=0;offset<WIDTH*HEIGHT*2;){
    size_t count=WIDTH*HEIGHT*2-offset;if(count>1024)count=1024;
    size_t sent=Serial.write(capture+offset,count);if(!sent)break;offset+=sent;
  }
  Serial.flush();Serial.setTxTimeoutMs(0);
  heap_caps_free(capture);capture=nullptr;
}


// Full-screen redraws of the screen that is showing, back to back, timed.
// Sending runs alongside drawing, so "send" is the time the bus was busy.
// With send false nothing reaches the panel: the time is LVGL's drawing alone.
void benchmark(int frames, bool send) {
  take_stats();
  dry = !send;
  const uint32_t t0 = micros();
  for (int i = 0; i < frames; i++) {
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp);
  }
  wait_sent();
  const uint32_t total_us = micros() - t0;
  dry = false;
  const Stats s = take_stats();
  const float per = total_us / 1000.0f / frames;
  const float flush = s.flush_us / 1000.0f / frames;
  lv_mem_monitor_t m;
  lv_mem_monitor(&m);
  Serial.printf("[bench] %d full frames%s: %.1f ms/frame (%.1f fps) | send %.1f ms (alongside drawing) | "
                "%u flushes/frame | free %u KB internal, %u KB psram | lv pool %u/%u KB, peak %u KB\n",
                frames, send ? "" : ", drawing only", per, 1000.0f / per, flush, (unsigned)(s.flushes / frames),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                (unsigned)((m.total_size - m.free_size) / 1024), (unsigned)(m.total_size / 1024),
                (unsigned)(m.max_used / 1024));
}

Stats take_stats() {
  taskENTER_CRITICAL(&stats_mux);
  Stats s = stats;
  stats = {};
  taskEXIT_CRITICAL(&stats_mux);
  return s;
}

}  // namespace display
