// The files inside a torrent, folder by folder, each with a box: a folder's box
// picks or drops everything in it, and shows a dash when only some is picked.
// From Details it shows each file's progress and ends with Done; while adding a
// torrent it shows sizes, with X to cancel and Start.
#include <Arduino.h>
#include <stdio.h>

#include <vector>

#include "ui.h"

namespace tui {

static std::vector<engine::File> fl;
static std::vector<bool> orig;  // the selection as it was, to tell whether Done changes anything
static bool loaded = false, load_failed = false;
static std::string folder;      // "" for the top, else "Extras/Concept art"
static constexpr int MAX_ROWS = 150;
static constexpr int ROW = 64;

void files_reset() {
  fl.clear();
  orig.clear();
  loaded = load_failed = false;
  folder.clear();
}

struct Row {
  std::string name;  // the file's or folder's own name
  std::string key;   // a folder's full path, or the file's index into fl
  bool dir;
  int file = -1;
};
static std::vector<Row> rows;

static bool under(const std::string &path, const std::string &dir) {
  return dir.empty() || (path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0 && path[dir.size()] == '/');
}

static void list_rows() {
  rows.clear();
  const size_t skip = folder.empty() ? 0 : folder.size() + 1;
  for (size_t i = 0; i < fl.size(); i++) {
    const std::string &p = fl[i].path;
    if (!under(p, folder)) continue;
    const std::string rest = p.substr(skip);
    const size_t slash = rest.find('/');
    if (slash == std::string::npos) {
      rows.push_back({rest, "", false, (int)i});
    } else {
      const std::string name = rest.substr(0, slash);
      bool seen = false;
      for (const Row &r : rows)
        if (r.dir && r.name == name) seen = true;
      if (!seen) rows.push_back({name, (folder.empty() ? "" : folder + "/") + name, true});
    }
  }
}

struct Sum {
  int files = 0, on = 0;
  int64_t size = 0, done = 0;
};
static Sum sum(const std::string &dir) {
  Sum s;
  for (const auto &f : fl)
    if (under(f.path, dir)) {
      s.files++;
      s.on += f.selected;
      s.size += f.length;
      s.done += f.completed;
    }
  return s;
}

static int64_t picked_size() {
  int64_t n = 0;
  for (const auto &f : fl)
    if (f.selected) n += f.length;
  return n;
}

static const char *last_part(const std::string &p) {
  const size_t s = p.rfind('/');
  return s == std::string::npos ? p.c_str() : p.c_str() + s + 1;
}

static void set_dir(const std::string &dir, bool on) {
  for (auto &f : fl)
    if (under(f.path, dir)) f.selected = on;
}

static void toggle_row(int i) {
  if (i >= (int)rows.size()) return;
  const Row &r = rows[i];
  if (r.dir) {
    const Sum s = sum(r.key);
    set_dir(r.key, s.on != s.files);
  } else {
    fl[r.file].selected = !fl[r.file].selected;
  }
  rebuild();
}

static void open_row(int i) {
  if (i >= (int)rows.size()) return;
  if (rows[i].dir) {
    folder = rows[i].key;
    rebuild();
  } else {
    toggle_row(i);
  }
}

static void all(int) {
  const Sum s = sum("");
  set_dir("", s.on != s.files);
  rebuild();
}

static void back(int) {
  if (!folder.empty()) {
    const size_t s = folder.rfind('/');
    folder = s == std::string::npos ? "" : folder.substr(0, s);
    rebuild();
    return;
  }
  if (picking) {
    Serial.printf("[ui] picker closed: remove %s\n", gid.c_str());
    engine::remove(gid, false);  // nothing downloaded yet
    show(Screen::List);
  } else {
    show(Screen::Detail);
  }
}

static std::vector<int> selection() {
  std::vector<int> v;
  for (const auto &f : fl)
    if (f.selected) v.push_back(f.index);
  return v;
}

static void finish(int) {
  const std::vector<int> v = selection();
  if (v.empty()) return;
  if (picking) {
    if (picked_size() > (int64_t)snap.sd_free) return;
    engine::select(gid, v, true);
    show(Screen::List);
    return;
  }
  bool same = true;
  for (size_t i = 0; i < fl.size(); i++) same = same && fl[i].selected == orig[i];
  if (!same) engine::select(gid, v, false);
  show(Screen::Detail);
}

static void row(lv_obj_t *list, int i, int y, bool progress) {
  const Row &r = rows[i];
  lv_obj_t *o = clear(list, 0, y, W, ROW);
  on_click(o, open_row, i);
  if (y > 0) hr(o, 0);

  bool on, part = false;
  int64_t size, done;
  if (r.dir) {
    const Sum s = sum(r.key);
    on = s.on > 0;
    part = s.on > 0 && s.on < s.files;
    size = s.size;
    done = s.done;
  } else {
    on = fl[r.file].selected;
    size = fl[r.file].length;
    done = fl[r.file].completed;
  }
  // The box, with its own wider target (on a folder the rest of the row opens it).
  const int tx = NARROW ? 52 : 62;  // where the text starts
  lv_obj_t *hit = clear(o, 0, 0, tx, ROW);
  on_click(hit, toggle_row, i, false);
  lv_obj_t *b = clear(hit, PAD, 18, 28, 28);
  lv_obj_set_style_radius(b, 3, 0);
  if (on) {
    lv_obj_set_style_bg_color(b, c(col::ACC), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_t *m = icon(b, part ? &ticon_minus_18 : &ticon_tick_18, 0x000000, 0, 0);
    lv_obj_center(m);
  } else {
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, c(0x3A3E44), 0);
  }

  const char *nm = r.dir ? r.name.c_str() : last_part(fl[r.file].path);
  char b2[48], sz[16];
  fmt_bytes(sz, sizeof sz, (double)size);
  const int right = r.dir ? 26 : 0;  // a folder's chevron
  const int rx = W - PAD - right, name_w = rx - 62 - 92;
  const uint32_t name_col = on ? col::INK : col::SUB, sub_col = on ? col::SUB : col::DIM;
  if (NARROW) {  // the name on its own line, what else there is under it
    const int tw = rx - tx;
    line(o, nm, &inter_15_600, name_col, tx, 12, tw);
    if (progress && on) {
      const bool full = size > 0 && done >= size;
      bar(o, tx, 42, tw - 44, 4, permille(done, size), full ? col::SUB : col::ACC);
      if (full) icon(o, &ticon_check_18, col::SUB, rx - 18, 34);
      else {
        snprintf(b2, sizeof b2, "%d%%", permille(done, size) / 10);
        cap_line(o, b2, col::INK, rx - 40, 37, 40, LV_TEXT_ALIGN_RIGHT, true);
      }
    } else if (r.dir) {
      const Sum s = sum(r.key);
      snprintf(b2, sizeof b2, "%d/%d " DOT " %s", s.on, s.files, sz);
      cap_line(o, b2, sub_col, tx, 37, tw);
    } else {
      cap_line(o, sz, sub_col, tx, 37, tw, LV_TEXT_ALIGN_LEFT, on);
    }
  } else if (progress && on) {
    line(o, nm, &inter_17_600, name_col, 62, 11, name_w + 30);
    const bool full = size > 0 && done >= size;
    bar(o, 62, 42, name_w + 30, 4, permille(done, size), full ? col::SUB : col::ACC);
    if (full) icon(o, &ticon_check_20, col::SUB, rx - 20, 22);
    else {
      snprintf(b2, sizeof b2, "%d%%", permille(done, size) / 10);
      cap_line(o, b2, col::INK, rx - 52, 24, 52, LV_TEXT_ALIGN_RIGHT, true);
    }
  } else if (r.dir) {
    const Sum s = sum(r.key);
    line(o, nm, &inter_17_600, name_col, 62, 11, name_w);
    snprintf(b2, sizeof b2, "%d of %d files", s.on, s.files);
    cap_line(o, b2, sub_col, 62, 37, name_w);
    cap_line(o, sz, sub_col, rx - 84, 24, 84, LV_TEXT_ALIGN_RIGHT, on);
  } else {
    line(o, nm, &inter_17_600, name_col, 62, 20, name_w);
    cap_line(o, sz, sub_col, rx - 84, 24, 84, LV_TEXT_ALIGN_RIGHT, on);
  }
  if (r.dir) icon(o, &ticon_right_18, col::DIM, W - PAD - 18, 23);
}

// A magnet's file list note can come before the snapshot has its download:
// the list is read from aria2 directly, and the screen is built again once the
// snapshot has caught up (for the name) or a failed read can be tried again.
static bool built_with;
static bool files_update() {
  engine::Torrent t;
  const bool have = torrent(t);
  if (built_with && !have) {  // removed (the web page)
    Serial.printf("[ui] picker: %s gone\n", gid.c_str());
    show(Screen::List);
    return true;
  }
  if (picking && built_with && have && !t.choosing) {
    show(Screen::Detail);  // started from the web page
    return true;
  }
  return loaded && (built_with || !have);
}

void files(lv_obj_t *s) {
  engine::Torrent t;
  const bool have = torrent(t);
  if (!loaded) {
    load_failed = !engine::files(gid, fl);
    loaded = !load_failed;
    orig.clear();
    for (const auto &f : fl) orig.push_back(f.selected);
  }
  built_with = have;
  on_update(files_update);
  list_rows();
  const bool progress = !picking && have && t.state != engine::State::Metadata;

  const char *title = !folder.empty() ? last_part(folder) : picking ? (have ? t.name.c_str() : "New torrent") : "Files";
  const lv_image_dsc_t *back_icon = (picking && folder.empty()) ? &ticon_x_22 : &ticon_left_22;
  // The narrow screen has no room for the title between Back and All: it goes under them.
  if (NARROW) {
    square_button(s, 10, 14, back_icon, col::INK, back);
    cap_line(s, title, col::INK, PAD, 72, CW, LV_TEXT_ALIGN_LEFT, true);
  } else {
    header(s, title, back, back_icon, W - 78 - 16 - 64 - 8);
  }
  lv_obj_t *allb = NARROW ? clear(s, W - 10 - 56, 14, 56, 48) : clear(s, W - 16 - 64, 14, 64, 48);
  center(allb, "ALL", &mono_14_700, col::ACC);
  lv_obj_set_ext_click_area(allb, 10);
  on_click(allb, all);

  // Where we are.
  char crumb[160];
  if (picking && folder.empty()) {
    char f[16];
    fmt_bytes(f, sizeof f, (double)snap.sd_free);
    snprintf(crumb, sizeof crumb, "To %s " DOT " %s free", engine::download_dir(), f);
  } else {
    snprintf(crumb, sizeof crumb, "%s%s%s", have ? t.name.c_str() : "", folder.empty() ? "" : " / ", folder.c_str());
  }
  cap_line(s, crumb, col::SUB, PAD, NARROW ? 94 : 70, CW);

  const int top = NARROW ? 118 : 94, bottom = NARROW ? FOOT - 90 : FOOT - 10;
  hr(s, top);
  lv_obj_t *list = clear(s, 0, top + 1, W, bottom - top - 1);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
  scroller(list);
  if (load_failed || fl.empty())
    line(list, load_failed ? "Could not read the file list." : "No files yet.", &inter_15_500, col::SUB, PAD, 28, CW);
  const int n = rows.size() < (size_t)MAX_ROWS ? rows.size() : MAX_ROWS;
  for (int i = 0; i < n; i++) row(list, i, i * ROW, progress);
  if ((int)rows.size() > n) {
    char b[40];
    snprintf(b, sizeof b, "and %d more", (int)rows.size() - n);
    cap_line(list, b, col::SUB, PAD, n * ROW + 20, CW);
  }
  hr(s, bottom);

  // What is picked, in dot matrix, and Done / Start.
  const Sum all_ = sum("");
  const int64_t ps = picked_size();
  char num[8], b[64];
  const char *unit;
  fig_bytes((double)ps, num, sizeof num, &unit);
  const int fy = NARROW ? bottom + 10 : FOOT - 2;  // the figure's top
  lv_obj_t *total = text(s, num, &doto_60, col::INK, PAD, fy);
  cap(s, unit, col::SUB, right_of(total) + 6, fy + 27, true);
  const bool none = all_.on == 0;
  const bool too_big = picking && ps > (int64_t)snap.sd_free;
  if (too_big) {
    char f[16];
    fmt_bytes(f, sizeof f, (double)snap.sd_free);
    snprintf(b, sizeof b, "Only %s free", f);
  } else {
    snprintf(b, sizeof b, "%d of %d files", all_.on, all_.files);
  }
  cap_line(s, b, too_big ? col::WARN : col::SUB, PAD, NARROW ? fy + 52 : FOOT + 46, NARROW ? CW : 160);
  const int bx = NARROW ? PAD : 188, bw = NARROW ? CW : W - 16 - bx;
  if (too_big) button(s, bx, FOOT, bw, 60, "Too big", nullptr, col::WARN, Style::Tint, finish);
  else if (none) button(s, bx, FOOT, bw, 60, picking ? "Start" : "Done", nullptr, col::DIM, Style::Plain, finish);
  else if (picking) button(s, bx, FOOT, bw, 60, "Start", &ticon_down_22, col::ACC, Style::Solid, finish);
  else button(s, bx, FOOT, bw, 60, "Done", nullptr, col::ACC, Style::Solid, finish);
}

}  // namespace tui
