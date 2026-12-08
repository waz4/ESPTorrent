// Settings (the card's space and a row per setting) and the four screens its
// rows open: speed limits, seeding, downloads at once, and the screen.
#include <stdio.h>

#include "../settings.h"
#include "../web.h"
#include "ui.h"

namespace tui {

using settings::v;
static const char *const DOWN_LABELS[] = {"1 MB/s", "3 MB/s", "5 MB/s", "None"};
static const char *const UP_LABELS[] = {"100 KB", "500 KB", "1 MB", "None"};
static const char *const UP_VALUES[] = {"100 KB/s", "500 KB/s", "1 MB/s", "None"};
static const char *const SEED_LABELS[] = {"Off", "0.5", "1.0", "2.0"};
static const char *const RUN_LABELS[] = {"1", "2", "3", "4"};
static const char *const SLEEP_LABELS[] = {"30s", "1m", "5m", "Never"};
static const char *const SLEEP_WORDS[] = {"30 s", "1 min", "5 min", "never"};

static void to_settings(int) { show(Screen::Settings); }
static void to_list(int) { show(Screen::List); }
static void to_power(int) { show(Screen::Power); }
static void go(int s) { show((Screen)s); }

// A ruled row: its name, and what it is set to in capitals.
// NARROW: the value goes under the name.
static constexpr int ROW_H = NARROW ? 62 : 51;
// NARROW: the screens with a button at the top right have their title under it, this much lower.
static constexpr int DY = NARROW ? 30 : 0;

static lv_obj_t *setting_row(lv_obj_t *s, int y, const char *label, const char *value, Screen to) {
  lv_obj_t *r = clear(s, 0, y, W, ROW_H);
  hr(r, 0);
  text(r, label, &inter_17_600, col::INK, PAD, NARROW ? 10 : 14);
  if (NARROW) cap_line(r, value, col::SUB, PAD, 36, CW);
  else cap_line(r, value, col::SUB, W - PAD - 180, 17, 180, LV_TEXT_ALIGN_RIGHT);
  on_click(r, go, (int)to);
  return r;
}

static lv_obj_t *s_free;

static bool settings_update() {
  char a[16], x[48];
  fmt_bytes(a, sizeof a, (double)snap.sd_free);
  snprintf(x, sizeof x, "%s free", a);
  cap_set(s_free, snap.sd ? x : "");
  return true;
}

// The card's space; or, with no card, says so (the test build: what it uses instead).
static void sd_box(lv_obj_t *s) {
  const bool card_in = snap.sd && !snap.ram;
  cap(s, card_in ? "SD card" : "No SD card", card_in ? col::SUB : col::WARN, PAD, 70 + DY, !card_in);
  // Narrow: the free space goes under the bar.
  s_free = NARROW ? cap_line(s, "", col::SUB, PAD, 184 + DY, CW) : cap_line(s, "", col::SUB, W - PAD - 170, 70, 170, LV_TEXT_ALIGN_RIGHT);
  if (!card_in) {
    para(s,
         snap.ram ? "Test storage in memory, erased on restart. Put a card in and restart."
                  : "Downloads need one. Put a card in and restart the board.",
         col::SUB, PAD, 96 + DY, CW);
    return;
  }
  const double total = snap.sd_total ? (double)snap.sd_total : 1;
  const double used = (double)(snap.sd_total - snap.sd_free);
  double dl = (double)snap.downloads;
  if (dl > used) dl = used;
  char num[8], b[40], t[16];
  const char *unit;
  fig_bytes(used, num, sizeof num, &unit);
  lv_obj_t *fig = text(s, num, &doto_60, col::INK, PAD, 96 + DY);
  fmt_bytes(t, sizeof t, total);
  if (NARROW) {  // the unit beside the figure, how much in all under it
    cap(s, unit, col::SUB, right_of(fig) + 6, 123 + DY, true);
    snprintf(b, sizeof b, "used of %s", t);
    cap_line(s, b, col::SUB, PAD, 144 + DY, CW);
  } else {
    snprintf(b, sizeof b, "%s of %s", unit, t);
    cap(s, b, col::SUB, right_of(fig) + 6, 123, true);
  }
  // Downloads in lime, everything else on the card in grey.
  const int by = NARROW ? 166 + DY : 150;
  box(s, 0, by, W, 12, 0, col::BLOCK);
  const int w1 = (int)(W * dl / total), w2 = (int)(W * (used - dl) / total);
  if (w1 > 0) box(s, 0, by, w1, 12, 0, col::ACC);
  if (w2 > 0) box(s, w1 + (w1 > 0 ? 2 : 0), by, w2, 12, 0, 0x6D7178);
}

void settings_screen(lv_obj_t *s) {
  if (NARROW) {
    square_button(s, 10, 14, &ticon_left_22, col::INK, to_list);
    cap(s, "Settings", col::INK, PAD, 76, true);
  } else {
    header(s, "Settings", to_list);
  }
  square_button(s, W - (NARROW ? 10 : 16) - 48, 14, &ticon_power_22, col::INK, to_power);
  sd_box(s);
  char x[48];
  // Short enough for the row: only the limits that are set.
  if (v.down == 3 && v.up == 3) strlcpy(x, "None", sizeof x);
  else if (v.down == 3) snprintf(x, sizeof x, ARROW_UP " %s", UP_VALUES[v.up]);
  else if (v.up == 3) snprintf(x, sizeof x, ARROW_DOWN " %s", DOWN_LABELS[v.down]);
  else snprintf(x, sizeof x, ARROW_DOWN "%s " ARROW_UP "%s", DOWN_LABELS[v.down], UP_LABELS[v.up]);
  int y = NARROW ? 212 + DY : 172;
  setting_row(s, y, "Speed limits", x, Screen::Limits);
  if (settings::SEED_RATIOS[v.seed] > 0) snprintf(x, sizeof x, "To ratio %s", SEED_LABELS[v.seed]);
  else strlcpy(x, "Off", sizeof x);
  setting_row(s, y += ROW_H, "Seeding", x, Screen::Seeding);
  setting_row(s, y += ROW_H, "Running at once", RUN_LABELS[v.running], Screen::Running);
  snprintf(x, sizeof x, "%d%% " DOT " %s", v.brightness, SLEEP_WORDS[v.sleep]);
  setting_row(s, y += ROW_H, "Screen", x, Screen::Display);
  setting_row(s, y += ROW_H, "Web page", web::connected() ? web::ssid() : "Not connected", Screen::Web);
  if (NARROW) hr(s, y + ROW_H);
  settings_update();
  on_update(settings_update);
}

// ---- A caption, what it is set to, and its choices ----

static void section(lv_obj_t *s, int y, const char *title, const char *value, const char *const *labels, int on,
                    Click fn) {
  cap(s, title, col::SUB, PAD, y);
  if (NARROW) {  // the value under the caption
    cap_line(s, value, col::INK, PAD, y + 20, CW, LV_TEXT_ALIGN_LEFT, true);
    pills(s, PAD, y + 46, CW, labels, 4, on, fn);
    return;
  }
  cap_line(s, value, col::INK, W - PAD - 150, y, 150, LV_TEXT_ALIGN_RIGHT, true);
  pills(s, PAD, y + 26, CW, labels, 4, on, fn);
}
// Where what follows a section at y goes.
static constexpr int after(int y) { return NARROW ? y + 46 + pills_h(4) + 20 : y + 98; }

static void set_down(int i) { v.down = i; settings::changed(); rebuild(); }
static void set_up(int i) { v.up = i; settings::changed(); rebuild(); }
static void set_night(int) { v.night = !v.night; settings::changed(); rebuild(); }

void limits(lv_obj_t *s) {
  header(s, NARROW ? "Limits" : "Speed limits", to_settings);
  section(s, 80, ARROW_DOWN " Download", v.down == 3 ? "No limit" : DOWN_LABELS[v.down], DOWN_LABELS, v.down, set_down);
  section(s, NARROW ? after(80) : 182, ARROW_UP " Upload", v.up == 3 ? "No limit" : UP_VALUES[v.up], UP_LABELS, v.up,
          set_up);
  const int ny = NARROW ? after(after(80)) : 280, nh = NARROW ? 124 : 84;
  lv_obj_t *n = clear(s, 0, ny, W, nh);
  hr(n, 0);
  text(n, "Slower at night", &inter_17_600, col::INK, PAD, 18);
  if (NARROW) {
    para(n, "Half speed, 00:00 to 07:00", col::SUB, PAD, 46, CW - 62);
    toggle(n, W - PAD - 52, 52, v.night);
  } else {
    cap(n, "Half speed, 00:00 to 07:00", col::SUB, PAD, 46);
    toggle(n, W - PAD - 52, 27, v.night);
  }
  hr(n, nh - 1);
  on_click(n, set_night);
}

static void set_seed(int i) { v.seed = i; settings::changed(); rebuild(); }

void seeding(lv_obj_t *s) {
  header(s, "Seeding", to_settings);
  section(s, 80, "Stop at ratio", v.seed ? SEED_LABELS[v.seed] : "No seeding", SEED_LABELS, v.seed, set_seed);
  para(s,
       "A finished download keeps uploading until it has sent this many times its size. "
       "Off stops it as soon as it is complete. The change applies to torrents added from now on.",
       col::SUB, PAD, NARROW ? after(80) : 178, CW);
}

static void set_running(int i) { v.running = i; settings::changed(); rebuild(); }

void running(lv_obj_t *s) {
  header(s, NARROW ? "At once" : "Running at once", to_settings);
  section(s, 80, "Downloads", RUN_LABELS[v.running], RUN_LABELS, v.running, set_running);
  para(s, "More wait their turn. Fewer at once means each one finishes sooner.", col::SUB, PAD, NARROW ? after(80) : 178,
       CW);
}

static lv_obj_t *b_value;
static void bright(lv_event_t *e) {
  lv_obj_t *sl = (lv_obj_t *)lv_event_get_target(e);
  v.brightness = lv_slider_get_value(sl) * 5;
  lv_label_set_text_fmt(b_value, "%d%%", v.brightness);
  if (lv_event_get_code(e) == LV_EVENT_RELEASED) settings::changed();
}
static void set_sleep(int i) { v.sleep = i; settings::changed(); rebuild(); }

void display_screen(lv_obj_t *s) {
  header(s, "Screen", to_settings);
  cap(s, "Brightness", col::SUB, PAD, 80);
  b_value = cap_line(s, "", col::INK, W - PAD - 60, 80, 60, LV_TEXT_ALIGN_RIGHT, true);
  lv_label_set_text_fmt(b_value, "%d%%", v.brightness);
  brightness_slider(s, PAD, 106, CW, bright);

  section(s, 182, "Standby after", settings::SLEEPS[v.sleep] ? SLEEP_WORDS[v.sleep] : "Never", SLEEP_LABELS, v.sleep,
          set_sleep);
  para(s, "Standby shows the clock and the speed, dimmed. A tap brings the list back; the PWR key turns the screen off.",
       col::SUB, PAD, NARROW ? after(182) : 280, CW);
}

}  // namespace tui
