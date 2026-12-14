// Settings and the screens under it. Settings itself is the card's space and a
// row per group: Torrents, Screen, Wi-Fi (scr_network.cpp) and Web page
// (scr_web.cpp), with Lock and Power at the top. Torrents holds everything that
// controls the downloads: pausing or resuming them all, speed limits, seeding,
// how many run at once, and auto-add. Nothing here needs a swipe: every screen
// is a tap away and fits without scrolling.
#include <Arduino.h>
#include <stdio.h>

#include "../autoadd.h"
#include "../bulk.h"
#include "../host.h"
#include "../net.h"
#include "../settings.h"
#include "../web.h"
#include "ui.h"

namespace tui {

using settings::v;
static const char *const DOWN_LABELS[] = {"1 MB/s", "3 MB/s", "5 MB/s", "None"};
static const char *const UP_LABELS[] = {"100 KB", "500 KB", "1 MB", "None"};
static const char *const UP_VALUES[] = {"100 KB/s", "500 KB/s", "1 MB/s", "None"};
static const char *const SEED_LABELS[settings::SEEDS] = {"Off", "0.5", "1.0", "2.0", "Always"};
static const char *const RUN_LABELS[] = {"1", "2", "3", "4"};
static const char *const SLEEP_LABELS[] = {"30s", "1m", "5m", "Never"};
static const char *const SLEEP_WORDS[] = {"30 s", "1 min", "5 min", "never"};

static void to_settings(int) { show(Screen::Settings); }
static void to_torrents(int) { show(Screen::Torrents); }
static void to_list(int) { show(Screen::List); }
static void to_power(int) { show(Screen::Power); }
static void to_lock(int) { lock(); }
static void go(int s) { show((Screen)s); }

// A ruled row: its name, and what it is set to in capitals. Returns the value's label.
// NARROW: the value goes under the name.
static constexpr int ROW_H = NARROW ? 62 : 51;
// NARROW: the screens with buttons at the top right have their title under them, this much lower.
static constexpr int DY = NARROW ? 30 : 0;

static lv_obj_t *row(lv_obj_t *s, int y, const char *label, const char *value, Click fn, int arg,
                     uint32_t value_col = col::SUB, uint32_t label_col = col::INK) {
  lv_obj_t *r = clear(s, 0, y, W, ROW_H);
  hr(r, 0);
  text(r, label, &inter_17_600, label_col, PAD, NARROW ? 10 : 14);
  lv_obj_t *l = NARROW ? cap_line(r, value, value_col, PAD, 36, CW)
                       : cap_line(r, value, value_col, W - PAD - 180, 17, 180, LV_TEXT_ALIGN_RIGHT);
  on_click(r, fn, arg);
  return l;
}
static lv_obj_t *setting_row(lv_obj_t *s, int y, const char *label, const char *value, Screen to,
                             uint32_t value_col = col::SUB) {
  return row(s, y, label, value, go, (int)to, value_col);
}

// What the downloads are doing, short: "2 downloading", "1 paused".
static void torrents_text(char *b, size_t n) {
  const int r = bulk::count_running(snap), p = bulk::count_paused(snap);
  if (r) snprintf(b, n, "%d downloading", r);
  else if (p) snprintf(b, n, "%d paused", p);
  else if (snap.list.empty()) snprintf(b, n, "None");
  else snprintf(b, n, "%d torrent%s", (int)snap.list.size(), snap.list.size() == 1 ? "" : "s");
}

// ---- Settings -------------------------------------------------------------------------

static lv_obj_t *s_free, *s_torrents;
static bool s_online;

static bool settings_update() {
  if (web::connected() != s_online) return false;
  char a[16], x[48];
  fmt_bytes(a, sizeof a, (double)snap.sd_free);
  snprintf(x, sizeof x, "%s free", a);
  cap_set(s_free, snap.sd ? x : "");
  torrents_text(x, sizeof x);
  cap_set(s_torrents, x);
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
  // Back at the left; Lock (the screen off, a touch won't wake it) and Power at the right.
  const int px = W - (NARROW ? 10 : 16) - 48, lx = px - (NARROW ? 4 : 8) - 48;
  if (NARROW) {
    square_button(s, 10, 14, &ticon_left_22, col::INK, to_list);
    cap(s, "Settings", col::INK, PAD, 76, true);
  } else {
    header(s, "Settings", to_list, &ticon_left_22, lx - 8 - 78);
  }
  square_button(s, lx, 14, &ticon_lock_22, col::INK, to_lock);
  square_button(s, px, 14, &ticon_power_22, col::INK, to_power);
  sd_box(s);

  char x[48];
  int y = NARROW ? 212 + DY : 172;
  s_torrents = setting_row(s, y, "Torrents", "", Screen::Torrents);
  snprintf(x, sizeof x, "%d%% " DOT " %s", v.brightness, SLEEP_WORDS[v.sleep]);
  setting_row(s, y += ROW_H, "Screen", x, Screen::Display);
  s_online = web::connected();
  setting_row(s, y += ROW_H, "Wi-Fi", s_online ? web::ssid() : net::configured() ? "Reconnecting" : "Not set up",
              Screen::Network, s_online ? col::SUB : col::WARN);
  setting_row(s, y += ROW_H, "Web page", s_online ? TORRENT_HOST ".local" : "Needs Wi-Fi", Screen::Web);
  hr(s, y + ROW_H);
  settings_update();
  on_update(settings_update);
}

// ---- Torrents -------------------------------------------------------------------------

static lv_obj_t *t_state;
static bool t_pausing;  // the first row pauses (true) or resumes (false)
static bool t_any;      // there is something to pause or resume
static bool a_checked;  // Auto-add's Check now was tapped on this visit

static void tap_all(int) {
  if (t_pausing) bulk::pause_all(snap);
  else bulk::resume_all(snap);
}

static bool torrents_update() {
  const bool pausing = bulk::count_running(snap) > 0;
  if (pausing != t_pausing || (pausing || bulk::count_paused(snap) > 0) != t_any) return false;
  char x[48];
  torrents_text(x, sizeof x);
  cap_set(t_state, t_any ? x : "Nothing running");
  return true;
}

void torrents(lv_obj_t *s) {
  a_checked = false;  // auto-add's "nothing new" is for the visit it was checked on
  header(s, "Torrents", to_settings);
  t_pausing = bulk::count_running(snap) > 0;
  const bool any = t_any = t_pausing || bulk::count_paused(snap) > 0;
  char x[48];
  torrents_text(x, sizeof x);
  if (!any) strlcpy(x, "Nothing running", sizeof x);
  int y = 80;
  t_state = row(s, y, t_pausing || !any ? "Pause all" : "Resume all", x, tap_all, 0, any ? col::ACC : col::SUB,
                any ? col::INK : col::DIM);

  // Short enough for the row: only the limits that are set.
  if (v.down == 3 && v.up == 3) strlcpy(x, "None", sizeof x);
  else if (v.down == 3) snprintf(x, sizeof x, ARROW_UP " %s", UP_VALUES[v.up]);
  else if (v.up == 3) snprintf(x, sizeof x, ARROW_DOWN " %s", DOWN_LABELS[v.down]);
  else snprintf(x, sizeof x, ARROW_DOWN "%s " ARROW_UP "%s", DOWN_LABELS[v.down], UP_LABELS[v.up]);
  if (v.night) strlcat(x, " " DOT " night", sizeof x);
  setting_row(s, y += ROW_H, "Speed limits", x, Screen::Limits);

  const float r = settings::SEED_RATIOS[v.seed];
  if (r >= settings::SEED_NO_LIMIT) strlcpy(x, "No limit", sizeof x);
  else if (r > 0) snprintf(x, sizeof x, "To ratio %s", SEED_LABELS[v.seed]);
  else strlcpy(x, "Off", sizeof x);
  setting_row(s, y += ROW_H, "Seeding", x, Screen::Seeding);
  setting_row(s, y += ROW_H, "Running at once", RUN_LABELS[v.running], Screen::Running);

  const autoadd::Config a = autoadd::config();
  if (a.watch && a.rss) snprintf(x, sizeof x, "Folder " DOT " %d feed%s", (int)a.feeds.size(), a.feeds.size() == 1 ? "" : "s");
  else if (a.watch) strlcpy(x, "Watch folder", sizeof x);
  else if (a.rss) snprintf(x, sizeof x, "%d feed%s", (int)a.feeds.size(), a.feeds.size() == 1 ? "" : "s");
  else strlcpy(x, "Off", sizeof x);
  setting_row(s, y += ROW_H, "Auto-add", x, Screen::AutoAdd);
  hr(s, y + ROW_H);
  on_update(torrents_update);
}

// ---- A caption, what it is set to, and its choices ----

static void section(lv_obj_t *s, int y, const char *title, const char *value, const char *const *labels, int on,
                    Click fn, int n = 4) {
  cap(s, title, col::SUB, PAD, y);
  if (NARROW) {  // the value under the caption
    cap_line(s, value, col::INK, PAD, y + 20, CW, LV_TEXT_ALIGN_LEFT, true);
    pills(s, PAD, y + 46, CW, labels, n, on, fn);
    return;
  }
  cap_line(s, value, col::INK, W - PAD - 150, y, 150, LV_TEXT_ALIGN_RIGHT, true);
  pills(s, PAD, y + 26, CW, labels, n, on, fn);
}
// Where what follows a section of n choices at y goes.
static constexpr int after(int y, int n = 4) { return NARROW ? y + 46 + pills_h(n) + 20 : y + 98; }

static void set_down(int i) { v.down = i; settings::changed(); rebuild(); }
static void set_up(int i) { v.up = i; settings::changed(); rebuild(); }
static void set_night(int) { v.night = !v.night; settings::changed(); rebuild(); }

// A ruled row that turns something on and off: a title, a line under it, the toggle at the right.
static constexpr int TOGGLE_H = NARROW ? 124 : 84;
static void toggle_row(lv_obj_t *s, int y, const char *title, const char *sub, bool on, Click fn, int arg = 0) {
  lv_obj_t *n = clear(s, 0, y, W, TOGGLE_H);
  hr(n, 0);
  text(n, title, &inter_17_600, col::INK, PAD, 18);
  if (NARROW) {
    para(n, sub, col::SUB, PAD, 46, CW - 62);
    toggle(n, W - PAD - 52, 52, on);
  } else {
    cap_line(n, sub, col::SUB, PAD, 46, CW - 64);
    toggle(n, W - PAD - 52, 27, on);
  }
  on_click(n, fn, arg);
}

void limits(lv_obj_t *s) {
  header(s, NARROW ? "Limits" : "Speed limits", to_torrents);
  section(s, 80, ARROW_DOWN " Download", v.down == 3 ? "No limit" : DOWN_LABELS[v.down], DOWN_LABELS, v.down, set_down);
  section(s, NARROW ? after(80) : 182, ARROW_UP " Upload", v.up == 3 ? "No limit" : UP_VALUES[v.up], UP_LABELS, v.up,
          set_up);
  const int ny = NARROW ? after(after(80)) : 280;
  toggle_row(s, ny, "Slower at night", "Half speed, 00:00 to 07:00", v.night, set_night);
  hr(s, ny + TOGGLE_H - 1);
}

static void set_seed(int i) { v.seed = i; settings::changed(); rebuild(); }

void seeding(lv_obj_t *s) {
  header(s, "Seeding", to_torrents);
  const float r = settings::SEED_RATIOS[v.seed];
  section(s, 80, "Stop at ratio", r >= settings::SEED_NO_LIMIT ? "No limit" : r > 0 ? SEED_LABELS[v.seed] : "No seeding", SEED_LABELS,
          v.seed, set_seed, settings::SEEDS);
  para(s,
       "A finished download keeps uploading until it has sent this many times its size. "
       "Always: until you stop it or remove it. Off stops it as soon as it is complete. "
       "Applies to torrents added from now on.",
       col::SUB, PAD, NARROW ? after(80, settings::SEEDS) : 178, CW);
}

static void set_running(int i) { v.running = i; settings::changed(); rebuild(); }

void running(lv_obj_t *s) {
  header(s, NARROW ? "At once" : "Running at once", to_torrents);
  section(s, 80, "Downloads", RUN_LABELS[v.running], RUN_LABELS, v.running, set_running);
  para(s, "More wait their turn. Fewer at once means each one finishes sooner.", col::SUB, PAD, NARROW ? after(80) : 178,
       CW);
}

// ---- Auto-add: the watch folder and RSS feeds (autoadd.h) ----------------------------
// Turned on and off here; the folder's name and the feeds are typed on the web page.

static bool a_busy;
static std::string a_last, a_before;  // the log's newest line now, and when Check now was tapped

static void set_auto(int which) {
  autoadd::Config c = autoadd::config();
  if (which == 0) c.watch = !c.watch;
  else c.rss = !c.rss;
  std::string err;
  if (!autoadd::set(c, err)) Serial.printf("[autoadd] %s\n", err.c_str());
  rebuild();
}
static void check_now(int) {
  a_before = autoadd::last_line();
  a_checked = true;
  autoadd::check_now();
  rebuild();
}
static bool auto_update() { return autoadd::busy_now() == a_busy && autoadd::last_line() == a_last; }

void autoadd_screen(lv_obj_t *s) {
  header(s, "Auto-add", to_torrents);
  const autoadd::Config a = autoadd::config();
  a_busy = autoadd::busy_now();
  a_last = autoadd::last_line();
  char x[64];
  int y = 80;
  snprintf(x, sizeof x, "/%s on the card", a.dir.c_str());
  toggle_row(s, y, "Watch folder", x, a.watch, set_auto);
  y += TOGGLE_H;
  if (a.feeds.empty()) strlcpy(x, "Add feeds on the web page", sizeof x);
  else snprintf(x, sizeof x, "%d feed%s " DOT " every %d min", (int)a.feeds.size(), a.feeds.size() == 1 ? "" : "s",
                autoadd::EVERY[a.every]);
  toggle_row(s, y, "RSS feeds", x, a.rss, set_auto, 1);
  y += TOGGLE_H;
  hr(s, y);
  // The log only gets a line when something is added: say so when a check found nothing.
  const bool nothing = a_checked && !a_busy && a_last == a_before;
  if (nothing || !a_last.empty()) {
    cap(s, nothing ? "Checked just now" : "Last added", col::SUB, PAD, y + 16);
    para(s, nothing ? "Nothing new." : a_last.c_str(), col::INK, PAD, y + 40, CW);
  }
  if (a.watch || a.rss)
    button(s, PAD, FOOT, CW, 60, a_busy ? "Checking..." : "Check now", &ticon_retry_22, a_busy ? col::DIM : col::INK,
           Style::Plain, a_busy ? nullptr : check_now);
  on_update(auto_update);
}

// ---- Screen ---------------------------------------------------------------------------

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
