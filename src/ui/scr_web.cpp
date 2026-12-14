// Settings > Web page: everything needed to sign in, on one screen with no
// scrolling. A QR code that signs a phone in, the page's address, and the
// password. The board shows the password only when it made it up; one chosen
// on the page stays hidden. "New password" makes one up (the way back in when
// it is forgotten). The Wi-Fi itself is Settings > Wi-Fi (scr_network.cpp).
//
// Lockdown never reaches this screen (the board shows only its locked standby),
// and auth refuses to show, make up or hand out anything then as well.
#include <string.h>

#include "../auth.h"
#include "../host.h"
#include "../web.h"
#include "ui.h"

namespace tui {

static bool online;

static void to_settings(int) { show(Screen::Settings); }
static void to_network(int) { show(Screen::Network); }
static void renew(int) {
  if (auth::generate()) rebuild();
}
static bool update() { return web::connected() == online; }

void web_screen(lv_obj_t *s) {
  online = web::connected();
  on_update(update);
  header(s, "Web page", to_settings);

  int y;
  char url[96];
  if (online) {
    web::sign_in_url(url, sizeof url);
    qr_box(s, (W - QR) / 2, 72, url);
    line(s, NARROW ? "Scan to sign in" : "Scan to sign in on your phone", &inter_17_600, col::INK, 0, 72 + QR + 8, W,
         LV_TEXT_ALIGN_CENTER);
    y = 72 + QR + (NARROW ? 40 : 34);
  } else {
    line(s, "Needs Wi-Fi", &inter_22_600, col::INK, PAD, 92, CW);
    para(s, "The page is served over the board's Wi-Fi. Connect it first.", col::SUB, PAD, 128, CW);
    button(s, PAD, NARROW ? 200 : 180, CW, 56, "Wi-Fi", &ticon_wifi_22, col::ACC, Style::Tint, to_network);
    y = NARROW ? 280 : 278;
  }

  // Where the page is: its name at the left, and the IP for when .local doesn't resolve.
  web::url(url, sizeof url);
  const size_t n = strlen(url);
  if (n && url[n - 1] == '/') url[n - 1] = 0;  // 192.168.1.20, not 192.168.1.20/
  fact(s, y, TORRENT_HOST ".local", url[0] ? url + 7 : "-", col::SUB);
  y += NARROW ? 56 : 50;

  // The password, in place of the Wi-Fi line it used to sit below.
  hr(s, y);
  text(s, "Password", &inter_17_600, col::INK, PAD, y + (NARROW ? 8 : 15));
  const std::string p = auth::shown();
  lv_obj_t *t;
  if (!p.empty()) {
    t = NARROW ? line(s, p.c_str(), &inter_17_600, col::ACC, PAD, y + 32, CW)
               : line(s, p.c_str(), &inter_22_600, col::ACC, W - PAD - 200, y + 12, 200, LV_TEXT_ALIGN_RIGHT);
    lv_obj_set_style_text_letter_space(t, 1, 0);
  } else {
    t = NARROW ? cap_line(s, "Chosen on the page", col::SUB, PAD, y + 34, CW)
               : cap_line(s, "Chosen on the page", col::SUB, W - PAD - 200, y + 18, 200, LV_TEXT_ALIGN_RIGHT);
  }
  y += NARROW ? 56 : 50;
  hr(s, y);
  if (NARROW) para(s, "A new password signs every phone and computer out.", col::SUB, PAD, y + 12, CW);
  button(s, PAD, NARROW ? FOOT : H - EDGE - 54, CW, NARROW ? 60 : 54, "New password", nullptr, col::INK, Style::Plain,
         renew);
}

}  // namespace tui
