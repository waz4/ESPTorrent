// Settings (the card's space and a row per setting) and the four screens its
// rows open: speed limits, seeding, downloads at once, and the screen.
#include <stdio.h>

#include "../settings.h"
#include "../web.h"
#include "ui.h"

namespace tui {

using settings::v;
static constexpr uint32_t BLUE = 0x46B4FF, GREEN = 0x5FD38D, PURPLE = 0xA88BFF, GREY = 0xC5CBD6, ORANGE = 0xFF8F45;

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

static lv_obj_t *setting_row(lv_obj_t *s, int y, const char *label, const char *value, Screen to, bool nav = true) {
  lv_obj_t *r = box(s, PAD, y, CW, 48, 18, theme::surface);
  text(r, label, &inter_15_500, theme::text, 16, 15);
  line(r, value, &inter_14_500, theme::muted, CW - (nav ? 34 : 16) - 170, 16, 170, LV_TEXT_ALIGN_RIGHT);
  if (nav) {
    icon(r, &ticon_right_18, theme::muted, CW - 12 - 18, 15);
    on_click(r, go, (int)to);
  }
  return r;
}

static lv_obj_t *s_used;

static bool settings_update() {
  char a[16], b[16], x[48];
  fmt_bytes(a, sizeof a, (double)(snap.sd_total - snap.sd_free));
  fmt_bytes(b, sizeof b, (double)snap.sd_total);
  snprintf(x, sizeof x, "%s of %s", a, b);
  lv_label_set_text(s_used, snap.sd ? x : "");
  return true;
}

// The card's space; or, with no card, says so (the test build: what it uses instead).
static void sd_box(lv_obj_t *s) {
  const bool card_in = snap.sd && !snap.ram;
  lv_obj_t *card = box(s, PAD, 70, CW, 80, 18, theme::surface);
  text(card, card_in ? "SD card" : "No SD card", &inter_15_500, card_in ? theme::text : ORANGE, 16, 12);
  s_used = line(card, "", &inter_14_500, theme::muted, CW - 16 - 180, 13, 180, LV_TEXT_ALIGN_RIGHT);
  if (!card_in) {
    lv_obj_t *d = text(card,
                       snap.ram ? "Test storage in memory, erased on restart. Put a card in and restart."
                                : "Downloads need one. Put a card in and restart the board.",
                       &inter_13_500, theme::muted, 16, 38);
    lv_obj_set_width(d, CW - 32);
    return;
  }
  const double total = snap.sd_total ? (double)snap.sd_total : 1;
  const double used = (double)(snap.sd_total - snap.sd_free);
  double dl = (double)snap.downloads;
  if (dl > used) dl = used;
  const int bw = CW - 32;
  lv_obj_t *track = box(card, 16, 38, bw, 8, 4, theme::track);
  lv_obj_set_style_clip_corner(track, true, 0);
  const int w1 = (int)(bw * dl / total), w2 = (int)(bw * (used - dl) / total);
  if (w1 > 0) box(track, 0, 0, w1, 8, 0, BLUE);
  if (w2 > 0) box(track, w1 + (w1 > 0 ? 2 : 0), 0, w2, 8, 0, GREY);
  char a[16], b[40];
  box(card, 16, 59, 8, 8, 4, BLUE);
  fmt_bytes(a, sizeof a, dl);
  snprintf(b, sizeof b, "Downloads %s", a);
  text(card, b, &inter_13_500, theme::muted, 30, 54);
  box(card, 170, 59, 8, 8, 4, GREY);
  fmt_bytes(a, sizeof a, used - dl);
  snprintf(b, sizeof b, "Other %s", a);
  text(card, b, &inter_13_500, theme::muted, 184, 54);
}

void settings_screen(lv_obj_t *s) {
  header(s, "Settings", to_list);
  round_button(s, W - PAD - 44, 16, &ticon_power_20, theme::text, to_power);
  sd_box(s);
  char x[48];
  // Short enough for the row: only the limits that are set.
  if (v.down == 3 && v.up == 3) strlcpy(x, "None", sizeof x);
  else if (v.down == 3) snprintf(x, sizeof x, "Up %s", UP_VALUES[v.up]);
  else if (v.up == 3) snprintf(x, sizeof x, "Down %s", DOWN_LABELS[v.down]);
  else snprintf(x, sizeof x, "%s \xC2\xB7 %s", DOWN_LABELS[v.down], UP_VALUES[v.up]);
  setting_row(s, 160, "Speed limits", x, Screen::Limits);
  if (settings::SEED_RATIOS[v.seed] > 0) snprintf(x, sizeof x, "Until ratio %s", SEED_LABELS[v.seed]);
  else strlcpy(x, "Off", sizeof x);
  setting_row(s, 216, "Seeding", x, Screen::Seeding);
  setting_row(s, 272, "Running at once", RUN_LABELS[v.running], Screen::Running);
  snprintf(x, sizeof x, "%d%% \xC2\xB7 %s", v.brightness, SLEEP_WORDS[v.sleep]);
  setting_row(s, 328, "Screen", x, Screen::Display);
  setting_row(s, 384, "Web page", web::connected() ? web::ssid() : "Not connected", Screen::Web);
  settings_update();
  on_update(settings_update);
}

// ---- A card with a title row and pills ----

static lv_obj_t *pill_card(lv_obj_t *s, int y, const lv_image_dsc_t *img, uint32_t img_col, const char *title,
                           const char *value, const char *const *labels, int on, Click fn) {
  lv_obj_t *card = box(s, PAD, y, CW, 92, 18, theme::surface);
  int x = 16;
  if (img) {
    icon(card, img, img_col, 16, 13);
    x = 40;
  }
  text(card, title, &inter_15_500, theme::text, x, 12);
  line(card, value, &inter_14_500, theme::muted, CW - 12 - 150, 13, 150, LV_TEXT_ALIGN_RIGHT);
  pills(card, 16, 42, CW - 28, labels, 4, on, fn);
  return card;
}

static void set_down(int i) { v.down = i; settings::changed(); rebuild(); }
static void set_up(int i) { v.up = i; settings::changed(); rebuild(); }
static void set_night(int) { v.night = !v.night; settings::changed(); rebuild(); }

void limits(lv_obj_t *s) {
  header(s, "Speed limits", to_settings);
  pill_card(s, 70, &ticon_down_18, BLUE, "Download", v.down == 3 ? "No limit" : DOWN_LABELS[v.down], DOWN_LABELS, v.down,
            set_down);
  pill_card(s, 172, &ticon_up_18, GREEN, "Upload", v.up == 3 ? "No limit" : UP_VALUES[v.up], UP_LABELS, v.up, set_up);
  lv_obj_t *n = box(s, PAD, 274, CW, 92, 18, theme::surface);
  icon(n, &ticon_moon_18, PURPLE, 16, 13);
  text(n, "Slower at night", &inter_15_500, theme::text, 40, 12);
  line(n, "00:00 to 07:00", &inter_14_500, theme::muted, CW - 12 - 150, 13, 150, LV_TEXT_ALIGN_RIGHT);
  lv_obj_t *d = text(n, "Halves both limits overnight", &inter_13_500, theme::muted, 16, 50);
  lv_obj_set_width(d, CW - 16 - 80);
  toggle(n, CW - 12 - 52, 46, v.night);
  on_click(n, set_night);
}

static void set_seed(int i) { v.seed = i; settings::changed(); rebuild(); }

void seeding(lv_obj_t *s) {
  header(s, "Seeding", to_settings);
  pill_card(s, 70, &ticon_up_18, GREEN, "Stop at ratio", v.seed ? SEED_LABELS[v.seed] : "No seeding", SEED_LABELS, v.seed,
            set_seed);
  lv_obj_t *d = text(s,
                     "A finished download keeps uploading until it has sent this many times its size. "
                     "Off stops it as soon as it is complete. The change applies to torrents added from now on.",
                     &inter_13_500, theme::muted, PAD + 4, 176);
  lv_obj_set_width(d, CW - 8);
  lv_obj_set_style_text_line_space(d, 4, 0);
}

static void set_running(int i) { v.running = i; settings::changed(); rebuild(); }

void running(lv_obj_t *s) {
  header(s, "Running at once", to_settings);
  pill_card(s, 70, &ticon_down_18, BLUE, "Downloads", RUN_LABELS[v.running], RUN_LABELS, v.running, set_running);
  lv_obj_t *d = text(s, "More wait their turn. Fewer at once means each one finishes sooner.", &inter_13_500,
                     theme::muted, PAD + 4, 176);
  lv_obj_set_width(d, CW - 8);
  lv_obj_set_style_text_line_space(d, 4, 0);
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
  lv_obj_t *card = box(s, PAD, 70, CW, 84, 18, theme::surface);
  text(card, "Brightness", &inter_15_500, theme::text, 16, 12);
  b_value = line(card, "", &inter_14_500, theme::muted, CW - 16 - 60, 13, 60, LV_TEXT_ALIGN_RIGHT);
  lv_label_set_text_fmt(b_value, "%d%%", v.brightness);
  lv_obj_t *sl = lv_slider_create(card);
  lv_obj_set_pos(sl, 24, 50);
  lv_obj_set_size(sl, CW - 48, 4);
  lv_slider_set_range(sl, 1, 20);
  lv_slider_set_value(sl, v.brightness / 5, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(sl, c(theme::track), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(sl, c(BLUE), LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(sl, c(0xFFFFFF), LV_PART_KNOB);
  lv_obj_set_style_pad_all(sl, 6, LV_PART_KNOB);
  lv_obj_set_ext_click_area(sl, 16);
  lv_obj_add_event_cb(sl, bright, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_add_event_cb(sl, bright, LV_EVENT_RELEASED, nullptr);

  lv_obj_t *sc = box(s, PAD, 164, CW, 92, 18, theme::surface);
  text(sc, "Standby after", &inter_15_500, theme::text, 16, 12);
  line(sc, settings::SLEEPS[v.sleep] ? SLEEP_WORDS[v.sleep] : "Never", &inter_14_500, theme::muted, CW - 12 - 150, 13,
       150, LV_TEXT_ALIGN_RIGHT);
  pills(sc, 16, 42, CW - 28, SLEEP_LABELS, 4, v.sleep, set_sleep);
  lv_obj_t *d = text(s, "Standby shows the clock and the speeds, dimmed. A tap brings the list back; the PWR key turns the screen off.",
                     &inter_13_500, theme::muted, PAD + 4, 268);
  lv_obj_set_width(d, CW - 8);
  lv_obj_set_style_text_line_space(d, 4, 0);
}

}  // namespace tui
