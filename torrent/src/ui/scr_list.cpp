// Downloads: one card per torrent, newest first; the speeds and the free space
// under the header; Add and Settings in it.
#include <stdio.h>

#include <vector>

#include "../web.h"
#include "ui.h"

namespace tui {

static constexpr int CARD_H = 78, GAP = 8, LIST_Y = 98;
static constexpr uint32_t PAUSED_BAR = 0x5A616C;

struct Card {
  std::string gid;
  engine::State state;
  bool choosing;
  lv_obj_t *name, *bar, *meta, *mini;
};
static std::vector<Card> cards;
static lv_obj_t *l_down, *l_up, *l_free, *wifi;

static void meta_text(const engine::Torrent &t, char *b, size_t n) {
  using engine::State;
  char done[16], total[16], x[24];
  fmt_bytes(done, sizeof done, (double)t.done);
  fmt_bytes(total, sizeof total, (double)t.total);
  const int pct = permille(t.done, t.total) / 10;
  switch (t.state) {
    case State::Metadata: snprintf(b, n, "Getting file list \xC2\xB7 %d peers", t.peers); break;
    case State::Downloading:
      fmt_eta(x, sizeof x, t.total - t.done, t.down);
      snprintf(b, n, "%d%% \xC2\xB7 %s of %s%s%s", pct, done, total, x[0] ? " \xC2\xB7 " : "", x);
      break;
    case State::Seeding:
      fmt_speed(x, sizeof x, t.up);
      snprintf(b, n, "Seeding \xC2\xB7 ratio %.2f \xC2\xB7 %s", t.total ? (double)t.uploaded / t.total : 0.0, x);
      break;
    case State::Done: snprintf(b, n, "Done \xC2\xB7 %s", total); break;
    case State::Error: snprintf(b, n, "%s \xC2\xB7 %d%%", state_word(t), pct); break;
    case State::Paused:
      if (t.choosing) {
        snprintf(b, n, "Choose the files to start \xC2\xB7 %s", total);
        break;
      }
      // fall through
    case State::Waiting: snprintf(b, n, "%s \xC2\xB7 %d%% \xC2\xB7 %s of %s", state_word(t), pct, done, total); break;
  }
}

static uint32_t bar_color(const engine::Torrent &t) {
  if (t.state == engine::State::Paused || t.state == engine::State::Waiting) return t.choosing ? 0x46B4FF : PAUSED_BAR;
  if (t.state == engine::State::Metadata) return 0x6553A0;  // the purple at 60%
  if (t.state == engine::State::Error) return 0x46B4FF;
  return state_color(t);
}

static const lv_image_dsc_t *mini_icon(const engine::Torrent &t) {
  using engine::State;
  switch (t.state) {
    case State::Paused: return t.choosing ? &ticon_right_18 : &ticon_play_18;
    case State::Error: return &ticon_retry_18;
    case State::Done: return &ticon_check_18;
    default: return &ticon_pause_18;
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

static void mini(int i) {
  if (i >= (int)cards.size()) return;
  const Card &k = cards[i];
  using engine::State;
  switch (k.state) {
    case State::Paused:
      if (k.choosing) open_card(i);
      else engine::resume(k.gid);
      break;
    case State::Error: engine::retry(k.gid); break;
    case State::Done: open_card(i); break;
    default: engine::pause(k.gid); break;
  }
}

static void go_add(int) {
  add_error.clear();
  show(Screen::Add);
}
static void go_settings(int) { show(Screen::Settings); }

static void figures() {
  char b[24];
  fmt_speed(b, sizeof b, snap.down);
  lv_label_set_text(l_down, b);
  fmt_speed(b, sizeof b, snap.up);
  lv_label_set_text(l_up, b);
  char f[16];
  fmt_bytes(f, sizeof f, (double)snap.sd_free);
  snprintf(b, sizeof b, "%s free", f);
  lv_label_set_text(l_free, snap.sd ? b : "No SD card");
  lv_obj_set_style_image_recolor(wifi, c(web::connected() ? theme::muted : 0x3A404A), 0);
}

static bool update() {
  if (snap.list.size() != cards.size() || (snap.list.empty() && !snap.sd)) return false;
  for (size_t i = 0; i < cards.size(); i++) {
    const engine::Torrent &t = snap.list[i];
    Card &k = cards[i];
    if (t.gid != k.gid || t.state != k.state || t.choosing != k.choosing) return false;
    char b[96];
    lv_label_set_text(k.name, t.name.c_str());
    meta_text(t, b, sizeof b);
    lv_label_set_text(k.meta, b);
    bar_set(k.bar, t.state == engine::State::Metadata ? 80 : permille(t.done, t.total), bar_color(t));
  }
  figures();
  return true;
}

static void empty(lv_obj_t *s) {
  const bool sd = snap.sd;
  lv_obj_t *ring = clear(s, (W - 72) / 2, 150, 72, 72);
  lv_obj_set_style_radius(ring, 36, 0);
  lv_obj_set_style_border_width(ring, 2, 0);
  lv_obj_set_style_border_color(ring, c(theme::selected), 0);
  lv_obj_t *i = icon(ring, sd ? &ticon_down_28 : &ticon_sd_28, theme::muted, 0, 0);
  lv_obj_center(i);
  line(s, sd ? "Nothing downloading" : "No SD card", &inter_17_600, theme::text, PAD, 240, CW, LV_TEXT_ALIGN_CENTER);
  lv_obj_t *d = text(s,
                     sd ? "Add a magnet link from your phone, or a .torrent file from the SD card."
                        : "Downloads go to the SD card. Put one in and restart the board.",
                     &inter_14_500, theme::muted, 64, 268);
  lv_obj_set_width(d, W - 128);
  lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_line_space(d, 3, 0);
  if (sd) button(s, PAD, H - 18 - 52, CW, 52, "Add torrent", &ticon_plus_20, theme::accents[0], Style::Tint, go_add);
}

void list(lv_obj_t *s) {
  cards.clear();
  text(s, "Downloads", &inter_22_600, theme::text, PAD, 24);
  round_button(s, W - PAD - 44, 16, &ticon_sliders_20, theme::text, go_settings);
  const bool can_add = snap.sd && !snap.list.empty();
  if (can_add) round_button(s, W - PAD - 98, 16, &ticon_plus_22, theme::accents[0], go_add);
  const int status_r = W - PAD - (can_add ? 98 : 44) - 12;
  lv_obj_t *clock = line(s, "", &inter_14_500, theme::muted, status_r - 44, 29, 44, LV_TEXT_ALIGN_RIGHT);
  clock_label(clock);
  wifi = icon(s, &ticon_wifi_18, theme::muted, status_r - 44 - 26, 29);

  if (snap.list.empty()) {
    l_down = text(s, "", &inter_13_500, 0, -100, 0);  // unused, for figures()
    l_up = text(s, "", &inter_13_500, 0, -100, 0);
    l_free = text(s, "", &inter_13_500, 0, -100, 0);
    lv_obj_add_flag(l_down, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(l_up, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(l_free, LV_OBJ_FLAG_HIDDEN);
    figures();
    empty(s);
    on_update(update);
    return;
  }

  // The speeds and free space.
  icon(s, &ticon_down_16, theme::accents[0], PAD, 71);
  l_down = text(s, "", &inter_13_500, theme::accents[0], PAD + 20, 71);
  icon(s, &ticon_up_16, 0x5FD38D, PAD + 104, 71);
  l_up = text(s, "", &inter_13_500, 0x5FD38D, PAD + 124, 71);
  l_free = line(s, "", &inter_13_500, theme::muted, W - PAD - 120, 71, 120, LV_TEXT_ALIGN_RIGHT);

  lv_obj_t *l = clear(s, PAD, LIST_Y, CW, H - LIST_Y);
  lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(l, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_style_pad_bottom(l, 28, 0);
  scroller(l);
  for (size_t i = 0; i < snap.list.size(); i++) {
    const engine::Torrent &t = snap.list[i];
    const uint32_t col = state_color(t);
    lv_obj_t *card = box(l, 0, i * (CARD_H + GAP), CW, CARD_H, 18, theme::surface);
    on_click(card, open_card, i);
    Card k{t.gid, t.state, t.choosing};
    const bool dim = t.state == engine::State::Paused && !t.choosing;
    k.name = line(card, t.name.c_str(), &inter_15_600, dim ? theme::muted : theme::text, 16, 12, CW - 16 - 64);
    k.bar = bar(card, 16, 37, CW - 16 - 64, 6, 0, col);
    char b[96];
    meta_text(t, b, sizeof b);
    const bool coloured = t.state == engine::State::Metadata || t.state == engine::State::Error;
    k.meta = line(card, b, &inter_13_500, coloured ? col : theme::muted, 16, 50, CW - 16 - 64);
    k.mini = box(card, CW - 12 - 40, 19, 40, 40, 20, col);
    lv_obj_set_style_bg_color(k.mini, tint(col), 0);
    lv_obj_t *mi = icon(k.mini, mini_icon(t), col, 0, 0);
    lv_obj_center(mi);
    on_click(k.mini, mini, i);
    bar_set(k.bar, t.state == engine::State::Metadata ? 80 : permille(t.done, t.total), bar_color(t));
    cards.push_back(k);
  }
  fade_bottom(s, PAD, H - 28, CW, 28);
  figures();
  on_update(update);
}

}  // namespace tui
