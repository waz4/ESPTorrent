// The torrent screens (design/torrent/ESPTorrent.html), drawn with the AC
// remote's theme, fonts and fade.
//
// Each screen is built whole when it is shown. While it is on show, update()
// changes its figures in place once a second; when what it shows changes shape
// (a torrent added, a state changed), it is built again, keeping its scroll.
#pragma once

#include <lvgl.h>
#include <string.h>

#include <string>

#include "../engine.h"
#include "../icons/icons.h"
#include "ui/fonts/fonts.h"
#include "ui/theme.h"

namespace tui {

enum class Screen : uint8_t {
  List, Detail, Files, Add, Meta, Settings, Limits, Seeding, Running, Display, Standby, Web, Wifi, Power
};

// ---- Called from main ----
void begin();
void tick();               // from loop(): snapshots, notes from the engine, the clock, screen power
void key_boot();           // wake, and the downloads list
void key_pwr();            // the screen off and on
void lock();               // the screen off, and a touch doesn't turn it on (PWR or BOOT do)

// ---- Navigation (nav.cpp) ----
void show(Screen s);       // fades to s
void rebuild();            // builds the current screen again, no fade
Screen current();
extern std::string gid;    // the torrent Detail, Files and Meta are about
extern bool picking;       // Files belongs to adding a torrent (Start, X) rather than Details (Done)
extern bool add_sd;        // the Add screen's SD card tab
extern engine::Snapshot snap;
bool torrent(engine::Torrent &out);  // the torrent `gid`, from snap
void remove_sheet();       // the Manage sheet, over Details
void clock_label(lv_obj_t *l);  // updated every minute; cleared on each build
// A 22 x 12 battery at x, y: filled to its charge, green while charging, red
// when low; hidden with no battery. Kept current like the clock.
void battery_icon(lv_obj_t *p, int x, int y);

// Set by a builder: the in-place update for its screen. Return false to have it built again.
using Update = bool (*)();
void on_update(Update u);
void scroller(lv_obj_t *o);  // the screen's scrolling part, whose place a rebuild keeps
extern std::string add_error;  // shown on the Add screen after a failed add

// ---- Screens ----
void list(lv_obj_t *s);
void detail(lv_obj_t *s);
void files(lv_obj_t *s);
void add(lv_obj_t *s);
void meta(lv_obj_t *s);
void settings_screen(lv_obj_t *s);
void limits(lv_obj_t *s);
void seeding(lv_obj_t *s);
void running(lv_obj_t *s);
void display_screen(lv_obj_t *s);
void web_screen(lv_obj_t *s);
void power_screen(lv_obj_t *s);
void wifi_screen(lv_obj_t *s);  // the setup hotspot and its QR code
void go_wifi(int = 0);           // opens the hotspot and that screen
void standby(lv_obj_t *s);

// ---- Quick settings (quick.cpp): a swipe up from the bottom edge ----
void quick_begin();  // once, from begin()
void quick_tick();   // from tick()
bool quick_open();
void files_reset();        // forget the picker's state (a new torrent)

// ---- Kit (kit.cpp) ----
constexpr int W = 368, H = 448, PAD = 20, CW = W - 2 * PAD;
lv_color_t c(uint32_t hex);
lv_color_t tint(uint32_t hex, int pct = 14);  // hex over black at pct%, as CSS color-mix
lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, int r, uint32_t color);
lv_obj_t *clear(lv_obj_t *p, int x, int y, int w, int h);  // an empty, transparent box
lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color, int x, int y);
// A label w wide, aligned left, right or centre within it, cut with "..." when too long.
lv_obj_t *line(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color, int x, int y, int w,
               lv_text_align_t a = LV_TEXT_ALIGN_LEFT);
lv_obj_t *center(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color);  // in the middle of p
lv_obj_t *icon(lv_obj_t *p, const lv_image_dsc_t *img, uint32_t color, int x, int y);
lv_obj_t *bar(lv_obj_t *p, int x, int y, int w, int h, int permille, uint32_t color, uint32_t track = 0x22262D);
void bar_set(lv_obj_t *b, int permille, uint32_t color);
using Click = void (*)(int);
void on_click(lv_obj_t *o, Click fn, int arg = 0);
lv_obj_t *round_button(lv_obj_t *p, int x, int y, const lv_image_dsc_t *img, uint32_t color, Click fn, int arg = 0);
void header(lv_obj_t *p, const char *title, Click back, const lv_image_dsc_t *back_icon = &ticon_left_22, int title_w = CW - 54);
// A 52 px button: tinted (accent over black), plain (surface2) or solid (accent, black text).
enum class Style : uint8_t { Plain, Tint, Solid };
lv_obj_t *button(lv_obj_t *p, int x, int y, int w, int h, const char *label, const lv_image_dsc_t *img, uint32_t color,
                 Style style, Click fn, int arg = 0);
// A row of choice pills (AC "Screen sleep"): n of them, `on` picked.
void pills(lv_obj_t *p, int x, int y, int w, const char *const *labels, int n, int on, Click fn);
lv_obj_t *toggle(lv_obj_t *p, int x, int y, bool on);
lv_obj_t *qr_box(lv_obj_t *p, int x, int y, const char *data);  // 172 x 172, white, a QR code in it
lv_obj_t *fade_bottom(lv_obj_t *p, int x, int y, int w, int h);  // the list's soft lower edge

// Colours and words for a state.
uint32_t state_color(const engine::Torrent &t);
const char *state_word(const engine::Torrent &t);
const lv_image_dsc_t *state_icon(const engine::Torrent &t, int size);

// Figures.
void fmt_bytes(char *b, size_t n, double v);  // "2.4 GB", "214 MB", "96 KB"
void fmt_speed(char *b, size_t n, int v);     // "1.8 MB/s"
void fmt_eta(char *b, size_t n, int64_t left, int speed);  // "4 min", "2 h 10 min", "" when unknown
int permille(int64_t done, int64_t total);

}  // namespace tui
