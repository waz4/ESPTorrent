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
static constexpr uint32_t BLUE = 0x46B4FF, ORANGE = 0xFF8F45, TEAL = 0x4FD1C5;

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

static void row(lv_obj_t *card, int i, int y, bool progress) {
  const Row &r = rows[i];
  lv_obj_t *o = clear(card, 0, y, CW, 52);
  on_click(o, open_row, i);
  if (y > 0) box(o, 0, 0, CW, 1, 0, 0x1A1D21);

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
  // The box, with its own wider target.
  lv_obj_t *hit = clear(o, 0, 0, 72, 52);
  on_click(hit, toggle_row, i);
  lv_obj_t *b = box(hit, 14, 14, 24, 24, 7, part ? 0 : BLUE);
  lv_obj_set_style_border_width(b, 2, 0);
  lv_obj_set_style_border_color(b, c(on ? BLUE : 0x3A404A), 0);
  if (part) lv_obj_set_style_bg_color(b, tint(BLUE), 0);
  if (!on) lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  if (on) {
    lv_obj_t *m = icon(b, part ? &ticon_minus_16 : &ticon_tick_16, part ? BLUE : 0x000000, 0, 0);
    lv_obj_center(m);
  }

  const char *nm = r.dir ? r.name.c_str() : last_part(fl[r.file].path);
  const bool film = !r.dir && (strstr(nm, ".mkv") || strstr(nm, ".mp4") || strstr(nm, ".mov") || strstr(nm, ".avi"));
  icon(o, r.dir ? &ticon_folder_20 : film ? &ticon_film_20 : &ticon_file_20, r.dir ? 0xFFC14D : theme::muted, 50, 16);

  char b2[48], sz[16];
  fmt_bytes(sz, sizeof sz, (double)size);
  const int right = r.dir ? 34 : 0;  // a folder's chevron
  const int name_w = CW - 82 - 12 - right - (progress ? 52 : (r.dir ? 0 : 70));
  const uint32_t name_col = on ? theme::text : theme::muted;
  if (progress && on) {
    line(o, nm, &inter_15_600, name_col, 82, 9, name_w);
    const bool full = size > 0 && done >= size;
    bar(o, 82, 34, name_w, 4, permille(done, size), full ? TEAL : BLUE);
    if (full) icon(o, &ticon_check_18, TEAL, CW - 12 - right - 18 - 8, 17);
    else {
      snprintf(b2, sizeof b2, "%d%%", permille(done, size) / 10);
      line(o, b2, &inter_13_500, theme::muted, CW - 12 - right - 48, 18, 48, LV_TEXT_ALIGN_RIGHT);
    }
  } else if (r.dir) {
    const Sum s = sum(r.key);
    line(o, nm, &inter_15_600, name_col, 82, 7, name_w);
    snprintf(b2, sizeof b2, "%d files \xC2\xB7 %s", s.files, sz);
    line(o, b2, &inter_13_500, theme::muted, 82, 27, name_w);
  } else {
    line(o, nm, &inter_15_600, name_col, 82, 16, name_w);
    line(o, sz, &inter_13_500, theme::muted, CW - 12 - 70, 18, 70, LV_TEXT_ALIGN_RIGHT);
  }
  if (r.dir) icon(o, &ticon_right_18, theme::muted, CW - 12 - 18, 17);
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
  header(s, title, back, (picking && folder.empty()) ? &ticon_x_22 : &ticon_left_22, CW - 54 - 70);
  lv_obj_t *allb = box(s, W - PAD - 60, 16, 60, 44, 22, theme::surface2);
  center(allb, "All", &inter_14_600, BLUE);
  on_click(allb, all);

  // Where we are.
  char crumb[160];
  if (picking && folder.empty()) {
    char f[16];
    fmt_bytes(f, sizeof f, (double)snap.sd_free);
    snprintf(crumb, sizeof crumb, "Saves to %s \xC2\xB7 %s free", engine::download_dir(), f);
    icon(s, &ticon_sd_16, theme::muted, PAD, 72);
  } else {
    snprintf(crumb, sizeof crumb, "%s%s%s", have ? t.name.c_str() : "", folder.empty() ? "" : " / ", folder.c_str());
    icon(s, &ticon_folder_16, theme::muted, PAD, 72);
  }
  line(s, crumb, &inter_13_500, theme::muted, PAD + 22, 71, CW - 22);

  const int top = 100, bottom = H - 18 - 52 - 10;
  lv_obj_t *card = box(s, PAD, top, CW, bottom - top, 18, theme::surface);
  lv_obj_set_style_clip_corner(card, true, 0);
  lv_obj_add_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(card, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(card, LV_SCROLLBAR_MODE_OFF);
  scroller(card);
  if (load_failed || fl.empty()) {
    lv_obj_t *m = center(card, load_failed ? "Could not read the file list." : "No files yet.", &inter_14_500, theme::muted);
    (void)m;
  }
  const int n = rows.size() < (size_t)MAX_ROWS ? rows.size() : MAX_ROWS;
  for (int i = 0; i < n; i++) row(card, i, i * 52, progress);
  if ((int)rows.size() > n) {
    char b[40];
    snprintf(b, sizeof b, "and %d more", (int)rows.size() - n);
    line(card, b, &inter_13_500, theme::muted, 0, n * 52 + 16, CW, LV_TEXT_ALIGN_CENTER);
  }

  // The totals and Done / Start.
  const Sum all_ = sum("");
  const int64_t ps = picked_size();
  char a[24], b[64], tot[16];
  fmt_bytes(a, sizeof a, (double)ps);
  snprintf(b, sizeof b, "%s picked", a);
  text(s, b, &inter_15_600, theme::text, PAD, H - 18 - 48);
  fmt_bytes(tot, sizeof tot, (double)all_.size);
  snprintf(b, sizeof b, "%d of %d files \xC2\xB7 of %s", all_.on, all_.files, tot);
  line(s, b, &inter_13_500, theme::muted, PAD, H - 18 - 26, 180);
  const bool none = all_.on == 0;
  if (picking) {
    const bool too_big = ps > (int64_t)snap.sd_free;
    if (too_big)
      button(s, W - PAD - 150, H - 18 - 52, 150, 52, "Too big", nullptr, ORANGE, Style::Tint, finish);
    else
      button(s, W - PAD - 140, H - 18 - 52, 140, 52, "Start", &ticon_down_20, none ? theme::selected : BLUE,
             none ? Style::Plain : Style::Solid, finish);
  } else {
    button(s, W - PAD - 120, H - 18 - 52, 120, 52, "Done", nullptr, none ? theme::muted : BLUE,
           none ? Style::Plain : Style::Tint, finish);
  }
}

}  // namespace tui
