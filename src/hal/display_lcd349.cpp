// The AXS15231B IPS panel of the Waveshare ESP32-S3-Touch-LCD-3.49 (172x640,
// QSPI), with the same API as the SH8601 driver in display.cpp.
//
// The AXS15231B does not take partial windows reliably: Waveshare's driver
// always sends the whole frame, top to bottom, the first strip with RAMWR and
// the rest with RAMWRC. So LVGL draws strips (partial mode) into a picture of
// the whole screen in PSRAM, and once a refresh has drawn its last strip the
// whole picture goes out (about 11 ms at 40 MHz). The picture is also what
// the "s" screenshot sends.
#ifdef BOARD_LCD349

#include "display.h"

#include <Arduino.h>
#include <atomic>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "../pin_config.h"

namespace display {

static constexpr int32_t QSPI_HZ = 40000000;  // Waveshare's examples
static constexpr spi_host_device_t HOST = SPI2_HOST;

#ifndef DISPLAY_BUF_LINES
#define DISPLAY_BUF_LINES 32
#endif
static constexpr int32_t BUF_LINES = DISPLAY_BUF_LINES;
static constexpr uint32_t BUF_BYTES = WIDTH * BUF_LINES * 2;
static constexpr uint32_t FB_BYTES = WIDTH * HEIGHT * 2;
static constexpr int32_t SEND_ROWS = 32;  // rows per QSPI transfer (640 / 32 = 20)
static constexpr uint32_t SEND_BYTES = WIDTH * SEND_ROWS * 2;

static esp_lcd_panel_io_handle_t io = nullptr;
static lv_display_t *disp = nullptr;
static uint8_t *fb = nullptr;      // what the panel shows (PSRAM), panel byte order
static uint8_t *bounce[2] = {nullptr, nullptr};  // internal DMA RAM, for sending fb
static SemaphoreHandle_t trans_done = nullptr;
static uint8_t *volatile mirror_fb = nullptr;
static Stats stats = {};
static portMUX_TYPE stats_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t refr_start_us = 0;
static volatile bool dry = false;
static uint8_t *offscreen = nullptr;
static uint8_t *bufs[2] = {nullptr, nullptr};
static bool lit = false;
static uint8_t level_now = 0;

struct Job {
  int32_t x, y, w, h;
  uint8_t *px;     // a strip to copy into the picture (nullptr: send only)
  bool last;       // the picture is complete: send it
  uint8_t *copy_to;
  bool lvgl;
};
static QueueHandle_t jobs = nullptr;
static std::atomic<uint32_t> pending{0};
static constexpr BaseType_t SEND_CORE = 0;
static constexpr UBaseType_t SEND_PRIORITY = 5;

// QSPI framing (Waveshare's esp_lcd_axs15231b): 0x02 + command for registers,
// 0x32 + command for pixels, the command in bits 8-15 of the 24-bit address.
static void cmd(uint8_t c, const uint8_t *p, size_t n) {
  esp_lcd_panel_io_tx_param(io, (0x02u << 24) | ((uint32_t)c << 8), p, n);
}

static bool on_trans_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(trans_done, &woken);
  return woken == pdTRUE;
}

// The whole picture, top to bottom, through the two bounce buffers: one is
// filled while the other goes out.
static void send_all() {
  const uint8_t caset[] = {0, 0, (uint8_t)((WIDTH - 1) >> 8), (uint8_t)((WIDTH - 1) & 0xFF)};
  cmd(0x2A, caset, 4);
  int b = 0;
  xSemaphoreGive(trans_done);
  for (int32_t y = 0; y < HEIGHT; y += SEND_ROWS) {
    memcpy(bounce[b], fb + (size_t)y * WIDTH * 2, SEND_BYTES);
    xSemaphoreTake(trans_done, portMAX_DELAY);  // the transfer before this one is done
    const uint8_t c = y == 0 ? 0x2C : 0x3C;      // RAMWR, then RAMWRC
    esp_lcd_panel_io_tx_color(io, (0x32u << 24) | ((uint32_t)c << 8), bounce[b], SEND_BYTES);
    b ^= 1;
  }
  xSemaphoreTake(trans_done, portMAX_DELAY);
}

static void copy_rows(uint8_t *dst, const Job &j) {
  for (int row = 0; row < j.h; row++)
    memcpy(dst + ((size_t)(j.y + row) * WIDTH + j.x) * 2, j.px + (size_t)row * j.w * 2, j.w * 2);
}

static void send_task(void *) {
  Job j;
  for (;;) {
    if (xQueueReceive(jobs, &j, portMAX_DELAY) != pdTRUE) continue;
    if (j.px) copy_rows(j.copy_to ? j.copy_to : fb, j);
    if (j.lvgl) lv_display_flush_ready(disp);
    if (j.last && !j.copy_to) {
      const uint32_t t0 = micros();
      send_all();
      if (!lit) {  // the backlight comes on once the panel has a picture
        lit = true;
        ledcWrite(LCD_BL, 255 - level_now);
      }
      const uint32_t t1 = micros();
      if (uint8_t *m = mirror_fb) memcpy(m, fb, FB_BYTES);
      taskENTER_CRITICAL(&stats_mux);
      stats.flushes++;
      stats.pixels += WIDTH * HEIGHT;
      stats.flush_us += t1 - t0;
      const uint32_t f = t1 - refr_start_us;
      stats.frames++;
      stats.frame_us += f;
      if (f > stats.frame_us_max) stats.frame_us_max = f;
      taskEXIT_CRITICAL(&stats_mux);
    }
    pending--;
  }
}

static void refr_start_cb(lv_event_t *) { refr_start_us = micros(); }

static void flush_cb(lv_display_t *d, const lv_area_t *area, uint8_t *px_map) {
  if (dry) {
    lv_display_flush_ready(d);
    return;
  }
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
  wait_sent();
  for (int i = 0; i < n; i++) {
    const int32_t w = lv_area_get_width(&win[i]);
    const int32_t rows = (int32_t)(BUF_BYTES / (w * 2)) & ~1;
    for (int32_t y = win[i].y1; y <= win[i].y2; y += rows) {
      const lv_area_t part = {win[i].x1, y, win[i].x2, LV_MIN(y + rows - 1, win[i].y2)};
      fill(bufs[0], part, ctx);
      const Job j = {part.x1, part.y1, w, lv_area_get_height(&part), bufs[0], false, nullptr, false};
      copy_rows(fb, j);
    }
  }
  const Job j = {0, 0, 0, 0, nullptr, true, nullptr, false};
  pending++;
  xQueueSend(jobs, &j, portMAX_DELAY);
}

bool begin() {
  // Backlight off until the first picture is on the panel.
  ledcAttach(LCD_BL, 50000, 8);
  ledcWrite(LCD_BL, 255);

  pinMode(LCD_RST, OUTPUT);
  digitalWrite(LCD_RST, HIGH);
  delay(30);
  digitalWrite(LCD_RST, LOW);
  delay(250);
  digitalWrite(LCD_RST, HIGH);
  delay(30);

  spi_bus_config_t bus = {};
  bus.data0_io_num = LCD_SDIO0;
  bus.data1_io_num = LCD_SDIO1;
  bus.data2_io_num = LCD_SDIO2;
  bus.data3_io_num = LCD_SDIO3;
  bus.sclk_io_num = LCD_SCLK;
  bus.max_transfer_sz = SEND_BYTES;
  if (spi_bus_initialize(HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
    Serial.println("[display] QSPI bus init failed");
    return false;
  }
  trans_done = xSemaphoreCreateBinary();
  esp_lcd_panel_io_spi_config_t ioc = {};
  ioc.cs_gpio_num = LCD_CS;
  ioc.dc_gpio_num = -1;
  ioc.spi_mode = 3;
  ioc.pclk_hz = QSPI_HZ;
  ioc.trans_queue_depth = 4;
  ioc.on_color_trans_done = on_trans_done;
  ioc.lcd_cmd_bits = 32;
  ioc.lcd_param_bits = 8;
  ioc.flags.quad_mode = true;
  if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)HOST, &ioc, &io) != ESP_OK) {
    Serial.println("[display] panel IO failed");
    return false;
  }
  // The panel's settings are in its OTP: Waveshare sends only these two.
  cmd(0x11, nullptr, 0);  // sleep out
  delay(100);
  cmd(0x29, nullptr, 0);  // display on
  delay(100);

  fb = (uint8_t *)heap_caps_calloc(1, FB_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bounce[0] = (uint8_t *)heap_caps_aligned_alloc(4, SEND_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  bounce[1] = (uint8_t *)heap_caps_aligned_alloc(4, SEND_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  bufs[0] = (uint8_t *)heap_caps_aligned_alloc(4, BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  bufs[1] = (uint8_t *)heap_caps_aligned_alloc(4, BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!fb || !bounce[0] || !bounce[1] || !bufs[0] || !bufs[1]) {
    Serial.println("[display] out of memory for the buffers");
    return false;
  }
  send_all();  // black

  jobs = xQueueCreate(1, sizeof(Job));
  if (!jobs || xTaskCreatePinnedToCore(send_task, "lcd_send", 4096, nullptr, SEND_PRIORITY, nullptr, SEND_CORE) != pdPASS) {
    Serial.println("[display] could not start the send task");
    return false;
  }

  disp = lv_display_create(WIDTH, HEIGHT);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED);
  lv_display_set_buffers(disp, bufs[0], bufs[1], BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(disp, flush_cb);
  lv_display_add_event_cb(disp, refr_start_cb, LV_EVENT_REFR_START, nullptr);

  Serial.printf("[display] AXS15231B %dx%d, QSPI %d MHz, full-frame refresh, 2 x %u B buffers (%d lines)\n",
                (int)WIDTH, (int)HEIGHT, (int)(QSPI_HZ / 1000000), (unsigned)BUF_BYTES, (int)BUF_LINES);
  return true;
}

// The backlight's PWM is inverted: duty 0 is full brightness.
void set_brightness(uint8_t level) {
  level_now = level;
  if (lit) ledcWrite(LCD_BL, 255 - level);
}

lv_display_t *lv() { return disp; }

void mirror(uint8_t *m) { mirror_fb = m; }

static void dump(const uint8_t *src) {
  Serial.setTxTimeoutMs(1000);
  Serial.printf("FRAME %d %d\n", (int)WIDTH, (int)HEIGHT);
  for (size_t offset = 0; offset < FB_BYTES;) {
    size_t count = FB_BYTES - offset;
    if (count > 1024) count = 1024;
    const size_t sent = Serial.write(src + offset, count);
    if (!sent) break;
    offset += sent;
  }
  Serial.flush();
  Serial.setTxTimeoutMs(0);
}

void dump_usb(const uint8_t *src) { dump(src); }

void capture_usb() {
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(disp);
  wait_sent();
  dump(fb);
}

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
  Serial.printf("[bench] %d full frames%s: %.1f ms/frame (%.1f fps) | send %.1f ms | free %u KB internal, %u KB psram\n",
                frames, send ? "" : ", drawing only", per, 1000.0f / per, s.flush_us / 1000.0f / frames,
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

Stats take_stats() {
  taskENTER_CRITICAL(&stats_mux);
  Stats s = stats;
  stats = {};
  taskEXIT_CRITICAL(&stats_mux);
  return s;
}

}  // namespace display

#endif  // BOARD_LCD349
