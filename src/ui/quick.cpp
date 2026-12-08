// Quick settings: a swipe up from the bottom edge, on any screen, pulls up a
// panel (as a phone's control centre) that follows the finger. It has the
// time and battery, Wi-Fi, pausing or resuming every download, the night
// limits, the screen off, brightness, the download limit, and the Power and
// Settings screens. Drag it down, or tap above it, to close it.
//
// It lives on the top layer, so it stays over screens being built and faded
// underneath. The handle is an 18 px strip along the bottom edge: the screens'
// bottom buttons end 18 px above it.
#include <Arduino.h>
#include <stdio.h>
#include <src/misc/cache/instance/lv_image_cache.h>  // lv_image_cache_drop

#include "../net.h"
#include "../power.h"
#include "../settings.h"
#include "hal/rtc.h"
#include "ui.h"

namespace tui {

// NARROW: the tiles one to a row, shorter, and the sheet taller.
static constexpr int SH = NARROW ? 600 : 440, MARGIN = 0;
static constexpr int TILE_H = NARROW ? 56 : 70;    // the panel, the full width of the screen
static constexpr int OPEN_Y = H - MARGIN - SH, CLOSED_Y = H;
static constexpr int SW = W - 2 * MARGIN, IP = NARROW ? 12 : 16, IW = SW - 2 * IP;  // inner padding and width
static const char *const LIMIT_LABELS[] = {"1 MB", "3 MB", "5 MB", "None"};

static lv_obj_t *edge, *dim, *sheet;
static lv_obj_t *l_time, *l_batt, *l_dl_sub;
static int drag_from = 0, sheet_from = 0;
static bool dragging = false;

static lv_point_t point() {
  lv_point_t p{0, 0};
  if (lv_indev_t *i = lv_indev_active()) lv_indev_get_point(i, &p);
  return p;
}

// ---- Where the panel is -------------------------------------------------------------
//
// Moving the live sheet redraws every tile, label and rounded corner in it each
// frame, which the panel can't keep up with. While it slides, a picture of it
// (one RGB565 copy; the screen is black round its corners) moves instead, and
// the live sheet waits below the screen. It comes back once the panel is open.

static lv_obj_t *pic;          // the picture, shown while sliding
static lv_draw_buf_t *shot;    // what it shows
static constexpr int PARK = H + 8;
static int anim_var;           // the slide's lv_anim key (the moving object changes)
static uint32_t slide_at;
static int frames;

static bool on_picture() { return pic && !lv_obj_has_flag(pic, LV_OBJ_FLAG_HIDDEN); }
static lv_obj_t *moving() { return on_picture() ? pic : sheet; }
static int32_t at_y() { return lv_obj_get_y(moving()); }

static void drop_shot() {
  if (!shot) return;
  lv_image_cache_drop(shot);
  lv_draw_buf_destroy(shot);
  shot = nullptr;
}

static void to_picture() {
  if (!sheet || on_picture()) return;
  lv_obj_update_layout(sheet);
  lv_draw_buf_t *s = lv_snapshot_take(sheet, LV_COLOR_FORMAT_RGB565);
  if (!s) return;  // no memory for it: the live sheet slides
  lv_image_set_src(pic, s);
  drop_shot();
  shot = s;
  lv_obj_set_y(pic, lv_obj_get_y(sheet));
  lv_obj_remove_flag(pic, LV_OBJ_FLAG_HIDDEN);
  // Moved away, not hidden: it may be the object a finger is pressing.
  lv_obj_set_y(sheet, PARK);
}

static void to_live() {
  if (!on_picture()) return;
  lv_obj_set_y(sheet, lv_obj_get_y(pic));
  lv_obj_add_flag(pic, LV_OBJ_FLAG_HIDDEN);
}

static void place(int32_t y) {
  if (!sheet) return;
  if (y < OPEN_Y) y = OPEN_Y;
  if (y > CLOSED_Y) y = CLOSED_Y;
  lv_obj_set_y(moving(), y);
}

static void anim_y(void *, int32_t y) {
  frames++;
  place(y);
}

static void destroy() {
  lv_anim_delete(&anim_var, anim_y);
  if (dim) lv_obj_delete(dim);  // the sheet and the picture are its children
  drop_shot();
  dim = sheet = pic = l_time = l_batt = l_dl_sub = nullptr;
}

static void anim_done(lv_anim_t *a) {
  Serial.printf("[quick] %s in %u ms, %d frames\n", lv_anim_get_user_data(a) ? "closed" : "opened",
                (unsigned)(millis() - slide_at), frames);
  if (lv_anim_get_user_data(a)) destroy();  // it was closing
  else to_live();
}

static void slide(bool open) {
  if (!sheet) return;
  lv_anim_delete(&anim_var, anim_y);
  to_picture();
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, &anim_var);
  lv_anim_set_exec_cb(&a, anim_y);
  const int32_t from = at_y(), to = open ? OPEN_Y : CLOSED_Y;
  lv_anim_set_values(&a, from, to);
  lv_anim_set_duration(&a, 80 + 200 * (from > to ? from - to : to - from) / (CLOSED_Y - OPEN_Y));
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_user_data(&a, open ? nullptr : (void *)1);
  lv_anim_set_completed_cb(&a, anim_done);
  slide_at = millis();
  frames = 0;
  lv_anim_start(&a);
}

static void close_now(int = 0) { slide(false); }

// ---- What is in it ---------------------------------------------------------------------

static void status_text() {
  if (!l_time) return;
  struct tm t;
  char b[40];
  if (rtc::local(t)) snprintf(b, sizeof b, "%02d:%02d", t.tm_hour, t.tm_min);
  else snprintf(b, sizeof b, "--:--");
  cap_set(l_time, b);
  const power::Battery v = power::last();
  if (v.present && v.percent >= 0)
    snprintf(b, sizeof b, "%d%%%s", v.percent, v.charging ? " \xC2\xB7 charging" : "");
  else snprintf(b, sizeof b, "%s", v.usb ? "On USB" : "");
  cap_set(l_batt, b);
}

static int active_count() {
  int n = 0;
  for (const engine::Torrent &t : snap.list)
    if (t.state == engine::State::Downloading || t.state == engine::State::Waiting ||
        t.state == engine::State::Metadata || t.state == engine::State::Seeding)
      n++;
  return n;
}
static int paused_count() {
  int n = 0;
  for (const engine::Torrent &t : snap.list)
    if (t.state == engine::State::Paused && !t.choosing) n++;
  return n;
}

static void build();
// Not from inside a control's own click: build() deletes it.
static void build_later() { lv_async_call([](void *) { build(); }, nullptr); }

static void tap_wifi(int) {
  close_now();
  show(Screen::Web);
}
static void tap_downloads(int) {
  if (active_count()) {
    for (const engine::Torrent &t : snap.list)
      if (t.state == engine::State::Downloading || t.state == engine::State::Waiting ||
          t.state == engine::State::Metadata)
        engine::pause(t.gid);
  } else {
    for (const engine::Torrent &t : snap.list)
      if (t.state == engine::State::Paused && !t.choosing) engine::resume(t.gid);
  }
}
static void tap_night(int) {
  settings::v.night = !settings::v.night;
  settings::changed();
  build_later();
}
static void tap_lock(int) {
  destroy();  // from its own click: LVGL is done with the tile once this returns
  lock();
}
static void tap_limit(int i) {
  settings::v.down = i;
  settings::changed();
  build_later();
}
static void tap_power(int) {
  close_now();
  show(Screen::Power);
}
static void tap_settings(int) {
  close_now();
  show(Screen::Settings);
}

static lv_obj_t *l_bright;
static void bright(lv_event_t *e) {
  lv_obj_t *sl = (lv_obj_t *)lv_event_get_target(e);
  settings::v.brightness = lv_slider_get_value(sl) * 5;
  lv_label_set_text_fmt(l_bright, "%d%%", settings::v.brightness);
  if (lv_event_get_code(e) == LV_EVENT_RELEASED) settings::changed();
}

// A tile: an icon, a title and a line under it in capitals. Outlined; solid lime
// with black text when on.
static lv_obj_t *tile(int x, int y, const lv_image_dsc_t *img, bool on, const char *title, const char *sub, Click fn) {
  const int tw = NARROW ? IW : (IW - 8) / 2;
  lv_obj_t *t = clear(sheet, x, y, tw, TILE_H);
  lv_obj_set_style_radius(t, 4, 0);
  if (on) {
    lv_obj_set_style_bg_color(t, c(col::ACC), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
  } else {
    lv_obj_set_style_border_width(t, 1, 0);
    lv_obj_set_style_border_color(t, c(col::LINE), 0);
  }
  const int dy = NARROW ? -7 : 0;
  icon(t, img, on ? 0x000000 : col::INK, 14, 24 + dy);
  line(t, title, &inter_15_600, on ? 0x000000 : col::INK, 48, 14 + dy, tw - 56);
  lv_obj_t *s = cap_line(t, sub, on ? 0x000000 : col::SUB, 48, 39 + dy, tw - 56);
  on_click(t, fn);
  return s;
}

static void downloads_sub() {
  if (!l_dl_sub) return;
  const int a = active_count(), p = paused_count();
  char b[32];
  if (a) snprintf(b, sizeof b, "%d running", a);
  else if (p) snprintf(b, sizeof b, "%d paused", p);
  else snprintf(b, sizeof b, "Nothing on");
  cap_set(l_dl_sub, b);
}

static int built_active = -1;
static int built_down = -1, built_night = -1;  // as drawn: the web page can change them

static void build() {
  if (!sheet) return;
  lv_obj_clean(sheet);
  const int tw = (IW - 8) / 2;

  box(sheet, (SW - 40) / 2, 9, 40, 4, 0, col::LINE);  // the grabber
  l_time = cap(sheet, "", col::INK, IP + 2, 24, true);
  const int bw_ = NARROW ? 90 : 180;
  l_batt = cap_line(sheet, "", col::SUB, SW - IP - 2 - bw_, 24, bw_, LV_TEXT_ALIGN_RIGHT);
  status_text();

  int y = 54;
  // Where the second tile of a pair goes, and how far down the next pair is.
  const int x2 = NARROW ? IP : IP + tw + 8, dy2 = NARROW ? TILE_H + 6 : 0, step = NARROW ? TILE_H + 6 : TILE_H + 8;
  const bool wifi = net::connected();
  tile(IP, y, &ticon_wifi_22, wifi, "Wi-Fi", wifi ? net::ssid() : "Not connected", tap_wifi);
  built_active = active_count();
  built_down = settings::v.down;
  built_night = settings::v.night;
  const bool running = built_active > 0;
  l_dl_sub = tile(x2, y + dy2, running ? &ticon_pause_22 : &ticon_play_22, false,
                  running ? "Pause all" : "Resume all", "", tap_downloads);
  downloads_sub();
  y += step + dy2;
  tile(IP, y, &ticon_moon_22, settings::v.night, "Night", settings::v.night ? "Half, 0-7 h" : "Off", tap_night);
  tile(x2, y + dy2, &ticon_lock_22, false, "Lock", "PWR unlocks", tap_lock);
  y += step + dy2 + (NARROW ? 6 : 4);

  cap(sheet, "Brightness", col::SUB, IP + 2, y);
  l_bright = cap_line(sheet, "", col::INK, SW - IP - 2 - 60, y, 60, LV_TEXT_ALIGN_RIGHT, true);
  lv_label_set_text_fmt(l_bright, "%d%%", settings::v.brightness);
  brightness_slider(sheet, IP, y + 24, IW, bright);
  y += 24 + 48 + 12;

  cap(sheet, ARROW_DOWN " Limit", col::SUB, IP + 2, y);
  pills(sheet, IP, y + 24, IW, LIMIT_LABELS, 4, settings::v.down, tap_limit);
  y += 24 + pills_h(4) + 12;

  // Narrow: the two buttons are their icons alone.
  const int bw = (IW - 8) / 2;
  button(sheet, IP, y, bw, 48, NARROW ? nullptr : "Power", &ticon_power_20, col::INK, Style::Plain, tap_power);
  button(sheet, IP + bw + 8, y, bw, 48, NARROW ? nullptr : "Settings", &ticon_sliders_20, col::INK, Style::Plain,
         tap_settings);
}

// ---- Dragging ---------------------------------------------------------------------------

static void make() {
  if (sheet) return;
  dim = clear(lv_layer_top(), 0, 0, W, H);
  lv_obj_add_flag(dim, LV_OBJ_FLAG_CLICKABLE);  // nothing under it takes a tap
  lv_obj_add_event_cb(dim, [](lv_event_t *) { close_now(); }, LV_EVENT_CLICKED, nullptr);
  sheet = box(dim, MARGIN, CLOSED_Y, SW, SH, 0, 0x0D0E0F);
  lv_obj_set_style_border_side(sheet, LV_BORDER_SIDE_TOP, 0);
  lv_obj_set_style_border_width(sheet, 1, 0);
  lv_obj_set_style_border_color(sheet, c(col::LINE), 0);
  lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(sheet, LV_OBJ_FLAG_PRESS_LOCK);
  build();
  pic = lv_image_create(dim);
  lv_obj_set_pos(pic, MARGIN, CLOSED_Y);
  lv_obj_add_flag(pic, LV_OBJ_FLAG_HIDDEN);
  to_picture();
  // Dragged down by any part that is not a control: closes past a third.
  lv_obj_add_event_cb(
      sheet,
      [](lv_event_t *e) {
        const lv_event_code_t code = lv_event_get_code(e);
        const lv_point_t p = point();
        if (code == LV_EVENT_PRESSED) {
          drag_from = p.y;
          sheet_from = lv_obj_get_y(sheet);
        } else if (code == LV_EVENT_PRESSING) {
          const int dy = p.y - drag_from;
          if (dy > 6) to_picture();  // a drag, not a tap
          if (on_picture()) place(sheet_from + (dy > 0 ? dy : 0));
        } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && on_picture()) {
          slide(at_y() - OPEN_Y < SH / 3);
        }
      },
      LV_EVENT_ALL, nullptr);
  lv_obj_move_foreground(dim);  // over the handle and any notice
}

static void edge_event(lv_event_t *e) {
  const lv_event_code_t code = lv_event_get_code(e);
  const lv_point_t p = point();
  if (code == LV_EVENT_PRESSED) {
    drag_from = p.y;
    dragging = false;
  } else if (code == LV_EVENT_PRESSING) {
    if (!dragging && drag_from - p.y > 8 && !locked_down()) {
      dragging = true;
      lv_display_trigger_activity(nullptr);
      make();
    }
    if (dragging) place(p.y - 24);  // the panel's top just above the finger
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    if (dragging) {
      dragging = false;
      slide(at_y() < H - 90);
      // Off standby only now: the fade holds the loop, and mid-drag it lost the swipe.
      if (current() == Screen::Standby) show(Screen::List);
    }
  }
}

void quick_begin() {
  edge = clear(lv_layer_top(), 0, H - EDGE, W, EDGE);
  lv_obj_add_flag(edge, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(edge, LV_OBJ_FLAG_PRESS_LOCK);
  box(edge, (W - 90) / 2, EDGE - 8, 90, 4, 0, 0x3A3E44);  // the handle you see
  lv_obj_add_event_cb(edge, edge_event, LV_EVENT_ALL, nullptr);
}

// From tick(): the panel's figures, and the handle kept above new overlays.
void quick_tick() {
  static uint32_t at = 0;
  if (millis() - at < 500) return;
  at = millis();
  if (!sheet) {
    lv_obj_move_foreground(edge);
    return;
  }
  status_text();
  if ((active_count() > 0) != (built_active > 0) || settings::v.down != built_down || settings::v.night != built_night)
    build();
  else downloads_sub();
}

bool quick_open() { return sheet != nullptr; }
void quick_close() {
  dragging = false;
  destroy();
}

}  // namespace tui
