// Adding a torrent: from a phone (a QR code to the board's page) or from the
// .torrent files on the SD card; and the wait for a magnet link's file list.
#include <Arduino.h>
#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <vector>

#include "../net.h"
#include "../web.h"
#include "ui.h"

namespace tui {


struct TorrentFile {
  std::string name;
  time_t mtime;
};
static std::vector<TorrentFile> found;

static void back(int) { show(Screen::List); }
static void tab(int sd) {
  if (add_sd == (bool)sd) return;
  add_sd = sd;
  rebuild();
}

static void pick_file(int i) {
  if (i >= (int)found.size()) return;
  const std::string path = std::string(engine::torrent_dir()) + "/" + found[i].name;
  if (engine::added(path)) return;
  engine::add_torrent(path, false);  // the Added note opens the picker
}

static void scan() {
  found.clear();
  DIR *d = opendir(engine::torrent_dir());
  if (!d) return;
  while (dirent *e = readdir(d)) {
    const size_t n = strlen(e->d_name);
    if (n < 9 || strcasecmp(e->d_name + n - 8, ".torrent") || e->d_name[0] == '.') continue;
    struct stat st;
    const std::string p = std::string(engine::torrent_dir()) + "/" + e->d_name;
    found.push_back({e->d_name, stat(p.c_str(), &st) == 0 ? st.st_mtime : 0});
  }
  closedir(d);
  std::sort(found.begin(), found.end(), [](const TorrentFile &a, const TorrentFile &b) { return a.mtime > b.mtime; });
}

static void day(time_t t, char *b, size_t n) {
  static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  if (t < 1700000000) {
    snprintf(b, n, "On the card");
    return;
  }
  struct tm a, now;
  time_t nt = time(nullptr);
  localtime_r(&t, &a);
  localtime_r(&nt, &now);
  if (a.tm_yday == now.tm_yday && a.tm_year == now.tm_year) snprintf(b, n, "Added today %02d:%02d", a.tm_hour, a.tm_min);
  else snprintf(b, n, "%d %s", a.tm_mday, months[a.tm_mon]);
}

static void phone(lv_obj_t *s, int top) {
  char url[96];
  web::sign_in_url(url, sizeof url);  // signs the phone in: it can see the board
  if (!url[0]) {
    icon(s, &ticon_wifi_32, col::SUB, PAD, top + 24);
    line(s, NARROW ? "No Wi-Fi" : "Wi-Fi is not connected", &inter_22_600, col::INK, PAD, top + 72, CW);
    para(s,
         net::configured() ? "Trying to get back on the network. Or set up another one."
                           : "The web page needs the board on your Wi-Fi.",
         col::SUB, PAD, top + 108, CW);
    button(s, PAD, FOOT, CW, 60, "Set up Wi-Fi", &ticon_wifi_22, col::ACC, Style::Solid, go_wifi);
    return;
  }
  const int qy = top + (H - EDGE - top - QR - 62) / 2;
  qr_box(s, (W - QR) / 2, qy, url);
  line(s, NARROW ? "Scan for the web page" : "Scan to open the web page", NARROW ? &inter_15_600 : &inter_17_600,
       col::INK, 0, qy + QR + 16, W, LV_TEXT_ALIGN_CENTER);
  cap_line(s, "or " TORRENT_HOST ".local", col::SUB, 0, qy + QR + 46, W, LV_TEXT_ALIGN_CENTER);
}

static void sd_card(lv_obj_t *s, int top) {
  scan();
  char b[64];
  snprintf(b, sizeof b, "%s " DOT " %d file%s", engine::torrent_dir(), (int)found.size(), found.size() == 1 ? "" : "s");
  cap_line(s, b, col::SUB, PAD, top + 10, CW);
  const int ct = top + 36;
  hr(s, ct);
  lv_obj_t *list = clear(s, 0, ct + 1, W, H - ct - 1);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_style_pad_bottom(list, 40, 0);
  scroller(list);
  if (found.empty()) {
    para(list, "Put .torrent files in /torrents on the card, or add one from your phone.", col::SUB, PAD, 24, CW);
    return;
  }
  for (size_t i = 0; i < found.size() && i < 100; i++) {
    const std::string path = std::string(engine::torrent_dir()) + "/" + found[i].name;
    const bool done = engine::added(path);
    lv_obj_t *o = clear(list, 0, i * 64, W, 64);
    if (i) hr(o, 0);
    line(o, found[i].name.c_str(), &inter_17_600, done ? col::DIM : col::INK, PAD, 11, CW - 34);
    char d[32];
    if (done) strlcpy(d, "Already added", sizeof d);
    else day(found[i].mtime, d, sizeof d);
    cap_line(o, d, done ? col::DIM : col::SUB, PAD, 37, CW - 34);
    icon(o, done ? &ticon_check_18 : &ticon_right_18, col::DIM, W - PAD - 18, 23);
    if (!done) on_click(o, pick_file, i);
  }
  fade_bottom(s, H - 40, 40);
}

static bool add_online;
static bool add_update() { return add_sd || web::connected() == add_online; }  // the QR code needs the network

void add(lv_obj_t *s) {
  add_online = web::connected();
  on_update(add_update);
  header(s, NARROW ? "Add" : "Add torrent", back);
  static const char *const TABS[] = {"From a phone", "From the SD card"};
  static const char *const SHORT[] = {"Phone", "SD card"};
  tabs(s, 64, NARROW ? SHORT : TABS, nullptr, 2, add_sd, tab);
  hr(s, 108);
  int top = 109;
  if (!add_error.empty()) {
    lv_obj_t *e = para(s, add_error.c_str(), col::WARN, PAD, top + 10, CW);
    lv_obj_update_layout(e);
    top += 10 + lv_obj_get_height(e) + 6;
    if (add_sd) hr(s, top);
  }
  if (add_sd) sd_card(s, top);
  else phone(s, top);
}

// ---- Waiting for a magnet link's file list ----

static lv_obj_t *m_peers, *m_peers_cap, *m_time, *m_name;
static uint32_t m_since;
static std::string m_gid;

static void cancel(int) {
  engine::remove(gid, false);
  show(Screen::List);
}
static void skip(int) {
  engine::skip_picking(gid);
  show(Screen::List);
}

static bool meta_update() {
  engine::Torrent t;
  if (!torrent(t)) return true;  // its file list just came: the FileList note moves on
  const uint32_t s = (millis() - m_since) / 1000;
  char b[48];
  snprintf(b, sizeof b, "%d", t.peers > 999 ? 999 : t.peers);
  lv_label_set_text(m_peers, b);
  if (!NARROW) lv_obj_set_x(m_peers_cap, right_of(m_peers) + 10);
  snprintf(b, sizeof b, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  cap_set(m_time, b);
  lv_label_set_text(m_name, t.name.c_str());
  return true;
}

void meta(lv_obj_t *s) {
  if (m_gid != gid) {
    m_gid = gid;
    m_since = millis();
  }
  header(s, NARROW ? "Torrent" : "New torrent", cancel, &ticon_x_22);
  if (NARROW) {  // the time under the caption, the figure's label under the figure
    cap_line(s, NARROW ? "Getting files" : "Getting file list", col::ACC, PAD, 84, CW, LV_TEXT_ALIGN_LEFT, true);
    m_time = cap_line(s, "", col::SUB, PAD, 106, CW);
    m_peers = text(s, "", &doto_80, col::INK, PAD, 142);
    m_peers_cap = cap(s, "Peers", col::SUB, PAD, 206, true);
    hr(s, 236);
    m_name = para(s, "", col::INK, PAD, 252, CW);
    lv_obj_set_height(m_name, 66);
    lv_label_set_long_mode(m_name, LV_LABEL_LONG_DOT);
    para(s, "Once it comes you choose which files to download.", col::SUB, PAD, 330, CW);
    button(s, PAD, FOOT, CW, 60, "Skip, download all", nullptr, col::INK, Style::Plain, skip);
    meta_update();
    on_update(meta_update);
    return;
  }
  cap(s, "Getting the file list", col::ACC, PAD, 84, true);
  m_time = cap_line(s, "", col::SUB, W - PAD - 80, 84, 80, LV_TEXT_ALIGN_RIGHT);
  // How many peers it is asking, as the figure.
  m_peers = text(s, "", &doto_130, col::INK, PAD, 118);
  m_peers_cap = cap(s, "Peers", col::SUB, PAD, 118 + 91 - 14, true);
  hr(s, 236);
  m_name = line(s, "", &inter_17_600, col::INK, PAD, 252, CW);
  para(s, "Once it comes you choose which files to download.", col::SUB, PAD, 282, CW);
  button(s, 16, FOOT, W - 32, 60, "Skip, download it all", nullptr, col::INK, Style::Plain, skip);
  meta_update();
  on_update(meta_update);
}

}  // namespace tui
