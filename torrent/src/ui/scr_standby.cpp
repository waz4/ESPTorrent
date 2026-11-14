// Standby: the AC remote's dimmed clock, with what is downloading in place of
// the room reading. Everything moves within +-4 px each minute against
// burn-in; a tap anywhere brings the list back.
#include <esp_random.h>
#include <stdio.h>
#include <time.h>

#include <Arduino.h>

#include "hal/rtc.h"
#include "ui.h"

namespace tui {

static lv_obj_t *shift, *cap, *date, *down, *up, *pbar, *ptext;
static uint32_t shifted;

static void wake(int) { show(Screen::List); }

static bool update() {
  int dl = 0, seed = 0, paused = 0;
  int64_t done = 0, total = 0;
  int speed = 0;
  for (const auto &t : snap.list) {
    if (t.state == engine::State::Downloading || t.state == engine::State::Metadata) {
      dl++;
      done += t.done;
      total += t.total;
      speed += t.down;
    }
    if (t.state == engine::State::Seeding) seed++;
    if (t.state == engine::State::Paused || t.state == engine::State::Waiting) paused++;
  }
  char b[64];
  if (dl || seed) {
    b[0] = 0;
    if (dl) snprintf(b, sizeof b, "%d DOWNLOADING", dl);
    if (dl && seed) strlcat(b, " \xC2\xB7 ", sizeof b);
    if (seed) snprintf(b + strlen(b), sizeof b - strlen(b), "%d SEEDING", seed);
  } else if (paused) {
    snprintf(b, sizeof b, "%d PAUSED", paused);
  } else {
    strlcpy(b, snap.list.empty() ? "ESPTORRENT" : "ALL DONE", sizeof b);
  }
  lv_label_set_text(cap, b);

  static const char *const days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  struct tm t;
  if (rtc::local(t)) snprintf(b, sizeof b, "%s %d %s", days[t.tm_wday], t.tm_mday, months[t.tm_mon]);
  else strlcpy(b, "", sizeof b);
  lv_label_set_text(date, b);

  fmt_speed(b, sizeof b, snap.down);
  lv_label_set_text(down, b);
  fmt_speed(b, sizeof b, snap.up);
  lv_label_set_text(up, b);

  if (total > 0) {
    char s[16], e[24];
    fmt_bytes(s, sizeof s, (double)total);
    fmt_eta(e, sizeof e, total - done, speed);
    snprintf(b, sizeof b, "%d%% of %s%s%s", permille(done, total) / 10, s, e[0] ? " \xC2\xB7 " : "", e);
    lv_label_set_text(ptext, b);
    bar_set(pbar, permille(done, total), 0x3B5F7A);
    lv_obj_remove_flag(pbar, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_label_set_text(ptext, "");
    lv_obj_add_flag(pbar, LV_OBJ_FLAG_HIDDEN);
  }

  if (millis() - shifted > 60000) {
    shifted = millis();
    lv_obj_set_pos(shift, (int)(esp_random() % 9) - 4, (int)(esp_random() % 9) - 4);
  }
  return true;
}

void standby(lv_obj_t *s) {
  shifted = millis();
  shift = clear(s, 0, 0, W, H);
  on_click(s, wake);
  cap = line(shift, "", &inter_13_500, theme::muted, PAD, 24, CW, LV_TEXT_ALIGN_CENTER);
  lv_obj_set_style_text_letter_space(cap, 2, 0);
  lv_obj_t *clock = line(shift, "", &inter_96_300, theme::clock, 0, 118, W, LV_TEXT_ALIGN_CENTER);
  lv_obj_set_style_text_letter_space(clock, -4, 0);
  clock_label(clock);
  date = line(shift, "", &inter_16_400, theme::muted, 0, 222, W, LV_TEXT_ALIGN_CENTER);

  // The speeds, centred as one row.
  lv_obj_t *row = clear(shift, 0, 258, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 4, 0);
  icon(row, &ticon_down_16, theme::muted, 0, 0);
  down = text(row, "", &inter_16_400, theme::muted, 0, 0);
  lv_obj_t *gap = clear(row, 0, 0, 10, 1);
  (void)gap;
  icon(row, &ticon_up_16, theme::muted, 0, 0);
  up = text(row, "", &inter_16_400, theme::muted, 0, 0);
  lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 258);

  pbar = bar(shift, (W - 200) / 2, H - 32 - 26, 200, 4, 0, 0x3B5F7A, 0x1A1D22);
  ptext = line(shift, "", &inter_13_500, 0x5A616C, 0, H - 32 - 14, W, LV_TEXT_ALIGN_CENTER);
  update();
  on_update(update);
}

}  // namespace tui
