// Torrents, the home screen. Under the clock line everything scrolls: the
// download speed in dot matrix over a graph of its last 46 seconds, the upload
// speed and free space beside it, the filters, then a ruled row per torrent,
// newest first.
//
// A downloading row is its own progress bar: solid lime up to its percent, with
// the text black where the lime covers it. That is the row's labels a second
// time, in black, inside a lime box as wide as the progress: a box clips its
// children, so no layer or mask is drawn. Paused rows fill in dark grey behind
// their text; the rest end in their state's icon.
#include <ctype.h>
#include <stdio.h>

#include <vector>

#include "../web.h"
#include "ui.h"

namespace tui {

static constexpr int TOP = 34;                       // the clock line's height
// NARROW: Up and Free go under the figure as two ruled rows, and a row's
// percent goes beside its second line, in capitals, rather than in dot matrix.
static constexpr int GRAPH_Y = NARROW ? 190 : 136, GRAPH_H = 44, TABS_Y = GRAPH_Y + GRAPH_H + (NARROW ? 4 : 0),
                     LIST_Y = TABS_Y + 44;
static constexpr int ROW_H = NARROW ? 72 : 76;
static constexpr int PCT_W = NARROW ? 44 : 108;      // room for "100" in the 60 px dot matrix
static constexpr int NAME_W = NARROW ? CW : W - PAD - 36 - PCT_W - 8, WIDE_W = NARROW ? CW : W - PAD - 28 - PAD - 12;
static constexpr int BAR_STEP = NARROW ? 3 : 8, BAR_W = NARROW ? 2 : 6;  // the graph's bars
static lv_obj_t *l_clock;

struct Card {
  std::string gid;
  engine::State state;
  bool choosing, checking;
  lv_obj_t *fill;                     // the progress, or null for a row without a percent
  lv_obj_t *name[2], *meta[2], *pct[2];  // [1]: the black copies inside a lime fill, or null
};
static std::vector<Card> cards;
static lv_obj_t *l_num, *l_unit, *l_up, *l_free, *l_free_cap, *l_top, *wifi, *graph;
static bool built_empty, built_sd;

// The filters, the same as the web page's.
enum Filter { All, Ongoing, Completed, Stopped, NotStarted, FILTERS };
static const char *const FILTER_NAMES[FILTERS] = {"All", "Ongoing", "Done", "Stopped", "New"};
static const char *const FILTER_NONE[FILTERS] = {"", "Nothing downloading", "Nothing finished yet", "Nothing stopped",
                                                 "Nothing waiting to start"};
static int filter = All;
static lv_obj_t *counts[FILTERS];

static Filter kind(const engine::Torrent &t) {
  using engine::State;
  switch (t.state) {
    case State::Done:
    case State::Seeding: return Completed;
    case State::Error: return Stopped;
    case State::Paused: return t.choosing ? NotStarted : Stopped;
    case State::Waiting: return t.done > 0 ? Ongoing : NotStarted;
    default: return Ongoing;  // Metadata, Downloading
  }
}

static bool shown(const engine::Torrent &t) { return filter == All || kind(t) == filter; }

static void set_filter(int f) {
  if (f == filter) return;
  filter = f;
  rebuild();
}

static void count_text() {
  int n[FILTERS] = {(int)snap.list.size()};
  for (const engine::Torrent &t : snap.list) n[kind(t)]++;
  char b[8];
  for (int f = 0; f < FILTERS; f++) {
    snprintf(b, sizeof b, "%d", n[f]);
    lv_label_set_text(counts[f], b);
  }
}

// Does the row end in a percent (and fill with its progress), or in an icon?
static bool has_percent(const engine::Torrent &t) {
  using engine::State;
  switch (t.state) {
    case State::Downloading: return !t.checking;
    case State::Waiting:
    case State::Error: return true;
    case State::Paused: return !t.choosing;
    default: return false;
  }
}
// Lime, with the text black over it.
static bool lime(const engine::Torrent &t) { return t.state == engine::State::Downloading && !t.checking; }

// "2.4/3.9 GB", or "214 MB/1.2 GB" when the units differ.
static void of(char *b, size_t n, int64_t done, int64_t total) {
  char a[16], t[16];
  fmt_bytes(a, sizeof a, (double)done);
  fmt_bytes(t, sizeof t, (double)total);
  char *au = strchr(a, ' ');
  const char *tu = strchr(t, ' ');
  if (au && tu && !strcmp(au, tu)) *au = 0;
  snprintf(b, n, "%s/%s", a, t);
}

static void eta_short(char *b, size_t n, int64_t left, int speed) {
  b[0] = 0;
  if (speed <= 0 || left <= 0) return;
  const int64_t s = left / speed;
  if (s < 60) snprintf(b, n, "<1 min");
  else if (s < 3600) snprintf(b, n, "%d min", (int)(s / 60));
  else if (s < 48 * 3600) snprintf(b, n, "%dh %02d", (int)(s / 3600), (int)(s % 3600 / 60));
  else snprintf(b, n, "%d days", (int)(s / 86400));
}

static void meta_text(const engine::Torrent &t, char *b, size_t n) {
  using engine::State;
  char x[32], y[24];
  switch (t.state) {
    case State::Metadata: snprintf(b, n, "File list " DOT " %d peer%s", t.peers, t.peers == 1 ? "" : "s"); break;
    case State::Downloading:
      if (t.checking) {
        fmt_bytes(x, sizeof x, (double)t.total);
        snprintf(b, n, "Checking " DOT " %s", x);
        break;
      }
      of(x, sizeof x, t.done, t.total);
      eta_short(y, sizeof y, t.total - t.done, t.down);
      snprintf(b, n, "%s%s%s", x, y[0] ? " " DOT " " : "", y);
      break;
    case State::Seeding:
      fmt_speed(x, sizeof x, t.up);
      snprintf(b, n, "Seed %.2f " DOT " " ARROW_UP " %s", t.total ? (double)t.uploaded / t.total : 0.0, x);
      break;
    case State::Done:
      fmt_bytes(x, sizeof x, (double)t.total);
      snprintf(b, n, "Done " DOT " %s", x);
      break;
    case State::Error: snprintf(b, n, "%s", state_word(t)); break;
    case State::Paused:
      if (t.choosing) {
        fmt_bytes(x, sizeof x, (double)t.total);
        snprintf(b, n, "Choose files " DOT " %s", x);
        break;
      }
      // fall through
    case State::Waiting:
      of(x, sizeof x, t.done, t.total);
      snprintf(b, n, "%s " DOT " %s", state_word(t), x);
      break;
  }
}

static void open_card(int i) {
  if (i >= (int)cards.size()) return;
  gid = cards[i].gid;
  engine::Torrent t;
  if (!torrent(t)) return;
  if (t.state == engine::State::Metadata) show(Screen::Meta);
  else if (t.choosing) {
    picking = true;
    files_reset();
    show(Screen::Files);
  } else show(Screen::Detail);
}

static void go_add(int) {
  add_error.clear();
  show(Screen::Add);
}
static void go_settings(int) { show(Screen::Settings); }

static void figures() {
  char b[24];
  const char *unit;
  fig_speed(snap.down, b, sizeof b, &unit);
  lv_label_set_text(l_num, b);
  lv_label_set_text(l_unit, unit);
  fmt_speed(b, sizeof b, snap.up);
  lv_label_set_text(l_up, b);
  fmt_bytes(b, sizeof b, (double)snap.sd_free);
  lv_label_set_text(l_free, snap.sd ? b : "None");
  fmt_speed(b, sizeof b, snap.down);
  char t[32];
  snprintf(t, sizeof t, ARROW_DOWN " %s", b);
  cap_set(l_top, t);
  lv_obj_set_style_image_recolor(wifi, c(web::connected() ? col::SUB : 0x33363B), 0);
  lv_obj_invalidate(graph);
}

static void row_text(Card &k, const engine::Torrent &t) {
  char b[96], p[8];
  meta_text(t, b, sizeof b);
  snprintf(p, sizeof p, "%d", permille(t.done, t.total) / 10);
  for (int i = 0; i < 2; i++) {
    if (!k.name[i]) continue;
    lv_label_set_text(k.name[i], t.name.c_str());
    cap_set(k.meta[i], b);
    if (k.pct[i]) lv_label_set_text(k.pct[i], p);
  }
}

static bool update() {
  if (snap.list.empty() != built_empty || snap.sd != built_sd) return false;
  std::vector<const engine::Torrent *> v;
  for (const engine::Torrent &t : snap.list)
    if (shown(t)) v.push_back(&t);
  if (v.size() != cards.size()) return false;
  for (size_t i = 0; i < cards.size(); i++) {
    const engine::Torrent &t = *v[i];
    Card &k = cards[i];
    if (t.gid != k.gid || t.state != k.state || t.choosing != k.choosing || t.checking != k.checking) return false;
    row_text(k, t);
    if (k.fill) ease_width(k.fill, W * permille(t.done, t.total) / 1000);
  }
  if (counts[0]) count_text();
  figures();
  return true;
}

// The last 46 seconds: a bar a second, brighter toward now, to the tallest among them.
static void graph_draw(lv_event_t *e) {
  lv_obj_t *o = (lv_obj_t *)lv_event_get_target(e);
  lv_layer_t *layer = lv_event_get_layer(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  int v[HISTORY];
  const int most = history(v);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_opa = LV_OPA_COVER;
  for (int i = 0; i < HISTORY; i++) {
    int h = most > 0 ? (int)((int64_t)v[i] * GRAPH_H / most) : 0;
    if (h < 2) h = 2;
    d.bg_color = tint(col::ACC, v[i] > 0 ? 28 + 72 * i / (HISTORY - 1) : 10);
    lv_area_t r = {a.x1 + i * BAR_STEP, a.y2 - h + 1, a.x1 + i * BAR_STEP + BAR_W - 1, a.y2};
    lv_draw_rect(layer, &d, &r);
  }
}

// Scrolled past the headline: the speed shows beside the clock.
static void scrolled(lv_event_t *e) {
  lv_obj_t *l = (lv_obj_t *)lv_event_get_target(e);
  const bool past = lv_obj_get_scroll_y(l) > GRAPH_Y - 20;
  if (past == lv_obj_has_flag(l_top, LV_OBJ_FLAG_HIDDEN)) {
    if (past) lv_obj_remove_flag(l_top, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(l_top, LV_OBJ_FLAG_HIDDEN);
    // No room for both on the narrow screen: the speed takes the clock's place.
    if (NARROW) {
      if (past) lv_obj_add_flag(l_clock, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_remove_flag(l_clock, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

static void row_labels(lv_obj_t *p, Card &k, int i, const engine::Torrent &t, int dy, uint32_t name_col,
                       uint32_t meta_col, uint32_t pct_col, bool percent) {
  const int w = percent ? NAME_W : WIDE_W;
  k.name[i] = line(p, "", &inter_17_600, name_col, PAD, (NARROW ? 12 : 14) + dy, w);
  k.meta[i] = cap_line(p, "", meta_col, PAD, (NARROW ? 42 : 46) + dy, NARROW ? CW - PCT_W - 4 : w);
  k.pct[i] = nullptr;
  if (NARROW) {
    if (percent) {
      k.pct[i] = line(p, "", &mono_16_700, pct_col, W - PAD - PCT_W, 40 + dy, PCT_W - 12, LV_TEXT_ALIGN_RIGHT);
      cap(p, "%", pct_col == 0 ? 0 : col::SUB, W - PAD - 10, 42 + dy);
    }
    return;
  }
  if (percent) {
    k.pct[i] = line(p, "", &doto_60, pct_col, W - 36 - PCT_W, 17 + dy, PCT_W, LV_TEXT_ALIGN_RIGHT);
    cap(p, "%", pct_col == 0 ? 0 : col::SUB, W - 32, 44 + dy);
  }
}

static void add_row(lv_obj_t *l, const engine::Torrent &t) {
  using engine::State;
  const int i = cards.size();
  Card k{t.gid, t.state, t.choosing, t.checking};
  lv_obj_t *row = clear(l, 0, LIST_Y + i * ROW_H, W, ROW_H);
  on_click(row, open_card, i);
  hr(row, 0);
  const bool percent = has_percent(t), inv = lime(t);
  const int fw = W * permille(t.done, t.total) / 1000;
  k.fill = nullptr;
  if (percent && !inv) {  // grey, behind the text
    k.fill = box(row, 0, 1, fw, ROW_H - 1, 0, col::PAUSED);
    if (fw == 0) lv_obj_add_flag(k.fill, LV_OBJ_FLAG_HIDDEN);
  }
  const bool quiet = t.state == State::Paused || t.state == State::Waiting || t.state == State::Done;
  const uint32_t state = state_color(t);
  const uint32_t meta_col = (t.state == State::Metadata || t.state == State::Error || t.state == State::Seeding ||
                             (t.choosing && t.state == State::Paused))
                                ? state
                                : col::SUB;
  row_labels(row, k, 0, t, 0, quiet && !t.choosing ? col::SUB : col::INK, meta_col,
             t.state == State::Error ? col::WARN : quiet ? col::SUB : col::INK, percent);
  if (!percent) {
    if (NARROW) icon(row, state_icon(t, 20), t.state == State::Done ? col::SUB : state, W - PAD - 20, 40);
    else icon(row, state_icon(t, 28), t.state == State::Done ? col::SUB : state, W - PAD - 28, 24);
  }
  k.name[1] = k.meta[1] = k.pct[1] = nullptr;
  if (inv) {  // lime, and the same text in black, cut where the lime ends
    k.fill = box(row, 0, 1, fw, ROW_H - 1, 0, col::ACC);
    if (fw == 0) lv_obj_add_flag(k.fill, LV_OBJ_FLAG_HIDDEN);
    row_labels(k.fill, k, 1, t, -1, 0, 0, 0, true);
  }
  row_text(k, t);
  cards.push_back(k);
}

static lv_obj_t *fab(lv_obj_t *s, int x, const lv_image_dsc_t *img, bool solid, Click fn) {
  lv_obj_t *b = box(s, x, FOOT + 4, 56, 56, 4, solid ? col::ACC : 0x1D1F22);
  lv_obj_t *i = icon(b, img, solid ? 0x000000 : col::INK, 0, 0);
  lv_obj_center(i);
  lv_obj_set_ext_click_area(b, 6);
  on_click(b, fn);
  return b;
}

void list(lv_obj_t *s) {
  cards.clear();
  for (lv_obj_t *&o : counts) o = nullptr;
  built_empty = snap.list.empty();
  built_sd = snap.sd;

  // The clock line.
  l_clock = cap(s, "", col::SUB, PAD, 11, true);
  clock_label(l_clock);
  l_top = cap(s, "", col::ACC, NARROW ? PAD : 84, 11);
  lv_obj_add_flag(l_top, LV_OBJ_FLAG_HIDDEN);
  battery_icon(s, W - PAD - 22, 13);
  wifi = icon(s, &ticon_wifi_16, col::SUB, W - PAD - 22 - 12 - 16, 11);

  lv_obj_t *l = clear(s, 0, TOP, W, H - TOP);
  lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(l, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_style_pad_bottom(l, 100, 0);
  lv_obj_add_event_cb(l, scrolled, LV_EVENT_SCROLL, nullptr);
  scroller(l);

  // The headline.
  cap(l, ARROW_DOWN " Down", col::ACC, PAD, 8);
  if (NARROW) {
    l_num = text(l, "", &doto_80, col::INK, PAD, 30);
    l_unit = cap(l, "", col::SUB, PAD, 94, true);
    hr(l, 120, PAD, CW);
    cap(l, ARROW_UP " Up", col::SUB, PAD, 131);
    l_up = line(l, "", &inter_17_600, col::UP, PAD + 40, 128, CW - 40, LV_TEXT_ALIGN_RIGHT);
    hr(l, 154, PAD, CW);
    l_free_cap = cap(l, snap.sd ? "Free" : "SD card", col::SUB, PAD, 165);
    l_free = line(l, "", &inter_17_600, snap.sd ? col::INK : col::WARN, PAD + 60, 162, CW - 60, LV_TEXT_ALIGN_RIGHT);
  } else {
    l_num = text(l, "", &doto_100, col::INK, PAD, 30);
    l_unit = cap(l, "", col::SUB, PAD, 112, true);
    cap(l, ARROW_UP " Up", col::SUB, 232, 30);
    l_up = text(l, "", &inter_22_600, col::UP, 232, 48);
    l_free_cap = cap(l, snap.sd ? "Free" : "SD card", col::SUB, 232, 84);
    l_free = text(l, "", &inter_22_600, snap.sd ? col::INK : col::WARN, 232, 102);
  }
  graph = NARROW ? clear(l, PAD - 1, GRAPH_Y, BAR_STEP * HISTORY, GRAPH_H) : clear(l, 0, GRAPH_Y, W, GRAPH_H);
  lv_obj_add_event_cb(graph, graph_draw, LV_EVENT_DRAW_MAIN, nullptr);

  if (built_empty) {
    hr(l, TABS_Y);
    line(l, snap.sd ? "No torrents yet" : "No SD card", &inter_17_600, col::INK, PAD, TABS_Y + 22, CW);
    para(l,
         snap.sd ? "Add a magnet link from your phone, or a .torrent file from the SD card."
                 : "Downloads go to the SD card. Put one in and restart the board.",
         col::SUB, PAD, TABS_Y + 52, NARROW ? CW : CW - 80);
  } else {
    tabs(l, TABS_Y, FILTER_NAMES, nullptr, FILTERS, filter, set_filter, counts);
    count_text();
    for (const engine::Torrent &t : snap.list)
      if (shown(t)) add_row(l, t);
    if (cards.empty()) {
      hr(l, LIST_Y);
      line(l, FILTER_NONE[filter], &inter_15_500, col::SUB, PAD, LIST_Y + 26, CW);
    } else {
      hr(l, LIST_Y + (int)cards.size() * ROW_H);
    }
  }

  fade_bottom(s, H - 110, 110);
  const int fx = NARROW ? W - PAD - 56 : W - 16 - 56;
  fab(s, fx - 8 - 56, &ticon_sliders_22, false, go_settings);
  if (snap.sd) fab(s, fx, &ticon_plus_28, true, go_add);
  figures();
  on_update(update);
}

}  // namespace tui
