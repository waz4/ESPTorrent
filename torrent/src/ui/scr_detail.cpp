// One torrent: its state chip, the big figure (percent, or the share ratio
// while seeding), four tiles, and Pause / Files / Remove. The remove sheet
// opens over it.
#include <stdio.h>
#include <time.h>

#include "ui.h"

namespace tui {

static engine::State shown_state;
static bool shown_choosing;
static lv_obj_t *fig, *fig_unit, *right1, *right2, *pbar, *tile_v[4];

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

static void fill(const engine::Torrent &t) {
  using engine::State;
  char a[24], b[24], x[64];
  fmt_bytes(a, sizeof a, (double)t.done);
  fmt_bytes(b, sizeof b, (double)t.total);
  const double ratio = t.total ? (double)t.uploaded / t.total : 0;
  if (seeding_like(t)) {
    snprintf(x, sizeof x, "%.2f", ratio);
    lv_label_set_text(fig, x);
  } else {
    lv_label_set_text_fmt(fig, "%d", t.state == State::Done ? 100 : permille(t.done, t.total) / 10);
  }
  lv_obj_update_layout(fig);
  lv_obj_set_x(fig_unit, PAD + lv_obj_get_width(fig) + 2);

  switch (t.state) {
    case State::Downloading:
      fmt_eta(x, sizeof x, t.total - t.done, t.down);
      if (x[0]) strlcat(x, " left", sizeof x);
      else strlcpy(x, t.peers ? "Starting" : "Looking for peers", sizeof x);
      break;
    case State::Seeding:
      if (t.seed_ratio > 0) snprintf(x, sizeof x, "Ratio, stops at %.1f", t.seed_ratio);
      else strlcpy(x, "Share ratio", sizeof x);
      break;
    case State::Done: strlcpy(x, "Finished", sizeof x); break;
    default: strlcpy(x, state_word(t), sizeof x);
  }
  lv_label_set_text(right1, x);
  if (seeding_like(t)) {
    char u[24];
    fmt_bytes(u, sizeof u, (double)t.uploaded);
    snprintf(x, sizeof x, "%s up of %s", u, b);
  } else if (t.state == State::Done) {
    when(t.finished, x, sizeof x);
  } else {
    snprintf(x, sizeof x, "%s of %s", a, b);
  }
  lv_label_set_text(right2, x);
  bar_set(pbar, seeding_like(t) ? (t.seed_ratio > 0 ? (int)(ratio / t.seed_ratio * 1000) : 1000)
                                : (t.state == State::Done ? 1000 : permille(t.done, t.total)),
          state_color(t));

  // The tiles' values (their captions come with the layout, in detail()).
  auto files = [&](char *o, size_t n) {
    if (t.files > 0) snprintf(o, n, "%d of %d", t.picked, t.files);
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
    files(x, sizeof x);
    lv_label_set_text(tile_v[2], x);
    lv_label_set_text(tile_v[3], engine::download_dir());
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
  if (t.state != shown_state || t.choosing != shown_choosing) return false;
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
    case State::Seeding: engine::stop_seeding(gid); break;
    case State::Error: engine::retry(gid); break;
    case State::Done: break;
    default: engine::pause(gid); break;
  }
}
static void go_files(int) {
  picking = false;
  files_reset();
  show(Screen::Files);
}
static void ask_remove(int) { remove_sheet(); }

void detail(lv_obj_t *s) {
  engine::Torrent t;
  if (!torrent(t)) {
    show(Screen::List);
    return;
  }
  using engine::State;
  shown_state = t.state;
  shown_choosing = t.choosing;
  const uint32_t col = state_color(t);

  round_button(s, PAD, 16, &ticon_left_22, theme::text, back);
  // The state chip.
  lv_obj_t *chip = box(s, 74, 22, LV_SIZE_CONTENT, 32, 16, col);
  lv_obj_set_style_bg_color(chip, tint(col), 0);
  lv_obj_set_style_pad_left(chip, 10, 0);
  lv_obj_set_style_pad_right(chip, 12, 0);
  lv_obj_set_flex_flow(chip, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(chip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(chip, 6, 0);
  icon(chip, state_icon(t, 18), col, 0, 0);
  text(chip, state_word(t), &inter_14_600, col, 0, 0);
  clock_label(line(s, "", &inter_14_500, theme::muted, W - PAD - 60, 30, 60, LV_TEXT_ALIGN_RIGHT));

  lv_obj_t *name = text(s, t.name.c_str(), &inter_17_600, theme::text, PAD, 68);
  lv_obj_set_width(name, CW);
  lv_obj_set_height(name, 44);
  lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);

  fig = text(s, "", &inter_52_600, theme::text, PAD, 120);
  fig_unit = text(s, seeding_like(t) ? "" : "%", &inter_30_600, theme::muted, PAD, 124);
  right1 = line(s, "", &inter_15_600, theme::text, W - PAD - 200, 136, 200, LV_TEXT_ALIGN_RIGHT);
  right2 = line(s, "", &inter_13_500, theme::muted, W - PAD - 200, 158, 200, LV_TEXT_ALIGN_RIGHT);
  pbar = bar(s, PAD, 184, CW, 10, 0, col);

  const char *caps[4];
  uint32_t vcol[4] = {theme::text, theme::text, theme::text, theme::text};
  if (t.state == State::Done) {
    caps[0] = "Size"; caps[1] = "Files"; caps[2] = "Finished"; caps[3] = "Saved to";
  } else if (seeding_like(t)) {
    caps[0] = "Up"; caps[1] = "Peers"; caps[2] = "Files"; caps[3] = "Saved to";
    vcol[0] = 0x5FD38D;
  } else {
    caps[0] = "Down"; caps[1] = "Up"; caps[2] = "Peers"; caps[3] = "Files";
    vcol[0] = theme::accents[0];
    vcol[1] = 0x5FD38D;
  }
  for (int i = 0; i < 4; i++) {
    lv_obj_t *tile = box(s, PAD + (i % 2) * 168, 206 + (i / 2) * 68, 160, 60, 18, theme::surface);
    text(tile, caps[i], &inter_13_500, theme::muted, 14, 10);
    tile_v[i] = line(tile, "", &inter_17_600, vcol[i], 14, 28, 160 - 28);
  }

  const int y = H - 18 - 52;
  const char *label = nullptr;
  const lv_image_dsc_t *img = nullptr;
  switch (t.state) {
    case State::Paused:
      label = t.choosing ? "Choose" : "Resume";
      img = t.choosing ? &ticon_file_20 : &ticon_play_20;
      break;
    case State::Seeding: label = "Stop seeding"; img = &ticon_pause_20; break;
    case State::Error: label = "Retry"; img = &ticon_retry_20; break;
    case State::Done: break;
    default: label = "Pause"; img = &ticon_pause_20; break;
  }
  if (label) {
    button(s, PAD, y, 130, 52, label, img, col, Style::Tint, act);
    button(s, PAD + 138, y, 130, 52, "Files", &ticon_folder_20, theme::text, Style::Plain, go_files);
  } else {
    button(s, PAD, y, 268, 52, "Files", &ticon_folder_20, theme::text, Style::Plain, go_files);
  }
  button(s, W - PAD - 52, y, 52, 52, nullptr, &ticon_trash_20, 0xFF8F45, Style::Plain, ask_remove);

  fill(t);
  on_update(update);
}

// ---- The remove sheet ----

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

void remove_sheet() {
  engine::Torrent t;
  if (!torrent(t)) return;
  sheet_root = clear(lv_screen_active(), 0, 0, W, H);
  lv_obj_add_flag(sheet_root, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(sheet_root, c(0), 0);
  lv_obj_set_style_bg_opa(sheet_root, 184, 0);  // 72%
  const int sh = 264, top = H - 12 - sh, iw = W - 24 - 32;
  lv_obj_t *sheet = box(sheet_root, 12, top, W - 24, sh, 24, theme::surface2);
  lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);
  text(sheet, "Remove this torrent?", &inter_17_600, theme::text, 16, 20);
  char size[24], b[160];
  fmt_bytes(size, sizeof size, (double)t.done);
  snprintf(b, sizeof b, "%s \xC2\xB7 %s on the card", t.name.c_str(), size);
  line(sheet, b, &inter_14_500, theme::muted, 16, 46, iw);
  lv_obj_t *keep = button(sheet, 16, 78, iw, 52, "Remove, keep files", nullptr, theme::text, Style::Plain, sheet_remove, 0);
  lv_obj_set_style_bg_color(keep, c(theme::selected), 0);
  button(sheet, 16, 140, iw, 52, "Remove and delete files", &ticon_trash_20, 0xFF8F45, Style::Tint, sheet_remove, 1);
  lv_obj_t *cancel = button(sheet, 16, 202, iw, 44, "Cancel", nullptr, theme::muted, Style::Plain, sheet_close);
  lv_obj_set_style_bg_opa(cancel, LV_OPA_TRANSP, 0);
}

}  // namespace tui
