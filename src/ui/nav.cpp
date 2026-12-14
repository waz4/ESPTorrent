// Which screen is on show, building and updating it, the engine's notes, the
// screen's power (Standby after the sleep time, the PWR key) and the
// "Download finished" notice.
#include <Arduino.h>

#include <vector>

#include "../auth.h"
#include "../autoadd.h"
#include "../net.h"
#include "../power.h"
#include "../web.h"
#include "../settings.h"
#include "hal/display.h"
#include "hal/rtc.h"
#include "hal/touch.h"
#include "ui.h"
#include "ui/fade.h"

namespace tui {

std::string gid;
bool picking = false;
bool add_sd = false;
std::string add_error;
engine::Snapshot snap;

static Screen active = Screen::List, pending = Screen::List;
static bool queued = false, fade_next = false;
static Update update_fn = nullptr;
static lv_obj_t *scroll_obj = nullptr;
static std::vector<lv_obj_t *> clocks, stacked_clocks;

// "12:34", or "12" over "34" for a stacked one; dashes while the time is unknown.
static void clock_text(char *b, size_t n, bool stacked) {
  struct tm t;
  if (rtc::local(t)) snprintf(b, n, stacked ? "%02d\n%02d" : "%02d:%02d", t.tm_hour, t.tm_min);
  else snprintf(b, n, stacked ? "--\n--" : "--:--");
}
static long clock_minute = -2;
struct Batt {
  lv_obj_t *body, *fill, *nub;
};
static std::vector<Batt> batts;
static power::Battery batt_shown;

Screen current() { return active; }
void on_update(Update u) { update_fn = u; }
void scroller(lv_obj_t *o) { scroll_obj = o; }
void clock_label(lv_obj_t *l, bool stacked) {
  (stacked ? stacked_clocks : clocks).push_back(l);
  char b[8];
  clock_text(b, sizeof b, stacked);
  lv_label_set_text(l, b);
}

static void batt_set(const Batt &b, const power::Battery &v) {
  if (!v.present) {
    lv_obj_add_flag(b.body, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(b.nub, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_remove_flag(b.body, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_flag(b.nub, LV_OBJ_FLAG_HIDDEN);
  const int p = v.percent < 0 ? 0 : v.percent > 100 ? 100 : v.percent;
  const uint32_t fill = v.charging ? col::ACC : p <= 15 ? col::WARN : col::SUB;
  lv_obj_set_width(b.fill, p ? 1 + 15 * p / 100 : 0);
  lv_obj_set_style_bg_color(b.fill, c(fill), 0);
}

void battery_icon(lv_obj_t *p, int x, int y) {
  Batt b;
  b.body = clear(p, x, y, 20, 12);
  lv_obj_set_style_radius(b.body, 2, 0);
  lv_obj_set_style_border_width(b.body, 1, 0);
  lv_obj_set_style_border_color(b.body, c(col::SUB), 0);
  b.fill = box(b.body, 2, 2, 16, 8, 0, col::SUB);
  b.nub = box(p, x + 20, y + 4, 2, 4, 0, col::SUB);
  batts.push_back(b);
  batt_set(b, power::last());
}

bool torrent(engine::Torrent &out) { return engine::find(snap, gid, out); }

// The download speed, a sample a second, for the home screen's graph.
static int hist[HISTORY];
static int hist_next = 0;
int history(int *out) {
  int most = 0;
  for (int i = 0; i < HISTORY; i++) {
    out[i] = hist[(hist_next + i) % HISTORY];
    if (out[i] > most) most = out[i];
  }
  return most;
}

static void render(void *) {
  queued = false;
  const bool changed = active != pending;
  const int32_t keep = (!changed && scroll_obj) ? lv_obj_get_scroll_y(scroll_obj) : 0;
  active = pending;
  update_fn = nullptr;
  scroll_obj = nullptr;
  clocks.clear();
  stacked_clocks.clear();
  batts.clear();
  lv_obj_t *s = lv_obj_create(nullptr);
  lv_obj_remove_style_all(s);
  lv_obj_set_style_bg_color(s, c(col::BG), 0);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  switch (active) {
    case Screen::List: list(s); break;
    case Screen::Detail: detail(s); break;
    case Screen::Files: files(s); break;
    case Screen::Add: add(s); break;
    case Screen::Meta: meta(s); break;
    case Screen::Settings: settings_screen(s); break;
    case Screen::Limits: limits(s); break;
    case Screen::Seeding: seeding(s); break;
    case Screen::Running: running(s); break;
    case Screen::Display: display_screen(s); break;
    case Screen::Standby: standby(s); break;
    case Screen::Web: web_screen(s); break;
    case Screen::Wifi: wifi_screen(s); break;
    case Screen::Power: power_screen(s); break;
    case Screen::Torrents: torrents(s); break;
    case Screen::Network: network_screen(s); break;
    case Screen::AutoAdd: autoadd_screen(s); break;
  }
  if (scroll_obj && keep) {
    lv_obj_update_layout(scroll_obj);
    lv_obj_scroll_to_y(scroll_obj, keep, LV_ANIM_OFF);
  }
  if (changed && fade_next) ui::fade_to(s);
  else lv_screen_load_anim(s, LV_SCREEN_LOAD_ANIM_NONE, 0, 0, true);
  fade_next = false;
  Serial.printf("[ui] screen %u\n", (unsigned)active);
}

static bool lockdown_on = false;  // nothing from the touch screen or the keys (ui.h)

static void queue(Screen s, bool fade) {
  if (lockdown_on) s = Screen::Standby;  // whatever asks: a finished torrent, a magnet from a phone
  pending = s;
  fade_next = fade_next || fade;
  if (!queued) {
    queued = true;
    lv_async_call(render, nullptr);
  }
}
void show(Screen s) { queue(s, true); }
void rebuild() { queue(active, false); }

// ---- The finished notice (on the top layer, over any screen) -----------------------

static lv_obj_t *notice = nullptr;
static uint32_t notice_at = 0;
static std::string notice_gid;

// ---- Screen power --------------------------------------------------------------

static bool off = false;        // the PWR key turned the panel off
static bool wait_lift = false;  // LVGL gets touches back once the waking finger lifts
static bool locked = false;     // off from Settings' Lock: only PWR or BOOT turn it on
static uint8_t level = 0;

static void brightness() {
  uint8_t want = off ? 0 : (settings::v.brightness * 255 + 50) / 100;
  if (!off && active == Screen::Standby) want = want / 3 > 13 ? want / 3 : 13;
  if (want != level) {
    level = want;
    display::set_brightness(want);
  }
}

static void touch_to_lvgl(bool on) {
  if (lv_indev_t *t = touch::lv()) {
    if (!on) lv_indev_reset(t, nullptr);
    lv_indev_enable(t, on);
  }
}

static void wake() {
  if (lockdown_on) return;
  if (locked) return;  // not for a touch, a finished torrent or a phone
  lv_display_trigger_activity(nullptr);
  if (!off) return;
  off = false;
  wait_lift = touch::finger_down();
  if (!wait_lift) touch_to_lvgl(true);
  Serial.println("[screen] on");
}

void key_boot() {
  if (lockdown_on) return;
  locked = false;
  wake();
  if (active != Screen::List || pending != Screen::List) show(Screen::List);
}

void key_pwr() {
  if (lockdown_on) return;
  if (off) {
    locked = false;
    wake();
    return;
  }
  off = true;
  touch_to_lvgl(false);
  Serial.println("[screen] off");
}

// ---- Lockdown ----

static char address[64];
static uint32_t address_at = 0;

bool locked_down() { return lockdown_on; }
const char *lock_address() {
  if (address_at && millis() - address_at > 20000) address_at = 0;
  return address_at ? address : "";
}

void key_combo() {
  if (!lockdown_on) return;
  char u[96];
  web::url(u, sizeof u);
  size_t n = strlen(u);
  if (n && u[n - 1] == '/') u[--n] = 0;
  if (n > 7) strlcpy(address, u + 7, sizeof address);  // without "http://"
  else strlcpy(address, net::configured() ? "No Wi-Fi right now" : "Wi-Fi is not set up", sizeof address);
  address_at = millis() | 1;
  lv_display_trigger_activity(nullptr);
  Serial.printf("[lockdown] address shown: %s\n", address);
  if (active == Screen::Standby && !queued) rebuild();
}

void lockdown(bool on) {
  if (on == lockdown_on) return;
  Serial.printf("[lockdown] %s\n", on ? "on" : "off");
  if (on) {
    auth::drop_keys();  // sign-in QR codes already shown stop working
    net::setup_stop();  // and the setup hotspot closes
    if (notice) lv_obj_delete(notice);
    notice = nullptr;
    off = locked = wait_lift = false;  // the screen stays on, dimmed, to say it is locked
    address_at = 0;
    lockdown_on = true;
    power::long_press_off(false);  // holding PWR is a key too
    touch_to_lvgl(false);
    fade_next = true;
    if (active == Screen::Standby) rebuild();
    else queue(Screen::Standby, true);
  } else {
    lockdown_on = false;
    power::long_press_off(true);
    touch_to_lvgl(true);
    lv_display_trigger_activity(nullptr);
    show(Screen::List);
  }
}

void lock() {
  if (lockdown_on) return;
  if (!off) key_pwr();
  locked = true;
  Serial.println("[screen] locked");
}

static void power_tick() {
  static uint32_t polled = 0;
  const uint16_t sleep = settings::SLEEPS[settings::v.sleep];
  // Not over a file picker that is waiting for a choice: its torrent is paused until then.
  const bool choosing = picking && (active == Screen::Files || pending == Screen::Files);
  // Nor over the Wi-Fi setup's QR code, while a phone needs it.
  const bool wifi = active == Screen::Wifi || pending == Screen::Wifi;
  if (!off && sleep && !choosing && !wifi && active != Screen::Standby && pending != Screen::Standby &&
      lv_display_get_inactive_time(nullptr) >= sleep * 1000u)
    show(Screen::Standby);
  if ((off || wait_lift) && millis() - polled > 30) {
    polled = millis();
    const bool down = touch::finger_down();
    if (off && down) wake();
    else if (!off && wait_lift && !down) {
      wait_lift = false;
      touch_to_lvgl(true);
    }
  }
  brightness();
}

static void close_notice(int details) {
  if (notice) lv_obj_delete(notice);
  notice = nullptr;
  if (details) {
    gid = notice_gid;
    show(Screen::Detail);
  }
}

static void finished(const std::string &g) {
  engine::Snapshot s;
  engine::snapshot(s);
  engine::Torrent t;
  if (!engine::find(s, g, t)) return;
  if (lockdown_on) return;  // nothing to tap it away with
  wake();
  if (active == Screen::Standby) show(Screen::List);
  close_notice(0);
  notice_gid = g;
  notice_at = millis();
  const int sh = NARROW ? 360 : 256;
  lv_obj_t *panel = bottom_sheet(lv_layer_top(), sh, &notice, nullptr);
  cap_line(panel, NARROW ? "Finished" : "Download finished", col::ACC, PAD, 22, CW, LV_TEXT_ALIGN_LEFT, true);
  text(panel, "100", &doto_60, col::INK, PAD, 50);
  cap(panel, "%", col::SUB, PAD + 112, 77);
  char size[24], b[160];
  fmt_bytes(size, sizeof size, (double)t.total);
  const int dy = NARROW ? 30 : 0;  // the size goes under the figure
  if (NARROW) cap_line(panel, size, col::SUB, PAD, 104, CW);
  else cap_line(panel, size, col::SUB, W - PAD - 120, 77, 120, LV_TEXT_ALIGN_RIGHT);
  if (NARROW) para(panel, t.name.c_str(), col::INK, PAD, 108 + dy, CW);
  else line(panel, t.name.c_str(), &inter_17_600, col::INK, PAD, 108, CW);
  const float r = settings::SEED_RATIOS[settings::v.seed];
  if (r >= settings::SEED_NO_LIMIT) snprintf(b, sizeof b, NARROW ? "Seeding, no limit" : "Seeding, with no ratio limit");
  else if (r > 0) snprintf(b, sizeof b, NARROW ? "Seeding to %.1f" : "Seeding to ratio %.1f", r);
  else snprintf(b, sizeof b, "Saved to %s", engine::download_dir());
  if (NARROW) {
    lv_obj_t *n = lv_obj_get_child(panel, -1);  // the name, at most three lines
    lv_obj_set_height(n, 3 * 20);
    lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
    cap_line(panel, b, col::SUB, PAD, 206, CW);
    const int by = sh - EDGE - 4 - 52;
    button(panel, PAD, by - 52 - 8, CW, 52, "Details", nullptr, col::ACC, Style::Solid, close_notice, 1);
    button(panel, PAD, by, CW, 52, "Close", nullptr, col::INK, Style::Plain, close_notice, 0);
    return;
  }
  cap_line(panel, b, col::SUB, PAD, 136, CW);
  const int bw = (W - 32 - 8) / 2;
  button(panel, 16, sh - EDGE - 4 - 60, bw, 60, "Close", nullptr, col::INK, Style::Plain, close_notice, 0);
  button(panel, 16 + bw + 8, sh - EDGE - 4 - 60, bw, 60, "Details", nullptr, col::ACC, Style::Solid, close_notice, 1);
}

// ---- The engine's notes ------------------------------------------------------------

// The magnet whose file list the Meta screen waits for. Standby can take over
// while it comes; when it does, the board wakes for it.
static std::string meta_wait;
static bool waiting_here() {
  return off || active == Screen::Meta || pending == Screen::Meta || active == Screen::Standby ||
         pending == Screen::Standby;
}

static void handle(const engine::Note &n) {
  using engine::Event;
  if (autoadd::claim(n)) return;  // added by the watch folder or a feed: no picker, no screen change
  switch (n.event) {
    case Event::Added:
      // Added here (SD card) or from the phone: on to the file list, or the wait for it.
      if (n.from_phone) wake();
      gid = n.gid;
      add_error.clear();
      if (n.magnet) {
        meta_wait = n.gid;
        show(Screen::Meta);
      } else {
        picking = true;
        files_reset();
        show(Screen::Files);
      }
      break;
    case Event::FileList:
      if (meta_wait == n.old_gid && waiting_here()) {
        meta_wait.clear();
        wake();
        gid = n.gid;
        picking = true;
        files_reset();
        show(Screen::Files);
      }
      break;
    case Event::Finished:
      finished(n.gid);
      break;
    case Event::Moved:
      // Seeded again under a new GID: the screen showing it follows.
      if (gid == n.old_gid) gid = n.gid;
      if (notice_gid == n.old_gid) notice_gid = n.gid;
      break;
    case Event::AddFailed:
      add_error = "Could not add it. On a FAT32 card each file must be under 4 GB; exFAT has no limit.";
      if (active == Screen::Add) rebuild();
      break;
    case Event::MetaFailed:
      // Still waiting on its file list: drop it and say why on the Add screen.
      if (meta_wait == n.gid && waiting_here()) {
        meta_wait.clear();
        wake();
        engine::remove(n.gid, false);
        add_error = "A file in it is over 4 GB, too big for a FAT32 card. Format the card as exFAT for bigger files.";
        show(Screen::Add);
      }
      break;
    default: break;
  }
}

// ---- Main -----------------------------------------------------------------------------

void begin() {
  engine::snapshot(snap);
  level = 255;
  brightness();
  show(Screen::List);
  if (settings::lockdown()) lockdown(true);  // as it was before the restart
}

void tick() {
  static uint32_t polled = 0;
  engine::Note n;
  while (engine::poll(n)) handle(n);
  static uint32_t sampled = 0;
  if (millis() - sampled >= 1000) {
    sampled = millis();
    hist[hist_next] = snap.down;
    hist_next = (hist_next + 1) % HISTORY;
  }
  if (millis() - polled >= 250) {
    polled = millis();
    const uint32_t seq = snap.seq;
    engine::snapshot(snap);
    // Notes go out before the snapshot that shows them: one that came after the
    // first read (a seeded torrent's new GID) applies before this snapshot does.
    while (engine::poll(n)) handle(n);
    if (snap.seq != seq && !queued && update_fn && !update_fn()) rebuild();
  }
  struct tm t;
  const long m = rtc::local(t) ? t.tm_hour * 60 + t.tm_min : -1;
  if (m != clock_minute) {
    clock_minute = m;
    char b[8];
    clock_text(b, sizeof b, false);
    for (lv_obj_t *l : clocks) lv_label_set_text(l, b);
    clock_text(b, sizeof b, true);
    for (lv_obj_t *l : stacked_clocks) lv_label_set_text(l, b);
  }
  const power::Battery bv = power::last();
  if (bv != batt_shown) {
    batt_shown = bv;
    for (const Batt &b : batts) batt_set(b, bv);
  }
  if (notice && millis() - notice_at > 60000) close_notice(0);
  power_tick();
}

}  // namespace tui
