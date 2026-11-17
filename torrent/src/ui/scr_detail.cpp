// One torrent: its state beside Back, the figure in 130 px dot matrix (percent,
// or the share ratio while seeding) over a full-width bar, a ruled two by two
// table, and its action (Pause, Resume, Seed...) beside Files. More, top right,
// opens the Manage sheet (stop seeding, remove).
#include <stdio.h>
#include <time.h>

#include "../settings.h"
#include "ui.h"

namespace tui {

static engine::State shown_state;
static bool shown_choosing, shown_checking, shown_wide;
static lv_obj_t *fig, *fig_unit, *cap1, *right1, *right2, *pbar, *tile_v[4];

static void when(uint32_t utc, char *b, size_t n) {
  if (!utc) {
    snprintf(b, n, "-");
    return;
  }
  static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  time_t t = utc, now = time(nullptr);
  struct tm a, b2;
  localtime_r(&t, &a);
  localtime_r(&now, &b2);
  if (a.tm_yday == b2.tm_yday && a.tm_year == b2.tm_year) snprintf(b, n, "Today %02d:%02d", a.tm_hour, a.tm_min);
  else snprintf(b, n, "%d %s %02d:%02d", a.tm_mday, months[a.tm_mon], a.tm_hour, a.tm_min);
}

static bool seeding_like(const engine::Torrent &t) { return t.state == engine::State::Seeding; }
// Paused with every picked file complete: resuming it seeds.
static bool paused_complete(const engine::Torrent &t) {
  return t.state == engine::State::Paused && !t.choosing && t.total > 0 && t.done == t.total;
}

// The big figure: the percent, or the share ratio while seeding.
static void figure(const engine::Torrent &t, char *x, size_t n) {
  if (seeding_like(t)) snprintf(x, n, "%.2f", t.total ? (double)t.uploaded / t.total : 0.0);
  else snprintf(x, n, "%d", t.state == engine::State::Done ? 100 : permille(t.done, t.total) / 10);
}

static void fill(const engine::Torrent &t) {
  using engine::State;
  char a[24], b[24], x[64];
  fmt_bytes(a, sizeof a, (double)t.done);
  fmt_bytes(b, sizeof b, (double)t.total);
  const double ratio = t.total ? (double)t.uploaded / t.total : 0;
  figure(t, x, sizeof x);
  lv_label_set_text(fig, x);
  lv_obj_update_layout(fig);
  lv_obj_set_x(fig_unit, PAD + lv_obj_get_width(fig) + 8);

  if (!shown_wide) {  // beside a one or two digit percent: the time left, and how much is here
    bool eta = false;
    switch (t.state) {
      case State::Downloading:
        if (t.checking) {
          strlcpy(x, "Checking", sizeof x);
          break;
        }
        fmt_eta(x, sizeof x, t.total - t.done, t.down);
        eta = x[0];
        if (!eta) strlcpy(x, t.peers ? "Starting" : "No peers", sizeof x);
        break;
      default: strlcpy(x, state_word(t), sizeof x);
    }
    cap_set(cap1, eta ? "Left" : "Status");
    lv_label_set_text(right1, x);
    char *unit = strchr(a, ' ');
    const char *bu = strchr(b, ' ');
    if (unit && bu && !strcmp(unit, bu)) *unit = 0;  // "2.4 / 3.9 GB"
    snprintf(x, sizeof x, "%s / %s", a, b);
    lv_label_set_text(right2, x);
  }
  bar_set(pbar, seeding_like(t) ? (t.seed_ratio > 0 ? (int)(ratio / t.seed_ratio * 1000) : 1000)
                                : (t.state == State::Done ? 1000 : permille(t.done, t.total)),
          state_color(t));

  // The table's values (their captions come with the layout, in detail()).
  auto files = [&](char *o, size_t n) {
    if (t.files > 0) snprintf(o, n, "%d / %d", t.picked, t.files);
    else snprintf(o, n, "-");
  };
  if (t.state == State::Done) {
    lv_label_set_text(tile_v[0], b);
    files(x, sizeof x);
    lv_label_set_text(tile_v[1], x);
    when(t.finished, x, sizeof x);
    lv_label_set_text(tile_v[2], x);
    lv_label_set_text(tile_v[3], engine::download_dir());
  } else if (seeding_like(t)) {
    fmt_speed(x, sizeof x, t.up);
    lv_label_set_text(tile_v[0], x);
    lv_label_set_text_fmt(tile_v[1], "%d", t.peers);
    fmt_bytes(x, sizeof x, (double)t.uploaded);
    lv_label_set_text(tile_v[2], x);
    if (t.seed_ratio > 0) snprintf(x, sizeof x, "%.1f", t.seed_ratio);
    else strlcpy(x, "Never", sizeof x);
    lv_label_set_text(tile_v[3], x);
  } else {
    fmt_speed(x, sizeof x, t.down);
    lv_label_set_text(tile_v[0], x);
    fmt_speed(x, sizeof x, t.up);
    lv_label_set_text(tile_v[1], x);
    lv_label_set_text_fmt(tile_v[2], "%d", t.peers);
    files(x, sizeof x);
    lv_label_set_text(tile_v[3], x);
  }
}

static bool update() {
  engine::Torrent t;
  if (!torrent(t)) return false;
  if (t.state != shown_state || t.choosing != shown_choosing || t.checking != shown_checking) return false;
  char x[16];
  figure(t, x, sizeof x);
  if ((strlen(x) > 2) != shown_wide) return false;  // 99 to 100: the figure takes the full width
  fill(t);
  return true;
}

static void back(int) { show(Screen::List); }
static void act(int) {
  engine::Torrent t;
  if (!torrent(t)) return;
  using engine::State;
  switch (t.state) {
    case State::Paused:
      if (t.choosing) {
        picking = true;
        files_reset();
        show(Screen::Files);
      } else engine::resume(gid);
      break;
    case State::Error: engine::retry(gid); break;
    case State::Done: engine::seed(gid); break;
    default: engine::pause(gid); break;  // seeding too: Resume (Seed) starts it again
  }
}
static void go_files(int) {
  picking = false;
  files_reset();
  show(Screen::Files);
}
static void ask_manage(int) { remove_sheet(); }

void detail(lv_obj_t *s) {
  engine::Torrent t;
  if (!torrent(t)) {
    show(Screen::List);
    return;
  }
  using engine::State;
  shown_state = t.state;
  shown_choosing = t.choosing;
  shown_checking = t.checking;
  char x[48];
  figure(t, x, sizeof x);
  shown_wide = strlen(x) > 2;
  const uint32_t state = state_color(t);

  square_button(s, 16, 14, &ticon_left_22, col::INK, back);
  snprintf(x, sizeof x, "%s%s%s", t.state == State::Downloading ? ARROW_DOWN " " : seeding_like(t) ? ARROW_UP " " : "",
           state_word(t), seeding_like(t) ? " " DOT " ratio" : "");
  cap_line(s, x, state, 78, 30, W - 78 - 76, LV_TEXT_ALIGN_LEFT, true);
  square_button(s, W - 16 - 48, 14, &ticon_more_22, col::INK, ask_manage);

  line(s, t.name.c_str(), &inter_17_600, col::INK, PAD, 72, CW);

  // The figure: 91 px of dot matrix, its percent sign on the same baseline.
  fig = text(s, "", &doto_130, col::INK, PAD, 104);
  fig_unit = text(s, seeding_like(t) ? "" : "%", &doto_60, col::SUB, PAD, 104 + 91 - 42);
  cap1 = right1 = right2 = nullptr;
  if (!shown_wide) {
    const int rw = 140, rx = W - PAD - rw;
    cap1 = cap_line(s, "", col::SUB, rx, 108, rw, LV_TEXT_ALIGN_RIGHT);
    right1 = line(s, "", &inter_22_600, col::INK, rx, 126, rw, LV_TEXT_ALIGN_RIGHT);
    cap_line(s, "Done", col::SUB, rx, 162, rw, LV_TEXT_ALIGN_RIGHT);
    right2 = line(s, "", &inter_17_600, col::INK, rx, 180, rw, LV_TEXT_ALIGN_RIGHT);
  }
  pbar = bar(s, 0, 212, W, 12, 0, state);

  // A ruled table, two by two.
  const char *caps[4];
  uint32_t vcol[4] = {col::INK, col::INK, col::INK, col::INK};
  if (t.state == State::Done) {
    caps[0] = "Size"; caps[1] = "Files"; caps[2] = "Finished"; caps[3] = "Saved to";
  } else if (seeding_like(t)) {
    caps[0] = ARROW_UP " Up"; caps[1] = "Peers"; caps[2] = "Uploaded"; caps[3] = "Stops at";
    vcol[0] = col::UP;
  } else {
    caps[0] = ARROW_DOWN " Down"; caps[1] = ARROW_UP " Up"; caps[2] = "Peers"; caps[3] = "Files";
    vcol[0] = col::ACC;
    vcol[1] = col::UP;
  }
  for (int i = 0; i < 4; i++) {
    const int cx = i % 2 ? W / 2 + 18 : PAD, cy = 224 + (i / 2) * 66;
    cap(s, caps[i], col::SUB, cx, cy + 12);
    tile_v[i] = line(s, "", &inter_22_600, vcol[i], cx, cy + 30, W / 2 - 18 - 14);
  }
  hr(s, 290);
  hr(s, 356);
  vr(s, W / 2, 224, 132);

  const char *label = nullptr;
  const lv_image_dsc_t *img = nullptr;
  uint32_t acol = col::ACC;
  switch (t.state) {
    case State::Paused:
      label = t.choosing ? "Choose" : paused_complete(t) ? "Seed" : "Resume";
      img = t.choosing ? &ticon_file_22 : paused_complete(t) ? &ticon_up_22 : &ticon_play_22;
      if (paused_complete(t)) acol = col::UP;
      break;
    case State::Error: label = "Retry"; img = &ticon_retry_22; acol = col::WARN; break;
    case State::Done: label = "Seed"; img = &ticon_up_22; acol = col::UP; break;
    default: label = "Pause"; img = &ticon_pause_22; break;
  }
  const int bw = (W - 32 - 8) / 2;
  button(s, 16, FOOT, bw, 60, label, img, acol, Style::Solid, act);
  button(s, 16 + bw + 8, FOOT, bw, 60, "Files", nullptr, col::INK, Style::Plain, go_files);

  fill(t);
  on_update(update);
}

// ---- The Manage sheet: stop seeding (when it can seed), remove ----

static lv_obj_t *sheet_root = nullptr;

static void sheet_close(int) {
  if (sheet_root) lv_obj_delete_async(sheet_root);
  sheet_root = nullptr;
}
static void sheet_remove(int del) {
  engine::remove(gid, del);
  sheet_root = nullptr;
  show(Screen::List);
}
static void sheet_stop(int) {
  engine::stop_seeding(gid);
  sheet_close(0);
}
static void sheet_seed_after(int on) {
  engine::seed_when_done(gid, on);
  sheet_close(0);
}

// A ruled row of the sheet, 60 px.
static void sheet_row(lv_obj_t *panel, int y, const char *label, const lv_image_dsc_t *img, uint32_t color, Click fn,
                      int arg) {
  lv_obj_t *r = clear(panel, 0, y, W, 60);
  hr(r, 0);
  line(r, label, &inter_17_600, color, PAD, 19, CW - 40);
  if (img) icon(r, img, color, W - PAD - 22, 19);
  on_click(r, fn, arg);
}

void remove_sheet() {
  engine::Torrent t;
  if (!torrent(t)) return;
  const bool stop = t.state == engine::State::Seeding || paused_complete(t);
  // Still downloading: whether it seeds once it has everything.
  const bool after = !stop && !t.checking && t.state != engine::State::Done && t.state != engine::State::Error &&
                     settings::SEED_RATIOS[settings::v.seed] > 0;
  const int rows = 3 + (stop || after ? 1 : 0), sh = 78 + rows * 60 + EDGE;
  lv_obj_t *panel = bottom_sheet(lv_screen_active(), sh, &sheet_root, sheet_close);
  cap(panel, "Manage", col::SUB, PAD, 18, true);
  char size[24], b[160];
  fmt_bytes(size, sizeof size, (double)t.done);
  cap_line(panel, size, col::SUB, W - PAD - 150, 18, 150, LV_TEXT_ALIGN_RIGHT);
  line(panel, t.name.c_str(), &inter_17_600, col::INK, PAD, 42, CW);
  (void)b;
  int y = 78;
  if (stop) {
    sheet_row(panel, y, "Stop seeding, keep as Done", &ticon_check_22, col::INK, sheet_stop, 0);
    y += 60;
  }
  if (after) {
    if (t.no_seed) sheet_row(panel, y, "Seed it when done", &ticon_up_22, col::UP, sheet_seed_after, 1);
    else sheet_row(panel, y, "Don't seed it when done", nullptr, col::INK, sheet_seed_after, 0);
    y += 60;
  }
  sheet_row(panel, y, "Remove, keep files", nullptr, col::INK, sheet_remove, 0);
  sheet_row(panel, y + 60, "Remove and delete files", &ticon_trash_22, col::WARN, sheet_remove, 1);
  sheet_row(panel, y + 120, "Cancel", nullptr, col::SUB, sheet_close, 0);
}

}  // namespace tui
