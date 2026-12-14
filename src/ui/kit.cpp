// The building blocks the screens share.
#include <math.h>
#include <stdio.h>

#include "../settings.h"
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

lv_obj_t *para(lv_obj_t *p, const char *s, uint32_t color, int x, int y, int w, lv_text_align_t a) {
  lv_obj_t *o = text(p, s, &inter_15_500, color, x, y);
  lv_obj_set_width(o, w);
  lv_obj_set_style_text_align(o, a, 0);
  lv_obj_set_style_text_line_space(o, 4, 0);
  return o;
}

// Capitals for a to z; anything else (the arrows, the middle dot) as it is.
static const char *upper(const char *s) {
  static char b[200];
  size_t i = 0;
  for (; s[i] && i + 1 < sizeof b; i++) b[i] = (s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i];
  b[i] = 0;
  return b;
}

lv_obj_t *cap(lv_obj_t *p, const char *s, uint32_t color, int x, int y, bool bold) {
  lv_obj_t *o = text(p, upper(s), bold ? &mono_14_700 : &mono_14_500, color, x, y);
  lv_obj_set_style_text_letter_space(o, 1, 0);
  return o;
}

lv_obj_t *cap_line(lv_obj_t *p, const char *s, uint32_t color, int x, int y, int w, lv_text_align_t a, bool bold) {
  lv_obj_t *o = line(p, upper(s), bold ? &mono_14_700 : &mono_14_500, color, x, y, w, a);
  lv_obj_set_style_text_letter_space(o, 1, 0);
  return o;
}

void cap_set(lv_obj_t *l, const char *s) { lv_label_set_text(l, upper(s)); }

lv_obj_t *icon(lv_obj_t *p, const lv_image_dsc_t *img, uint32_t color, int x, int y) {
  lv_obj_t *o = lv_image_create(p);
  lv_image_set_src(o, img);
  lv_obj_set_style_image_recolor(o, c(color), 0);
  lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_pos(o, x, y);
  return o;
}

int right_of(lv_obj_t *o) {
  lv_obj_update_layout(o);
  return lv_obj_get_x(o) + lv_obj_get_width(o);
}

lv_obj_t *hr(lv_obj_t *p, int y, int x, int w) { return box(p, x, y, w, 1, 0, col::HAIR); }
lv_obj_t *vr(lv_obj_t *p, int x, int y, int h) { return box(p, x, y, 1, h, 0, col::HAIR); }

static void width_step(void *o, int32_t w) { lv_obj_set_width((lv_obj_t *)o, w); }

void ease_width(lv_obj_t *o, int w) {
  if (w <= 0) {
    lv_anim_delete(o, width_step);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(o, 0);
    return;
  }
  const bool was_hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  const int from = was_hidden ? 0 : lv_obj_get_style_width(o, LV_PART_MAIN);
  const int d = w > from ? w - from : from - w;
  if (d == 0) return;
  if (d < 3) {  // a pixel or two: not worth four frames
    lv_anim_delete(o, width_step);
    lv_obj_set_width(o, w);
    return;
  }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, o);
  lv_anim_set_exec_cb(&a, width_step);
  lv_anim_set_values(&a, from, w);
  lv_anim_set_duration(&a, 250);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

lv_obj_t *bar(lv_obj_t *p, int x, int y, int w, int h, int pm, uint32_t color, uint32_t track) {
  lv_obj_t *t = box(p, x, y, w, h, 0, track);
  lv_obj_t *fill = box(t, 0, 0, 0, h, 0, color);
  const int fw = w * (pm < 0 ? 0 : pm > 1000 ? 1000 : pm) / 1000;
  lv_obj_set_width(fill, fw);
  if (fw == 0) lv_obj_add_flag(fill, LV_OBJ_FLAG_HIDDEN);
  return t;
}

void bar_set(lv_obj_t *t, int pm, uint32_t color) {
  lv_obj_t *fill = lv_obj_get_child(t, 0);
  lv_obj_set_style_bg_color(fill, c(color), 0);
  ease_width(fill, lv_obj_get_style_width(t, LV_PART_MAIN) * (pm < 0 ? 0 : pm > 1000 ? 1000 : pm) / 1000);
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
  if (k->fn) k->fn(k->arg);  // a button with no fn is shown but does nothing
}

void on_click(lv_obj_t *o, Click fn, int arg, bool light) {
  lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
  if (light) {
    // A filled thing darkens under the finger; an empty one lights up.
    if (lv_obj_get_style_bg_opa(o, LV_PART_MAIN) > LV_OPA_50) {
      lv_obj_set_style_bg_color(o, lv_color_mix(lv_obj_get_style_bg_color(o, LV_PART_MAIN), lv_color_black(), 180),
                                LV_STATE_PRESSED);
    } else {
      lv_obj_set_style_bg_color(o, c(col::PRESS), LV_STATE_PRESSED);
      lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_STATE_PRESSED);
    }
  }
  Clk *k = new Clk{fn, arg};
  lv_obj_add_event_cb(o, clicked, LV_EVENT_CLICKED, k);
  lv_obj_add_event_cb(o, clicked, LV_EVENT_DELETE, k);
}

static void outline(lv_obj_t *o, uint32_t color) {
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, c(color), 0);
}

lv_obj_t *square_button(lv_obj_t *p, int x, int y, const lv_image_dsc_t *img, uint32_t color, Click fn, int arg) {
  lv_obj_t *b = clear(p, x, y, 48, 48);
  lv_obj_set_style_radius(b, 4, 0);
  outline(b, col::LINE);
  lv_obj_t *i = icon(b, img, color, 0, 0);
  lv_obj_center(i);
  lv_obj_set_ext_click_area(b, 12);  // the corner ones: a miss toward the edge still counts
  if (fn) on_click(b, fn, arg);
  return b;
}

void header(lv_obj_t *p, const char *title, Click back, const lv_image_dsc_t *back_icon, int title_w) {
  const int bx = NARROW ? 10 : 16, tx = NARROW ? 70 : 78;
  if (back) square_button(p, bx, 14, back_icon, col::INK, back);
  cap_line(p, title, col::INK, back ? tx : PAD, 30, back ? title_w : title_w + tx - PAD, LV_TEXT_ALIGN_LEFT, true);
}

lv_obj_t *button(lv_obj_t *p, int x, int y, int w, int h, const char *label, const lv_image_dsc_t *img, uint32_t color,
                 Style style, Click fn, int arg) {
  lv_obj_t *b = clear(p, x, y, w, h);
  lv_obj_set_style_radius(b, 4, 0);
  if (style == Style::Solid) {
    lv_obj_set_style_bg_color(b, c(color), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  } else {
    outline(b, style == Style::Tint ? color : col::LINE);
  }
  const uint32_t fg = style == Style::Solid ? 0x000000 : color;
  lv_obj_t *row = clear(b, 0, 0, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 10, 0);
  const int len = label ? (int)strlen(label) : 0;
  // On the narrow screen a label that does not fit beside its icon goes without it.
  if (NARROW && img && len && len * 94 / 10 > w - 24 - 32) img = nullptr;
  if (img) icon(row, img, fg, 0, 0);
  if (len) {
    // 16 px while it fits (11 px a letter), else 14 (9.4), else on two lines.
    const int room = w - 24 - (img ? 32 : 0);
    const bool big = len * 11 <= room;
    lv_obj_t *l = text(row, upper(label), big ? &mono_16_700 : &mono_14_700, fg, 0, 0);
    lv_obj_set_style_text_letter_space(l, 1, 0);
    if (len * 94 / 10 > room) {
      lv_obj_set_width(l, room);
      lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
      lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
  }
  lv_obj_center(row);
  if (fn) on_click(b, fn, arg);
  return b;
}

void pills(lv_obj_t *p, int x, int y, int w, const char *const *labels, int n, int on, Click fn) {
  // Two to a row on the narrow screen.
  const int cols = NARROW && n > 2 ? 2 : n;
  const int gap = 6, pw = (w - gap * (cols - 1)) / cols;
  for (int i = 0; i < n; i++) {
    const bool sel = i == on;
    lv_obj_t *b = clear(p, x + i % cols * (pw + gap), y + i / cols * (48 + gap), pw, 48);
    lv_obj_set_style_radius(b, 4, 0);
    if (sel) {
      lv_obj_set_style_bg_color(b, c(col::ACC), 0);
      lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    } else {
      outline(b, col::LINE);
    }
    lv_obj_t *l = text(b, upper(labels[i]), &mono_14_700, sel ? 0x000000 : col::INK, 0, 0);
    lv_obj_center(l);
    on_click(b, fn, i);
  }
}

lv_obj_t *tabs(lv_obj_t *p, int y, const char *const *labels, const int *counts, int n, int on, Click fn,
               lv_obj_t **count_labels) {
  lv_obj_t *row = clear(p, 0, y, W, 44);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(row, NARROW ? 16 : 20, 0);
  lv_obj_set_style_pad_hor(row, PAD, 0);
  lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(row, LV_DIR_HOR);
  lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_OFF);
  lv_obj_t *picked = nullptr;
  for (int i = 0; i < n; i++) {
    const bool sel = i == on;
    lv_obj_t *b = clear(row, 0, 0, LV_SIZE_CONTENT, 44);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 6, 0);
    if (sel) {
      lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
      lv_obj_set_style_border_width(b, 2, 0);
      lv_obj_set_style_border_color(b, c(col::ACC), 0);
    }
    cap(b, labels[i], sel ? col::INK : col::DIM, 0, 0, true);
    if (counts || count_labels) {
      char t[8];
      snprintf(t, sizeof t, "%d", counts ? counts[i] : 0);
      lv_obj_t *cl = cap(b, t, col::DIM, 0, 0);
      if (count_labels) count_labels[i] = cl;
    }
    lv_obj_set_ext_click_area(b, 10);
    on_click(b, fn, i, false);
    if (sel) picked = b;
  }
  lv_obj_update_layout(row);
  if (picked) lv_obj_scroll_to_view(picked, LV_ANIM_OFF);
  return row;
}

lv_obj_t *toggle(lv_obj_t *p, int x, int y, bool on) {
  lv_obj_t *t = clear(p, x, y, 52, 30);
  lv_obj_set_style_radius(t, 4, 0);
  if (on) {
    lv_obj_set_style_bg_color(t, c(col::ACC), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
  } else {
    outline(t, col::LINE);
  }
  box(t, on ? 26 : 4, 4, 22, 22, 2, on ? 0x000000 : col::SUB);
  return t;
}

lv_obj_t *brightness_slider(lv_obj_t *p, int x, int y, int w, lv_event_cb_t on_change) {
  lv_obj_t *sl = lv_slider_create(p);
  lv_obj_remove_style_all(sl);
  lv_obj_set_pos(sl, x, y);
  lv_obj_set_size(sl, w, 48);
  lv_slider_set_range(sl, 1, 20);
  lv_slider_set_value(sl, settings::v.brightness / 5, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(sl, c(col::BLOCK), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(sl, c(col::INK), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_add_event_cb(sl, on_change, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_add_event_cb(sl, on_change, LV_EVENT_RELEASED, nullptr);
  return sl;
}

void fact(lv_obj_t *p, int y, const char *label, const char *value, uint32_t value_col, int h) {
  hr(p, y);
  text(p, label, &inter_17_600, col::INK, PAD, y + (NARROW ? 8 : (h - 20) / 2));
  if (NARROW) cap_line(p, value, value_col, PAD, y + 32, CW);  // under it
  else cap_line(p, value, value_col, W - PAD - 220, y + (h - 14) / 2, 220, LV_TEXT_ALIGN_RIGHT);
}

lv_obj_t *qr_box(lv_obj_t *p, int x, int y, const char *data) {
  lv_obj_t *white = box(p, x, y, QR, QR, 4, 0xFFFFFF);
  lv_obj_t *qr = lv_qrcode_create(white);
  lv_qrcode_set_size(qr, QR - 24);
  lv_qrcode_set_dark_color(qr, c(0));
  lv_qrcode_set_light_color(qr, c(0xFFFFFF));
  lv_qrcode_update(qr, data, strlen(data));
  lv_obj_center(qr);
  return white;
}

lv_obj_t *fade_bottom(lv_obj_t *p, int y, int h) {
  lv_obj_t *o = clear(p, 0, y, W, h);
  lv_obj_set_style_bg_color(o, c(0), 0);
  lv_obj_set_style_bg_grad_color(o, c(0), 0);
  lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_main_opa(o, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_grad_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT);
  return o;
}

lv_obj_t *bottom_sheet(lv_obj_t *parent, int h, lv_obj_t **root, Click close) {
  lv_obj_t *r = clear(parent, 0, 0, W, H);
  lv_obj_set_style_bg_color(r, c(0), 0);
  lv_obj_set_style_bg_opa(r, 190, 0);  // 75%
  if (close) on_click(r, close, 0, false);
  else lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);  // nothing under it takes the tap
  lv_obj_t *s = box(r, 0, H - h, W, h, 0, 0x0D0E0F);
  lv_obj_set_style_border_side(s, LV_BORDER_SIDE_TOP, 0);
  lv_obj_set_style_border_width(s, 1, 0);
  lv_obj_set_style_border_color(s, c(col::LINE), 0);
  lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
  *root = r;
  return s;
}

uint32_t state_color(const engine::Torrent &t) {
  using engine::State;
  switch (t.state) {
    case State::Metadata:
    case State::Downloading: return col::ACC;
    case State::Seeding: return col::UP;
    case State::Done: return col::INK;
    case State::Error: return col::WARN;
    default: return t.choosing ? col::ACC : col::SUB;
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
  const bool big = size >= 28;
  if (t.choosing && t.state == State::Paused) return big ? &ticon_right_28 : &ticon_right_20;
  switch (t.state) {
    case State::Metadata: return big ? &ticon_magnet_28 : &ticon_magnet_20;
    case State::Downloading: return big ? &ticon_down_28 : &ticon_down_20;
    case State::Seeding: return big ? &ticon_up_28 : &ticon_up_20;
    case State::Done: return big ? &ticon_check_28 : &ticon_check_20;
    case State::Error: return big ? &ticon_retry_28 : &ticon_retry_20;
    default: return big ? &ticon_pause_28 : &ticon_pause_20;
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

// v in `units` steps of 1024, as at most three characters: "0", "9.5", "12", "999".
static void fig(double v, const char *const *units, int count, char *num, size_t n, const char **unit) {
  int u = 0;
  while (u < count - 1 && v >= 999.5) {
    v /= 1024;
    u++;
  }
  if (u > 0 && v < 9.95) snprintf(num, n, "%.1f", v);
  else snprintf(num, n, "%.0f", v);
  *unit = units[u];
}

void fig_speed(int v, char *num, size_t n, const char **unit) {
  static const char *const U[] = {"KB/S", "MB/S", "GB/S"};
  fig(v / 1024.0, U, 3, num, n, unit);
}

void fig_bytes(double v, char *num, size_t n, const char **unit) {
  static const char *const U[] = {"B", "KB", "MB", "GB", "TB"};
  fig(v, U, 5, num, n, unit);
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
