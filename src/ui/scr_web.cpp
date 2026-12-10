// Settings > Web page: a QR code that signs a phone in, where the page is, the
// Wi-Fi (and setting up another), and the password. The board shows the
// password only when it made it up; one chosen on the page stays hidden. "New
// password" makes one up (the way back in when it is forgotten).
#include <string.h>

#include "../auth.h"
#include "../net.h"
#include "../tailnet.h"
#include "../web.h"
#include "ui.h"

namespace tui {

static bool online;
static tailnet::State ts;

static void to_settings(int) { show(Screen::Settings); }
static void renew(int) {
  auth::generate();
  rebuild();
}
static bool update() { return web::connected() == online && tailnet::state() == ts; }

// A ruled row with its value in capitals at the right.
static void fact(lv_obj_t *l, int y, const char *label, const char *value, uint32_t value_col) {
  hr(l, y);
  text(l, label, &inter_17_600, col::INK, PAD, y + (NARROW ? 8 : 15));
  if (NARROW) cap_line(l, value, value_col, PAD, y + 32, CW);  // under it
  else cap_line(l, value, value_col, W - PAD - 220, y + 18, 220, LV_TEXT_ALIGN_RIGHT);
}

void web_screen(lv_obj_t *s) {
  online = web::connected();
  ts = tailnet::state();
  on_update(update);
  header(s, "Web page", to_settings);

  lv_obj_t *l = clear(s, 0, 70, W, H - 70);
  lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(l, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_style_pad_bottom(l, 40, 0);
  scroller(l);
  int y = 6;

  char url[96];
  if (online) {
    web::sign_in_url(url, sizeof url);
    qr_box(l, (W - QR) / 2, y, url);
    if (NARROW) {
      line(l, "Scan to sign in", &inter_17_600, col::INK, 0, y + QR + 16, W, LV_TEXT_ALIGN_CENTER);
      cap_line(l, "or " TORRENT_HOST ".local", col::SUB, 0, y + QR + 44, W, LV_TEXT_ALIGN_CENTER);
      cap_line(l, "+ password", col::SUB, 0, y + QR + 62, W, LV_TEXT_ALIGN_CENTER);
      y += QR + 96;
    } else {
      line(l, "Scan to sign in on your phone", &inter_17_600, col::INK, 0, y + 188, W, LV_TEXT_ALIGN_CENTER);
      cap_line(l, "or " TORRENT_HOST ".local + password", col::SUB, 0, y + 216, W, LV_TEXT_ALIGN_CENTER);
      y += 252;
    }
  }

  const char *wifi = online ? web::ssid() : net::configured() ? "Reconnecting" : "Not set up";
  fact(l, y, "Wi-Fi", wifi, online ? col::SUB : col::WARN);
  web::url(url, sizeof url);
  const size_t n = strlen(url);
  if (n && url[n - 1] == '/') url[n - 1] = 0;  // 192.168.1.20, not 192.168.1.20/
  fact(l, y + 52, "Address", url[0] ? url + 7 : "-", col::SUB);
  if (ts != tailnet::State::Off) {  // turned on from the web page
    using tailnet::State;
    const char *v = ts == State::Connected ? tailnet::ip()
                    : ts == State::Login ? "Login on page"
                    : ts == State::KeyRejected ? "Key refused"
                    : ts == State::Error ? "Error"
                    : ts == State::Waiting ? "Waiting" : "Connecting";
    fact(l, y + 104, "Tailscale", v, ts == State::Connected ? col::SUB : col::WARN);
    y += 52;
  }
  hr(l, y + 104);
  button(l, PAD, y + 116, CW, 56, net::configured() ? "Change Wi-Fi" : "Set up Wi-Fi", &ticon_wifi_22, col::ACC,
         Style::Tint, go_wifi);
  y += 116 + 56 + 14;

  hr(l, y);
  cap(l, "Password", col::SUB, PAD, y + 16);
  const std::string p = auth::shown();
  if (!p.empty()) {
    lv_obj_t *t = line(l, p.c_str(), NARROW ? &inter_17_600 : &inter_22_600, col::INK, PAD, y + 40, CW);
    lv_obj_set_style_text_letter_space(t, 1, 0);
  } else {
    if (NARROW) para(l, "Chosen on the web page", col::SUB, PAD, y + 40, CW);
    else line(l, "One you chose on the web page", &inter_15_500, col::SUB, PAD, y + 44, CW);
  }
  button(l, PAD, y + 82, CW, 56, "New password", nullptr, col::INK, Style::Plain, renew);
  para(l, "A new password signs every phone and computer out.", col::SUB, PAD, y + 152, CW);
  fade_bottom(s, H - 40, 40);
}

}  // namespace tui
