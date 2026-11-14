#include "screen.h"

#include <Arduino.h>
#include <lvgl.h>
#include <string.h>

#include "hal/board.h"
#include "hal/display.h"
#include "ui/fonts/fonts.h"

namespace screen {

static portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
static Status pending;
static volatile bool fresh = false;
static bool up = false;

static lv_obj_t *l_net, *l_store, *l_name, *l_state, *bar, *l_pct, *l_pct_sign, *l_bytes, *l_down, *l_up, *l_peers, *l_int,
    *l_psram, *l_disk, *l_stack, *l_time, *l_event;

static const lv_color_t BG = lv_color_hex(0x000000), FG = lv_color_hex(0xF2F2F2), DIM = lv_color_hex(0x8A8A8E),
                        ACCENT = lv_color_hex(0x4FA3FF), WARN = lv_color_hex(0xFF9F0A), BAD = lv_color_hex(0xFF453A),
                        GOOD = lv_color_hex(0x32D74B);

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, int32_t x, int32_t y) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_obj_set_pos(l, x, y);
  lv_label_set_text(l, "");
  return l;
}

// A caption over a value, in a 2-column grid of tiles below the bar.
static lv_obj_t *tile(lv_obj_t *scr, const char *caption, int col, int row) {
  const int32_t x = 24 + col * 168, y = 244 + row * 52;
  lv_obj_t *c = label(scr, &inter_13_500, DIM, x, y);
  lv_label_set_text(c, caption);
  return label(scr, &inter_17_600, FG, x, y + 18);
}

static void fmt_bytes(char *out, size_t n, double b) {
  if (b >= 1024.0 * 1024 * 1024) snprintf(out, n, "%.2f GB", b / (1024.0 * 1024 * 1024));
  else if (b >= 1024.0 * 1024) snprintf(out, n, "%.1f MB", b / (1024.0 * 1024));
  else if (b >= 1024.0) snprintf(out, n, "%.0f KB", b / 1024.0);
  else snprintf(out, n, "%.0f B", b);
}

static void build() {
  lv_obj_t *scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, BG, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *title = label(scr, &inter_22_600, FG, 24, 22);
  lv_label_set_text(title, "aria2 on ESP32-S3");
  l_time = label(scr, &inter_14_500, DIM, 0, 30);
  lv_obj_align(l_time, LV_ALIGN_TOP_RIGHT, -24, 30);
  l_net = label(scr, &inter_14_500, DIM, 24, 56);
  l_store = label(scr, &inter_14_500, DIM, 0, 56);
  lv_obj_align(l_store, LV_ALIGN_TOP_RIGHT, -24, 56);

  l_name = label(scr, &inter_15_600, FG, 24, 96);
  lv_label_set_long_mode(l_name, LV_LABEL_LONG_DOT);
  lv_obj_set_width(l_name, display::WIDTH - 48);
  l_state = label(scr, &inter_14_500, ACCENT, 24, 120);

  l_pct = label(scr, &inter_52_600, FG, 24, 142);
  l_pct_sign = label(scr, &inter_30_600, DIM, 0, 0);  // the 52 px font has digits only
  lv_label_set_text(l_pct_sign, "%");
  l_bytes = label(scr, &inter_14_500, DIM, 0, 182);
  lv_obj_align(l_bytes, LV_ALIGN_TOP_RIGHT, -24, 182);

  bar = lv_bar_create(scr);
  lv_obj_set_size(bar, display::WIDTH - 48, 10);
  lv_obj_set_pos(bar, 24, 214);
  lv_bar_set_range(bar, 0, 1000);
  lv_obj_set_style_bg_color(bar, lv_color_hex(0x2C2C2E), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(bar, ACCENT, LV_PART_INDICATOR);
  lv_obj_set_style_radius(bar, 5, LV_PART_MAIN);
  lv_obj_set_style_radius(bar, 5, LV_PART_INDICATOR);

  l_down = tile(scr, "Download", 0, 0);
  l_up = tile(scr, "Upload", 1, 0);
  l_peers = tile(scr, "Peers", 0, 1);
  l_disk = tile(scr, "Storage used", 1, 1);
  l_int = tile(scr, "Internal RAM free (min)", 0, 2);
  l_psram = tile(scr, "PSRAM free (min)", 1, 2);
  l_stack = label(scr, &inter_13_500, DIM, 24, 414);
  l_event = label(scr, &inter_13_500, DIM, 0, 414);
  lv_obj_align(l_event, LV_ALIGN_TOP_RIGHT, -24, 414);
}

static void draw(const Status &s) {
  char a[48], b[48], c[96];
  snprintf(c, sizeof c, "%lu:%02lu", (unsigned long)(s.secs / 60), (unsigned long)(s.secs % 60));
  lv_label_set_text(l_time, c);
  lv_label_set_text(l_net, s.net);
  lv_label_set_text(l_store, s.store);
  lv_label_set_text(l_name, s.name);
  lv_label_set_text(l_state, s.state);
  lv_obj_set_style_text_color(l_state, !strncmp(s.state, "error", 5) || !strncmp(s.state, "stopped", 7) ? BAD : !strcmp(s.state, "complete") ? GOOD : ACCENT, 0);

  const double pct = s.total > 0 ? 100.0 * (double)s.done / (double)s.total : 0.0;
  snprintf(c, sizeof c, pct < 10 ? "%.2f" : "%.1f", pct);
  lv_label_set_text(l_pct, c);
  lv_obj_update_layout(l_pct);
  lv_obj_align_to(l_pct_sign, l_pct, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -9);
  lv_bar_set_value(bar, (int32_t)(pct * 10), LV_ANIM_OFF);
  fmt_bytes(a, sizeof a, (double)s.done);
  fmt_bytes(b, sizeof b, (double)s.total);
  snprintf(c, sizeof c, "%s of %s", a, b);
  lv_label_set_text(l_bytes, s.total > 0 ? c : "");

  fmt_bytes(a, sizeof a, s.down);
  snprintf(c, sizeof c, "%s/s", a);
  lv_label_set_text(l_down, c);
  fmt_bytes(a, sizeof a, s.up);
  snprintf(c, sizeof c, "%s/s", a);
  lv_label_set_text(l_up, c);
  lv_label_set_text_fmt(l_peers, "%d", s.peers);

  fmt_bytes(a, sizeof a, s.disk_used);
  if (s.disk_cap) {
    fmt_bytes(b, sizeof b, s.disk_cap);
    snprintf(c, sizeof c, "%s / %s", a, b);
  } else {
    snprintf(c, sizeof c, "%s", a);
  }
  lv_label_set_text(l_disk, c);
  lv_obj_set_style_text_color(l_disk, s.disk_cap && s.disk_used >= s.disk_cap ? WARN : FG, 0);

  fmt_bytes(a, sizeof a, s.int_free);
  fmt_bytes(b, sizeof b, s.int_min);
  snprintf(c, sizeof c, "%s (%s)", a, b);
  lv_label_set_text(l_int, c);
  lv_obj_set_style_text_color(l_int, s.int_min < 32 * 1024 ? BAD : FG, 0);
  fmt_bytes(a, sizeof a, s.psram_free);
  fmt_bytes(b, sizeof b, s.psram_min);
  snprintf(c, sizeof c, "%s (%s)", a, b);
  lv_label_set_text(l_psram, c);

  fmt_bytes(a, sizeof a, s.stack_free);
  snprintf(c, sizeof c, "aria2 stack free %s", a);
  lv_label_set_text(l_stack, c);
  lv_label_set_text(l_event, s.last_event);
}

static uint32_t tick_ms() { return millis(); }

bool begin() {
  if (!board::begin()) {
    Serial.println("[screen] IO expander did not answer: no display");
    return false;
  }
  lv_init();
  lv_tick_set_cb(tick_ms);
  if (!display::begin()) {
    Serial.println("[screen] display did not start");
    return false;
  }
  display::set_brightness(160);
  build();
  Status s = {};
  strcpy(s.net, "starting");
  strcpy(s.name, "waiting for a magnet");
  strcpy(s.state, "idle");
  draw(s);
  up = true;
  return true;
}

volatile bool capturing = false;

void capture() {
  if (!up) return;
  capturing = true;
  delay(50);  // let a report already printing finish
  display::capture_usb();
  capturing = false;
}

void publish(const Status &s) {
  portENTER_CRITICAL(&lock_);
  pending = s;
  fresh = true;
  portEXIT_CRITICAL(&lock_);
}

void tick() {
  if (!up) return;
  if (fresh) {
    Status s;
    portENTER_CRITICAL(&lock_);
    s = pending;
    fresh = false;
    portEXIT_CRITICAL(&lock_);
    draw(s);
  }
  lv_timer_handler();
}

}  // namespace screen
