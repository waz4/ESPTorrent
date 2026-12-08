// Standby: the clock in dot matrix, dimmed, with the download speed and what is
// left under it. Everything moves within +-4 px each minute against burn-in; a
// tap anywhere brings the list back.
#include <esp_random.h>
#include <stdio.h>
#include <time.h>

#include <Arduino.h>

#include "hal/rtc.h"
#include "../host.h"
#include "ui.h"

namespace tui {

static constexpr uint32_t CLOCK = 0x9A9F96, LIME = 0x6F8527;  // the ink and the lime, dimmed
static lv_obj_t *shift, *cap_l, *date, *down, *pbar, *ptext;
static bool shown_locked, shown_address;
static uint32_t shifted;

static void wake(int) { show(Screen::List); }

static bool update() {
  // Locked or unlocked since, or the address came or went: built again.
  if (locked_down() != shown_locked || (lock_address()[0] != 0) != shown_address) return false;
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
    if (dl) snprintf(b, sizeof b, "%d downloading", dl);
    if (dl && seed) strlcat(b, " " DOT " ", sizeof b);
    if (seed) snprintf(b + strlen(b), sizeof b - strlen(b), "%d seeding", seed);
  } else if (paused) {
    snprintf(b, sizeof b, "%d paused", paused);
  } else {
    strlcpy(b, snap.list.empty() ? "ESPTorrent" : "All done", sizeof b);
  }
  cap_set(cap_l, b);

  static const char *const days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  struct tm t;
  if (rtc::local(t)) snprintf(b, sizeof b, "%s %d %s", days[t.tm_wday], t.tm_mday, months[t.tm_mon]);
  else strlcpy(b, "", sizeof b);
  cap_set(date, b);

  char sp[24];
  fmt_speed(sp, sizeof sp, snap.down);
  snprintf(b, sizeof b, ARROW_DOWN " %s", sp);
  cap_set(down, b);

  if (total > 0) {
    char e[24];
    fmt_eta(e, sizeof e, total - done, speed);
    snprintf(b, sizeof b, "%d%%%s%s", permille(done, total) / 10, e[0] ? " " DOT " " : "", e);
    cap_set(ptext, b);
    bar_set(pbar, permille(done, total), LIME);
    lv_obj_remove_flag(pbar, LV_OBJ_FLAG_HIDDEN);
  } else {
    cap_set(ptext, "");
    lv_obj_add_flag(pbar, LV_OBJ_FLAG_HIDDEN);
  }

  if (millis() - shifted > 60000) {
    shifted = millis();
    lv_obj_set_pos(shift, (int)(esp_random() % 9) - 4, (int)(esp_random() % 9) - 4);
  }
  return true;
}

// The narrow screen: the hours over the minutes in 130 px dot matrix (two
// figures, 156 of the 172), then the same lines as the wide layout, stacked.
static void standby_narrow() {
  lv_obj_t *clk = text(shift, "", &doto_130, CLOCK, (W - 156) / 2, 80);
  lv_obj_set_style_text_line_space(clk, 13, 0);  // one dot's cell between the two rows
  clock_label(clk, true);
  date = cap_line(shift, "", col::DIM, 0, 290, W, LV_TEXT_ALIGN_CENTER);

  shown_locked = locked_down();
  shown_address = lock_address()[0] != 0;
  if (shown_locked) {
    icon(shift, &ticon_lock_22, col::SUB, PAD, 22);
    cap(shift, "Locked", col::SUB, PAD + 32, 25, true);
    if (shown_address) {
      cap(shift, "Unlock at", col::SUB, PAD, 340);
      line(shift, lock_address(), &inter_17_600, col::INK, PAD, 360, CW);
      cap_line(shift, "or " TORRENT_HOST ".local", col::DIM, PAD, 388, CW);
    } else {
      cap(shift, "Unlock: web page", col::DIM, PAD, 340);
      cap(shift, "BOOT+PWR: address", col::DIM, PAD, 362);
    }
  }

  down = cap(shift, "", LIME, PAD, 512, true);
  ptext = cap_line(shift, "", col::DIM, PAD, 536, CW);
  pbar = bar(shift, 0, 562, W, 6, 0, LIME, 0x121314);
  cap_l = cap_line(shift, "", col::DIM, PAD, 582, CW);
  update();
  on_update(update);
}

void standby(lv_obj_t *s) {
  shifted = millis();
  shift = clear(s, 0, 0, W, H);
  on_click(s, wake, 0, false);
  if (NARROW) {
    standby_narrow();
    return;
  }
  // 110 px: five cells of 66, 330 of the 368.
  clock_label(text(shift, "", &doto_110, CLOCK, 19, 64));
  date = cap(shift, "", col::DIM, PAD, 172);

  // Locked down: says so, and how to get out; after the key combination, where the web page is.
  shown_locked = locked_down();
  shown_address = lock_address()[0] != 0;
  if (shown_locked) {
    icon(shift, &ticon_lock_22, col::SUB, PAD, 22);
    cap(shift, "Locked", col::SUB, PAD + 32, 25, true);
    if (shown_address) {
      cap(shift, "Unlock at", col::SUB, PAD, 218);
      line(shift, lock_address(), &inter_22_600, col::INK, PAD, 240, CW);
      cap(shift, "or " TORRENT_HOST ".local", col::DIM, PAD, 274);
    } else {
      cap(shift, "Unlock on the web page", col::DIM, PAD, 218);
      cap(shift, "Hold BOOT, press PWR: address", col::DIM, PAD, 240);
    }
  }

  down = cap(shift, "", LIME, PAD, 356, true);
  ptext = cap_line(shift, "", col::DIM, W - PAD - 200, 356, 200, LV_TEXT_ALIGN_RIGHT);
  pbar = bar(shift, 0, 384, W, 6, 0, LIME, 0x121314);
  cap_l = cap(shift, "", col::DIM, PAD, 404);
  update();
  on_update(update);
}

}  // namespace tui
