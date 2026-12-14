// The torrent screens (design/ESPTorrent-v3.html, "Signal"): square and
// full-bleed on black, lime for what is downloading, dot-matrix figures (Doto),
// capital monospace labels (JetBrains Mono) and Inter for names. Rows are ruled
// with 1 px hairlines rather than boxed: rounded corners and filled cards are
// what the software renderer is slowest at, and AMOLED lights only what is drawn.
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
#include "../fonts/fonts.h"
#include "ui/fonts/fonts.h"

namespace tui {

enum class Screen : uint8_t {
  List, Detail, Files, Add, Meta, Settings, Limits, Seeding, Running, Display, Standby, Web, Wifi, Power,
  Torrents, Network, AutoAdd  // new ones at the end: the serial digits 0-9 pick the first ten
};

// ---- Called from main ----
void begin();
void tick();               // from loop(): snapshots, notes from the engine, the clock, screen power
void key_boot();           // wake, and the downloads list
void key_pwr();            // the screen off and on
void lock();               // the screen off, and a touch doesn't turn it on (PWR or BOOT do)
// Lockdown, turned on and off from the web page only (off needs the password
// there). While it is on the board takes nothing from the touch screen or its
// keys: it shows the locked standby screen, whatever happens. The one thing
// the keys still do is show where the web page is: PWR pressed while BOOT is
// held (key_combo) puts the address on the screen for 20 seconds.
void lockdown(bool on);
bool locked_down();
void key_combo();
// The address the locked screen is showing ("" when none), and until when.
const char *lock_address();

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
void clock_label(lv_obj_t *l, bool stacked = false);  // updated every minute; cleared on each build. Stacked: hours over minutes
// The last 46 seconds of download speed, oldest first, and the most among them.
constexpr int HISTORY = 46;
int history(int *out);
// A 22 x 12 battery at x, y: filled to its charge, lime while charging, orange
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
void torrents(lv_obj_t *s);        // Settings > Torrents: pause all, limits, seeding, at once, auto-add
void autoadd_screen(lv_obj_t *s);  // the watch folder and RSS feeds, on and off
void network_screen(lv_obj_t *s);  // Settings > Wi-Fi: the network, the address, Tailscale
void limits(lv_obj_t *s);
void seeding(lv_obj_t *s);
void running(lv_obj_t *s);
void display_screen(lv_obj_t *s);
void web_screen(lv_obj_t *s);
void power_screen(lv_obj_t *s);
void wifi_screen(lv_obj_t *s);  // the setup hotspot and its QR code
void go_wifi(int = 0);           // opens the hotspot and that screen
void standby(lv_obj_t *s);

void files_reset();        // forget the picker's state (a new torrent)

// ---- Kit (kit.cpp) ----
// NARROW: the LCD 3.49 node's tall screen (172 x 640). Its layouts stack what
// sits side by side on the 368 x 448 AMOLED, in the same style.
#ifdef BOARD_LCD349
constexpr bool NARROW = true;
constexpr int W = 172, H = 640, PAD = 14, CW = W - 2 * PAD;
#else
constexpr bool NARROW = false;
constexpr int W = 368, H = 448, PAD = 20, CW = W - 2 * PAD;
#endif
constexpr int QR = NARROW ? 144 : 172;  // qr_box()'s side
constexpr int EDGE = 8;          // kept clear along the bottom edge, below the last button
constexpr int FOOT = H - EDGE - 4 - 60;  // where a 60 px bottom button starts
namespace col {
constexpr uint32_t BG = 0x000000, INK = 0xF3F3EE, SUB = 0x8F939A, DIM = 0x565A61;
constexpr uint32_t HAIR = 0x1F2124;   // the rules between rows
constexpr uint32_t LINE = 0x2E3136;   // a button's outline
constexpr uint32_t BLOCK = 0x17191B;  // a bar's track, a sheet
constexpr uint32_t PAUSED = 0x24272B; // a paused row's fill
constexpr uint32_t PRESS = 0x1A1C1F;  // under a finger
constexpr uint32_t ACC = 0xC6F135;    // lime: downloading, and the one thing to press
constexpr uint32_t UP = 0x7CC4FF;     // uploading
constexpr uint32_t WARN = 0xFF6A3D;
}  // namespace col
#define ARROW_DOWN "\xE2\x86\x93"
#define ARROW_UP "\xE2\x86\x91"
#define DOT "\xC2\xB7"
lv_color_t c(uint32_t hex);
lv_color_t tint(uint32_t hex, int pct = 14);  // hex over black at pct%, as CSS color-mix
lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, int r, uint32_t color);
lv_obj_t *clear(lv_obj_t *p, int x, int y, int w, int h);  // an empty, transparent box
lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color, int x, int y);
// A label w wide, aligned left, right or centre within it, cut with "..." when too long.
lv_obj_t *line(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color, int x, int y, int w,
               lv_text_align_t a = LV_TEXT_ALIGN_LEFT);
lv_obj_t *center(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color);  // in the middle of p
// A paragraph w wide, in Inter 15.
lv_obj_t *para(lv_obj_t *p, const char *s, uint32_t color, int x, int y, int w, lv_text_align_t a = LV_TEXT_ALIGN_LEFT);
// A label in capitals: the monospace at 14 px, spaced by 1. cap() sizes to its
// text; cap_line() is w wide and cut when too long. cap_set() changes the text.
lv_obj_t *cap(lv_obj_t *p, const char *s, uint32_t color, int x, int y, bool bold = false);
lv_obj_t *cap_line(lv_obj_t *p, const char *s, uint32_t color, int x, int y, int w,
                   lv_text_align_t a = LV_TEXT_ALIGN_LEFT, bool bold = false);
void cap_set(lv_obj_t *l, const char *s);
lv_obj_t *icon(lv_obj_t *p, const lv_image_dsc_t *img, uint32_t color, int x, int y);
int right_of(lv_obj_t *o);  // the x just past o, once laid out: where a figure's unit goes
lv_obj_t *hr(lv_obj_t *p, int y, int x = 0, int w = W);  // a hairline
lv_obj_t *vr(lv_obj_t *p, int x, int y, int h);
// A square-ended bar, filled to permille. bar_set() eases to a new value.
lv_obj_t *bar(lv_obj_t *p, int x, int y, int w, int h, int permille, uint32_t color, uint32_t track = col::BLOCK);
void bar_set(lv_obj_t *b, int permille, uint32_t color);
void ease_width(lv_obj_t *o, int w);  // o's width, over a quarter of a second
using Click = void (*)(int);
// Taps on o call fn(arg). With light, o also lights up under the finger.
void on_click(lv_obj_t *o, Click fn, int arg = 0, bool light = true);
// A 48 px outlined square with an icon: Back, Close, More.
lv_obj_t *square_button(lv_obj_t *p, int x, int y, const lv_image_dsc_t *img, uint32_t color, Click fn, int arg = 0);
// Back at the top left and the title beside it, in capitals.
void header(lv_obj_t *p, const char *title, Click back, const lv_image_dsc_t *back_icon = &ticon_left_22, int title_w = W - (NARROW ? 70 : 78) - PAD);
// A block button: outlined (Plain: its label in color; Tint: the outline too) or Solid (color, black label).
enum class Style : uint8_t { Plain, Tint, Solid };
lv_obj_t *button(lv_obj_t *p, int x, int y, int w, int h, const char *label, const lv_image_dsc_t *img, uint32_t color,
                 Style style, Click fn, int arg = 0);
// A row of n choices, `on` picked (solid lime). Narrow: two to a row, PILLS_H tall in all.
constexpr int pills_h(int n) { return NARROW && n > 2 ? (n + 1) / 2 * 54 - 6 : 48; }
void pills(lv_obj_t *p, int x, int y, int w, const char *const *labels, int n, int on, Click fn);
// Text tabs with a lime rule under the one that is on; they scroll sideways when too wide.
// counts (or null) are the figures after the labels; count_labels gets their labels, to update.
lv_obj_t *tabs(lv_obj_t *p, int y, const char *const *labels, const int *counts, int n, int on, Click fn,
               lv_obj_t **count_labels = nullptr);
lv_obj_t *toggle(lv_obj_t *p, int x, int y, bool on);
// The brightness slider: a 48 px block that fills, 5% to 100% in steps of 5 (its value is 1 to 20).
// on_change gets LV_EVENT_VALUE_CHANGED and LV_EVENT_RELEASED.
lv_obj_t *brightness_slider(lv_obj_t *p, int x, int y, int w, lv_event_cb_t on_change);
lv_obj_t *qr_box(lv_obj_t *p, int x, int y, const char *data);
// A ruled row h tall: a label, and its value in capitals at the right (NARROW: under it).
void fact(lv_obj_t *p, int y, const char *label, const char *value, uint32_t value_col, int h = NARROW ? 56 : 50);  // QR x QR, white, a QR code in it
lv_obj_t *fade_bottom(lv_obj_t *p, int y, int h);  // the list's soft lower edge
// A sheet over the screen: the screen dims, and a panel h tall sits on the bottom edge.
// Returns the panel; *root is what to delete. A tap outside calls close.
lv_obj_t *bottom_sheet(lv_obj_t *parent, int h, lv_obj_t **root, Click close);

// Colours and words for a state.
uint32_t state_color(const engine::Torrent &t);
const char *state_word(const engine::Torrent &t);
const lv_image_dsc_t *state_icon(const engine::Torrent &t, int size);

// Figures.
void fmt_bytes(char *b, size_t n, double v);  // "2.4 GB", "214 MB", "96 KB"
void fmt_speed(char *b, size_t n, int v);     // "1.8 MB/s"
// A figure of at most three characters and its unit, for the dot-matrix sizes: "2.4" "MB/S", "310" "KB/S".
void fig_speed(int v, char *num, size_t n, const char **unit);
void fig_bytes(double v, char *num, size_t n, const char **unit);  // "3.6" "GB"
void fmt_eta(char *b, size_t n, int64_t left, int speed);  // "4 min", "2 h 10 min", "" when unknown
int permille(int64_t done, int64_t total);

}  // namespace tui
