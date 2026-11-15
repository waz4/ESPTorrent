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

static constexpr uint32_t BLUE = 0x46B4FF, PURPLE = 0xA88BFF, ORANGE = 0xFF8F45;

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

static void segment(lv_obj_t *s) {
  lv_obj_t *seg = box(s, PAD, 70, CW, 48, 22, theme::surface);
  const int bw = (CW - 12) / 2;
  for (int i = 0; i < 2; i++) {
    const bool on = (int)add_sd == i;
    lv_obj_t *b = box(seg, 4 + i * (bw + 4), 4, bw, 40, 18, on ? theme::selected : theme::surface);
    if (!on) lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_t *row = clear(b, 0, 0, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);
    const uint32_t col = on ? theme::text : theme::muted;
    icon(row, i ? &ticon_sd_18 : &ticon_phone_18, col, 0, 0);
    text(row, i ? "SD card" : "Phone", &inter_14_600, col, 0, 0);
    lv_obj_center(row);
    on_click(b, tab, i);
  }
}

static void phone(lv_obj_t *s, int top) {
  lv_obj_t *card = box(s, PAD, top, CW, H - 18 - top, 18, theme::surface);
  char url[96];
  web::sign_in_url(url, sizeof url);  // signs the phone in: it can see the board
  if (!url[0]) {
    lv_obj_t *i = icon(card, &ticon_wifi_28, theme::muted, (CW - 28) / 2, 90);
    (void)i;
    line(card, "Wi-Fi is not connected", &inter_15_600, theme::text, 0, 136, CW, LV_TEXT_ALIGN_CENTER);
    lv_obj_t *d = text(card,
                       net::configured() ? "Trying to get back on the network. Or set up another one."
                                         : "The web page needs the board on your Wi-Fi.",
                       &inter_13_500, theme::muted, 24, 162);
    lv_obj_set_width(d, CW - 48);
    lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
    button(card, 16, 214, CW - 32, 48, "Set up Wi-Fi", &ticon_wifi_20, 0x46B4FF, Style::Tint, go_wifi);
    return;
  }
  const int card_h = H - 18 - top, qy = (card_h - 172 - 12 - 40) / 2;
  qr_box(card, (CW - 172) / 2, qy, url);
  line(card, "Scan to open the web page", &inter_15_600, theme::text, 0, qy + 172 + 12, CW, LV_TEXT_ALIGN_CENTER);
  line(card, "or open esptorrent.local on the same Wi-Fi", &inter_13_500, theme::muted, 0, qy + 172 + 34, CW,
       LV_TEXT_ALIGN_CENTER);
}

static void sd_card(lv_obj_t *s, int top) {
  scan();
  char b[64];
  snprintf(b, sizeof b, "%s \xC2\xB7 %d file%s", engine::torrent_dir(), (int)found.size(), found.size() == 1 ? "" : "s");
  icon(s, &ticon_folder_16, theme::muted, PAD, top + 2);
  line(s, b, &inter_13_500, theme::muted, PAD + 22, top + 1, CW - 22);
  const int ct = top + 30;
  lv_obj_t *card = box(s, PAD, ct, CW, H - ct, 18, theme::surface);
  lv_obj_set_style_clip_corner(card, true, 0);
  lv_obj_add_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(card, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(card, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_style_pad_bottom(card, 28, 0);
  scroller(card);
  if (found.empty()) {
    lv_obj_t *d = text(card, "Put .torrent files in /torrents on the card, or add one from your phone.", &inter_14_500,
                       theme::muted, 24, 60);
    lv_obj_set_width(d, CW - 48);
    lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
    return;
  }
  for (size_t i = 0; i < found.size() && i < 100; i++) {
    const std::string path = std::string(engine::torrent_dir()) + "/" + found[i].name;
    const bool done = engine::added(path);
    lv_obj_t *o = clear(card, 0, i * 52, CW, 52);
    if (done) lv_obj_set_style_opa(o, 140, 0);
    if (i) box(o, 0, 0, CW, 1, 0, 0x1A1D21);
    icon(o, &ticon_file_20, theme::muted, 14, 16);
    line(o, found[i].name.c_str(), &inter_15_600, theme::text, 46, 7, CW - 46 - 44);
    char d[32];
    if (done) strlcpy(d, "Already added", sizeof d);
    else day(found[i].mtime, d, sizeof d);
    line(o, d, &inter_13_500, theme::muted, 46, 27, CW - 46 - 44);
    icon(o, done ? &ticon_check_18 : &ticon_right_18, theme::muted, CW - 12 - 18, 17);
    if (!done) on_click(o, pick_file, i);
  }
  fade_bottom(s, PAD, H - 28, CW, 28);
}

static bool add_online;
static bool add_update() { return add_sd || web::connected() == add_online; }  // the QR code needs the network

void add(lv_obj_t *s) {
  add_online = web::connected();
  on_update(add_update);
  header(s, "Add torrent", back);
  segment(s);
  int top = 128;
  if (!add_error.empty()) {
    line(s, add_error.c_str(), &inter_13_500, ORANGE, PAD, top, CW);
    top += 22;
  }
  if (add_sd) sd_card(s, top);
  else phone(s, top);
}

// ---- Waiting for a magnet link's file list ----

static lv_obj_t *m_peers, *m_name;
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
  snprintf(b, sizeof b, "From %d peer%s \xC2\xB7 %lu:%02lu", t.peers, t.peers == 1 ? "" : "s", (unsigned long)(s / 60),
           (unsigned long)(s % 60));
  lv_label_set_text(m_peers, b);
  lv_label_set_text(m_name, t.name.c_str());
  return true;
}

void meta(lv_obj_t *s) {
  if (m_gid != gid) {
    m_gid = gid;
    m_since = millis();
  }
  header(s, "New torrent", cancel, &ticon_x_22);
  lv_obj_t *ring = box(s, (W - 72) / 2, 128, 72, 72, 36, PURPLE);
  lv_obj_set_style_bg_color(ring, tint(PURPLE), 0);
  lv_obj_t *i = icon(ring, &ticon_magnet_28, PURPLE, 0, 0);
  lv_obj_center(i);
  line(s, "Getting the file list", &inter_17_600, theme::text, PAD, 218, CW, LV_TEXT_ALIGN_CENTER);
  m_peers = line(s, "", &inter_14_500, theme::muted, PAD, 244, CW, LV_TEXT_ALIGN_CENTER);
  m_name = line(s, "", &inter_13_500, theme::muted, PAD + 14, 276, CW - 28, LV_TEXT_ALIGN_CENTER);
  button(s, PAD, H - 18 - 52, CW, 52, "Download everything, skip choosing", nullptr, theme::text, Style::Plain, skip);
  meta_update();
  on_update(meta_update);
}

}  // namespace tui
