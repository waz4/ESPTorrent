// Settings > Power: the screen off, restarting and switching off (power.h),
// with the battery or USB power above. Restart and Power off ask first; then
// the screen says what is happening while the engine saves its progress.
#include <stdio.h>

#include "../power.h"
#include "ui.h"

namespace tui {

static constexpr uint32_t BLUE = 0x46B4FF, ORANGE = 0xFF8F45, RED = 0xFF6B6B;
static power::Action confirm = power::Action::None, shown_pending;
static lv_obj_t *l_batt;

static void to_settings(int) {
  confirm = power::Action::None;
  show(Screen::Settings);
}
static void screen_off(int) { key_pwr(); }
static void ask(int a) {
  confirm = (power::Action)a;
  rebuild();
}
static void cancel(int) {
  confirm = power::Action::None;
  rebuild();
}
static void go(int) {
  power::request(confirm);
  confirm = power::Action::None;
  rebuild();
}

static void batt_text() {
  const power::Battery b = power::battery();
  char t[48];
  if (b.present && b.percent >= 0)
    snprintf(t, sizeof t, "%d%%%s", b.percent, b.charging ? " \xC2\xB7 charging" : b.usb ? " \xC2\xB7 on USB" : "");
  else if (b.present) strlcpy(t, b.charging ? "Charging" : "On battery", sizeof t);
  else strlcpy(t, b.usb ? "USB" : "-", sizeof t);
  lv_label_set_text(l_batt, t);
}

static bool update() {
  if (power::pending() != shown_pending) return false;
  if (l_batt) batt_text();
  return true;
}

static void row(lv_obj_t *s, int y, const lv_image_dsc_t *img, uint32_t col, const char *title, const char *sub,
                Click fn, int arg) {
  lv_obj_t *r = box(s, PAD, y, CW, 72, 18, theme::surface);
  lv_obj_t *dot = box(r, 14, 14, 44, 44, 22, col);
  lv_obj_set_style_bg_color(dot, tint(col), 0);
  lv_obj_t *i = icon(dot, img, col, 0, 0);
  lv_obj_center(i);
  text(r, title, &inter_15_600, theme::text, 72, 15);
  line(r, sub, &inter_13_500, theme::muted, 72, 39, CW - 72 - 16);
  on_click(r, fn, arg);
}

void power_screen(lv_obj_t *s) {
  using power::Action;
  shown_pending = power::pending();
  l_batt = nullptr;
  on_update(update);

  if (shown_pending != Action::None) {  // on its way: nothing to tap any more
    const bool off = shown_pending == Action::Off;
    lv_obj_t *r = box(s, (W - 88) / 2, 130, 88, 88, 44, off ? RED : BLUE);
    lv_obj_set_style_bg_color(r, tint(off ? RED : BLUE), 0);
    lv_obj_t *i = icon(r, off ? &ticon_power_32 : &ticon_restart_32, off ? RED : BLUE, 0, 0);
    lv_obj_center(i);
    line(s, off ? "Switching off" : "Restarting", &inter_22_600, theme::text, PAD, 246, CW, LV_TEXT_ALIGN_CENTER);
    lv_obj_t *d = text(s, off ? "Saving the downloads' progress. Press PWR to turn the board back on."
                              : "Saving the downloads' progress. Back in a few seconds.",
                       &inter_14_500, theme::muted, 48, 284);
    lv_obj_set_width(d, W - 96);
    lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(d, 3, 0);
    return;
  }

  header(s, "Power", to_settings);
  lv_obj_t *b = box(s, PAD, 70, CW, 48, 18, theme::surface);
  text(b, "Power", &inter_15_500, theme::text, 16, 13);
  l_batt = line(b, "", &inter_14_500, theme::muted, CW - 16 - 200, 14, 200, LV_TEXT_ALIGN_RIGHT);
  batt_text();

  if (confirm != Action::None) {
    const bool off = confirm == Action::Off;
    const uint32_t col = off ? RED : BLUE;
    lv_obj_t *c = box(s, PAD, 128, CW, 200, 18, theme::surface);
    line(c, off ? "Switch the board off?" : "Restart the board?", &inter_17_600, theme::text, 16, 18, CW - 32);
    lv_obj_t *d = text(c,
                       off ? "Downloads stop until you press PWR to turn it back on. Their progress is kept."
                           : "Downloads pause for a few seconds and carry on where they were.",
                       &inter_14_500, theme::muted, 16, 50);
    lv_obj_set_width(d, CW - 32);
    lv_obj_set_style_text_line_space(d, 3, 0);
    const int bw = (CW - 32 - 8) / 2;
    button(c, 16, 200 - 16 - 52, bw, 52, "Cancel", nullptr, theme::text, Style::Plain, cancel);
    button(c, 16 + bw + 8, 200 - 16 - 52, bw, 52, off ? "Switch off" : "Restart", off ? &ticon_power_20 : &ticon_restart_20,
           col, Style::Tint, go);
    return;
  }

  row(s, 128, &ticon_screenoff_20, ORANGE, "Screen off", "Touch it or press PWR to wake it", screen_off, 0);
  row(s, 210, &ticon_restart_20, BLUE, "Restart", "Saves the downloads' progress first", ask, (int)Action::Restart);
  row(s, 292, &ticon_power_20, RED, "Power off", "Press PWR to turn it back on", ask, (int)Action::Off);
}

}  // namespace tui
