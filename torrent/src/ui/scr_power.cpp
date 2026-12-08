// Settings > Power: the screen off, ejecting the card, restarting and switching
// off (power.h), with the battery or USB power above. Eject, Restart and Power
// off ask first; then the screen says what is happening while the engine saves
// its progress.
#include <stdio.h>

#include "../power.h"
#include "ui.h"

namespace tui {

static power::Action confirm = power::Action::None, shown_pending;
static bool shown_card;  // a card that can be ejected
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
  const power::Battery b = power::last();
  char t[48];
  if (b.present && b.percent >= 0)
    snprintf(t, sizeof t, "%d%%%s", b.percent, b.charging ? " \xC2\xB7 charging" : b.usb ? " \xC2\xB7 on USB" : "");
  else if (b.present) strlcpy(t, b.charging ? "Charging" : "On battery", sizeof t);
  else strlcpy(t, b.usb ? "USB" : "-", sizeof t);
  cap_set(l_batt, t);
}

static bool card_in() { return snap.sd && !snap.ram && !power::ejected(); }

static bool update() {
  if (power::pending() != shown_pending || card_in() != shown_card) return false;
  if (l_batt) batt_text();
  return true;
}

// A ruled row, 72 px: an icon, what it does, and a line about it in capitals.
static void row(lv_obj_t *s, int y, const lv_image_dsc_t *img, uint32_t color, const char *title, const char *sub,
                Click fn, int arg) {
  const int tx = NARROW ? 50 : 60;
  lv_obj_t *r = clear(s, 0, y, W, 72);
  hr(r, 0);
  icon(r, img, color, PAD, 25);
  line(r, title, &inter_17_600, col::INK, tx, 14, W - tx - PAD);
  cap_line(r, sub, col::SUB, tx, 41, W - tx - PAD);
  if (fn) on_click(r, fn, arg);
}

// What is happening, or being asked: an icon, a title and a paragraph, from the left.
static void notice(lv_obj_t *s, int y, const lv_image_dsc_t *img, uint32_t color, const char *title, const char *body) {
  icon(s, img, color, PAD, y);
  if (NARROW) {  // the title may take two lines
    lv_obj_t *t = text(s, title, &inter_22_600, col::INK, PAD, y + 50);
    lv_obj_set_width(t, CW);
    lv_obj_update_layout(t);
    para(s, body, col::SUB, PAD, y + 50 + lv_obj_get_height(t) + 12, CW);
    return;
  }
  line(s, title, &inter_22_600, col::INK, PAD, y + 50, CW);
  para(s, body, col::SUB, PAD, y + 88, CW);
}

void power_screen(lv_obj_t *s) {
  using power::Action;
  shown_pending = power::pending();
  shown_card = card_in();
  l_batt = nullptr;
  on_update(update);

  if (shown_pending == Action::Eject) {  // a few seconds, then the screen comes back
    notice(s, 120, &ticon_sd_32, col::WARN, "Ejecting the card",
           "Saving the downloads' progress. Don't take the card out yet.");
    return;
  }
  if (shown_pending != Action::None) {  // on its way: nothing to tap any more
    const bool off = shown_pending == Action::Off;
    notice(s, 120, off ? &ticon_power_32 : &ticon_restart_32, off ? col::WARN : col::ACC,
           off ? "Switching off" : "Restarting",
           off ? "Saving the downloads' progress. Press PWR to turn the board back on."
               : "Saving the downloads' progress. Back in a few seconds.");
    return;
  }

  header(s, "Power", to_settings);
  // Narrow: the battery under the title, and everything else that much lower.
  const int dy = NARROW ? 28 : 0;
  l_batt = NARROW ? cap_line(s, "", col::SUB, PAD, 76, CW) : cap_line(s, "", col::SUB, W - PAD - 200, 30, 200, LV_TEXT_ALIGN_RIGHT);
  batt_text();

  if (confirm != Action::None) {
    const bool off = confirm == Action::Off, eject = confirm == Action::Eject;
    hr(s, 76 + dy);
    notice(s, 104 + dy, off ? &ticon_power_32 : eject ? &ticon_sd_32 : &ticon_restart_32, off || eject ? col::WARN : col::ACC,
           off ? "Switch the board off?" : eject ? "Eject the SD card?" : "Restart the board?",
           off     ? "Downloads stop until you press PWR to turn it back on. Their progress is kept."
           : eject ? "Downloads stop and their progress is saved. They carry on after you put a card back in and restart."
                   : "Downloads pause for a few seconds and carry on where they were.");
    const char *yes = off ? "Switch off" : eject ? "Eject" : "Restart";
    const uint32_t yc = off || eject ? col::WARN : col::ACC;
    if (NARROW) {
      button(s, PAD, FOOT - 68, CW, 60, yes, nullptr, yc, Style::Solid, go);
      button(s, PAD, FOOT, CW, 60, "Cancel", nullptr, col::INK, Style::Plain, cancel);
      return;
    }
    const int bw = (W - 32 - 8) / 2;
    button(s, 16, FOOT, bw, 60, "Cancel", nullptr, col::INK, Style::Plain, cancel);
    button(s, 16 + bw + 8, FOOT, bw, 60, yes, nullptr, yc, Style::Solid, go);
    return;
  }

  // Four rows, 72 apart, from 76.
  // The narrow screen's lines are shorter.
  int y = 76 + dy;
  row(s, y, &ticon_screenoff_22, col::INK, "Screen off", NARROW ? "Tap wakes it" : "Touch or PWR wakes it", screen_off, 0);
  y += 72;
  if (shown_card) {
    row(s, y, &ticon_sd_22, col::INK, NARROW ? "Eject card" : "Eject SD card", NARROW ? "Unmounts it" : "Saves progress, unmounts it",
        ask, (int)Action::Eject);
    y += 72;
  } else if (power::ejected()) {
    row(s, y, &ticon_check_22, col::ACC, "Card ejected", NARROW ? "Safe to remove" : "Safe to take out. Restart after", nullptr, 0);
    y += 72;
  }
  row(s, y, &ticon_restart_22, col::INK, "Restart", NARROW ? "Saves first" : "Saves progress first", ask, (int)Action::Restart);
  y += 72;
  row(s, y, &ticon_power_22, col::WARN, "Power off", NARROW ? "PWR: back on" : "PWR turns it back on", ask, (int)Action::Off);
  hr(s, y + 72);
}

}  // namespace tui
