// The building blocks the screens share, sized as in the AC remote's mockups.
#include <math.h>
#include <stdio.h>

#include "ui.h"

namespace tui {

lv_color_t c(uint32_t hex) { return lv_color_hex(hex); }

lv_color_t tint(uint32_t hex, int pct) {
  return lv_color_make((((hex >> 16) & 255) * pct + 50) / 100, (((hex >> 8) & 255) * pct + 50) / 100,
                       ((hex & 255) * pct + 50) / 100);
}

lv_obj_t *clear(lv_obj_t *p, int x, int y, int w, int h) {
  lv_obj_t *o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}

lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, int r, uint32_t color) {
  lv_obj_t *o = clear(p, x, y, w, h);
  lv_obj_set_style_radius(o, r, 0);
  lv_obj_set_style_bg_color(o, c(color), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  return o;
}

lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color, int x, int y) {
  lv_obj_t *o = lv_label_create(p);
  lv_label_set_text(o, s);
  lv_obj_set_style_text_font(o, f, 0);
  lv_obj_set_style_text_color(o, c(color), 0);
  lv_obj_set_pos(o, x, y);
  return o;
}

lv_obj_t *line(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color, int x, int y, int w, lv_text_align_t a) {
  lv_obj_t *o = text(p, s, f, color, x, y);
  lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(o, w);
  lv_obj_set_height(o, lv_font_get_line_height(f));
  lv_obj_set_style_text_align(o, a, 0);
  return o;
}

lv_obj_t *center(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t color) {
  lv_obj_t *o = text(p, s, f, color, 0, 0);
  lv_obj_center(o);
  return o;
}

lv_obj_t *icon(lv_obj_t *p, const lv_image_dsc_t *img, uint32_t color, int x, int y) {
  lv_obj_t *o = lv_image_create(p);
  lv_image_set_src(o, img);
  lv_obj_set_style_image_recolor(o, c(color), 0);
  lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_pos(o, x, y);
  return o;
}

lv_obj_t *bar(lv_obj_t *p, int x, int y, int w, int h, int pm, uint32_t color, uint32_t track) {
  lv_obj_t *t = box(p, x, y, w, h, h / 2, track);
  lv_obj_set_style_clip_corner(t, true, 0);
  box(t, 0, 0, 0, h, h / 2, color);
  bar_set(t, pm, color);
  return t;
}

void bar_set(lv_obj_t *t, int pm, uint32_t color) {
  lv_obj_t *fill = lv_obj_get_child(t, 0);
  const int w = lv_obj_get_style_width(t, LV_PART_MAIN) * (pm < 0 ? 0 : pm > 1000 ? 1000 : pm) / 1000;
  lv_obj_set_width(fill, w);
  lv_obj_set_style_bg_color(fill, c(color), 0);
  if (w == 0) lv_obj_add_flag(fill, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_remove_flag(fill, LV_OBJ_FLAG_HIDDEN);
}

struct Clk {
  Click fn;
  int arg;
};

static void clicked(lv_event_t *e) {
  Clk *k = (Clk *)lv_event_get_user_data(e);
  if (lv_event_get_code(e) == LV_EVENT_DELETE) {
    delete k;
    return;
  }
  k->fn(k->arg);
}

void on_click(lv_obj_t *o, Click fn, int arg) {
  lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
  Clk *k = new Clk{fn, arg};
  lv_obj_add_event_cb(o, clicked, LV_EVENT_CLICKED, k);
  lv_obj_add_event_cb(o, clicked, LV_EVENT_DELETE, k);
}

lv_obj_t *round_button(lv_obj_t *p, int x, int y, const lv_image_dsc_t *img, uint32_t color, Click fn, int arg) {
  lv_obj_t *b = box(p, x, y, 44, 44, 22, theme::surface2);
  lv_obj_t *i = icon(b, img, color, 0, 0);
  lv_obj_center(i);
  lv_obj_set_ext_click_area(b, 14);  // the corner ones: a miss toward the edge still counts
  if (fn) on_click(b, fn, arg);
  return b;
}

void header(lv_obj_t *p, const char *title, Click back, const lv_image_dsc_t *back_icon, int title_w) {
  int x = PAD;
  if (back) {
    round_button(p, PAD, 16, back_icon, theme::text, back);
    x += 54;
  }
  line(p, title, &inter_22_600, theme::text, x, 24, back ? title_w : title_w + 54);
}

lv_obj_t *button(lv_obj_t *p, int x, int y, int w, int h, const char *label, const lv_image_dsc_t *img, uint32_t color,
                 Style style, Click fn, int arg) {
  const uint32_t bg = style == Style::Plain ? theme::surface2 : color;
  lv_obj_t *b = box(p, x, y, w, h, 18, bg);
  if (style == Style::Tint) lv_obj_set_style_bg_color(b, tint(color), 0);
  const uint32_t fg = style == Style::Solid ? 0x000000 : (style == Style::Plain ? color : color);
  lv_obj_t *row = clear(b, 0, 0, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 8, 0);
  if (img) icon(row, img, fg, 0, 0);
  if (label && *label) text(row, label, &inter_15_600, fg, 0, 0);
  lv_obj_center(row);
  if (fn) on_click(b, fn, arg);
  return b;
}

void pills(lv_obj_t *p, int x, int y, int w, const char *const *labels, int n, int on, Click fn) {
  const int gap = 6, pw = (w - gap * (n - 1)) / n;
  for (int i = 0; i < n; i++) {
    const bool sel = i == on;
    lv_obj_t *b = box(p, x + i * (pw + gap), y, pw, 38, 12, sel ? theme::accents[0] : theme::surface2);
    lv_obj_set_style_bg_color(b, sel ? tint(theme::accents[0]) : c(theme::surface2), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, c(sel ? theme::accents[0] : theme::surface2), 0);
    center(b, labels[i], &inter_14_600, sel ? theme::accents[0] : theme::text);
    on_click(b, fn, i);
  }
}

lv_obj_t *toggle(lv_obj_t *p, int x, int y, bool on) {
  lv_obj_t *t = box(p, x, y, 52, 30, 15, on ? theme::accents[0] : theme::selected);
  box(t, on ? 25 : 3, 3, 24, 24, 12, theme::white);
  return t;
}

lv_obj_t *qr_box(lv_obj_t *p, int x, int y, const char *data) {
  lv_obj_t *white = box(p, x, y, 172, 172, 16, 0xFFFFFF);
  lv_obj_t *qr = lv_qrcode_create(white);
  lv_qrcode_set_size(qr, 148);
  lv_qrcode_set_dark_color(qr, c(0));
  lv_qrcode_set_light_color(qr, c(0xFFFFFF));
  lv_qrcode_update(qr, data, strlen(data));
  lv_obj_center(qr);
  return white;
}

lv_obj_t *fade_bottom(lv_obj_t *p, int x, int y, int w, int h) {
  lv_obj_t *o = clear(p, x, y, w, h);
  lv_obj_set_style_bg_color(o, c(0), 0);
  lv_obj_set_style_bg_grad_color(o, c(0), 0);
  lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_main_opa(o, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_grad_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT);
  return o;
}

static constexpr uint32_t BLUE = 0x46B4FF, PURPLE = 0xA88BFF, GREEN = 0x5FD38D, TEAL = 0x4FD1C5, GREY = 0xC5CBD6,
                          ORANGE = 0xFF8F45;

uint32_t state_color(const engine::Torrent &t) {
  using engine::State;
  switch (t.state) {
    case State::Metadata: return PURPLE;
    case State::Downloading: return BLUE;
    case State::Seeding: return GREEN;
    case State::Done: return TEAL;
    case State::Error: return ORANGE;
    default: return t.choosing ? BLUE : GREY;
  }
}

const char *state_word(const engine::Torrent &t) {
  using engine::State;
  if (t.choosing && t.state == State::Paused) return "Choose files";
  if (t.checking) return "Checking files";
  switch (t.state) {
    case State::Metadata: return "Getting file list";
    case State::Downloading: return "Downloading";
    case State::Waiting: return "Waiting";
    case State::Paused: return "Paused";
    case State::Seeding: return "Seeding";
    case State::Done: return "Done";
    case State::Error: return t.error == 9 ? "SD card full" : t.error == -1 ? "Lost" : t.error == engine::TOO_BIG ? "File over 4 GB" : "Error";
  }
  return "";
}

const lv_image_dsc_t *state_icon(const engine::Torrent &t, int size) {
  using engine::State;
  const bool big = size >= 20;
  switch (t.state) {
    case State::Metadata: return big ? &ticon_magnet_20 : &ticon_magnet_18;
    case State::Downloading: return big ? &ticon_down_20 : &ticon_down_18;
    case State::Seeding: return big ? &ticon_up_20 : &ticon_up_18;
    case State::Done: return big ? &ticon_check_20 : &ticon_check_18;
    case State::Error: return big ? &ticon_retry_20 : &ticon_retry_18;
    default: return big ? &ticon_pause_20 : &ticon_pause_18;
  }
}

void fmt_bytes(char *b, size_t n, double v) {
  if (v >= 1024.0 * 1024 * 1024 * 1024) snprintf(b, n, "%.1f TB", v / (1024.0 * 1024 * 1024 * 1024));
  else if (v >= 1024.0 * 1024 * 1024) snprintf(b, n, "%.1f GB", v / (1024.0 * 1024 * 1024));
  else if (v >= 1024.0 * 1024) snprintf(b, n, "%.0f MB", v / (1024.0 * 1024));
  else if (v >= 1024.0) snprintf(b, n, "%.0f KB", v / 1024.0);
  else snprintf(b, n, "%.0f B", v);
}

void fmt_speed(char *b, size_t n, int v) {
  if (v >= 1024 * 1024) snprintf(b, n, "%.1f MB/s", v / (1024.0 * 1024));
  else snprintf(b, n, "%d KB/s", (v + 512) / 1024);
}

void fmt_eta(char *b, size_t n, int64_t left, int speed) {
  if (speed <= 0 || left <= 0) {
    if (n) b[0] = 0;
    return;
  }
  const int64_t s = left / speed;
  if (s < 60) snprintf(b, n, "under a min");
  else if (s < 3600) snprintf(b, n, "%d min", (int)(s / 60));
  else if (s < 48 * 3600) snprintf(b, n, "%d h %d min", (int)(s / 3600), (int)(s % 3600 / 60));
  else snprintf(b, n, "%d days", (int)(s / 86400));
}

int permille(int64_t done, int64_t total) {
  if (total <= 0) return 0;
  return (int)(done * 1000 / total);
}

}  // namespace tui
