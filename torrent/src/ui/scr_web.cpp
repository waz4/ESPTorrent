// Settings > Web page: a QR code that signs a phone in, where the page is, the
// Wi-Fi (and setting up another), and the password. The board shows the
// password only when it made it up; one chosen on the page stays hidden. "New
// password" makes one up (the way back in when it is forgotten).
#include <string.h>

#include "../auth.h"
#include "../net.h"
#include "../web.h"
#include "ui.h"

namespace tui {

static constexpr uint32_t BLUE = 0x46B4FF;
static bool online;

static void to_settings(int) { show(Screen::Settings); }
static void renew(int) {
  auth::generate();
  rebuild();
}
static bool update() { return web::connected() == online; }

void web_screen(lv_obj_t *s) {
  online = web::connected();
  on_update(update);
  header(s, "Web page", to_settings);

  lv_obj_t *l = clear(s, PAD, 64, CW, H - 64);
  lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(l, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_style_pad_bottom(l, 28, 0);
  scroller(l);
  int y = 6;

  char url[96];
  if (online) {
    web::sign_in_url(url, sizeof url);
    lv_obj_t *q = box(l, 0, y, CW, 262, 18, theme::surface);
    qr_box(q, (CW - 172) / 2, 16, url);
    line(q, "Scan to sign in on your phone", &inter_15_600, theme::text, 0, 200, CW, LV_TEXT_ALIGN_CENTER);
    line(q, "Or open esptorrent.local and use the password", &inter_13_500, theme::muted, 0, 224, CW,
         LV_TEXT_ALIGN_CENTER);
    y += 262 + 10;
  }

  lv_obj_t *net = box(l, 0, y, CW, 136, 18, theme::surface);
  text(net, "Wi-Fi", &inter_15_500, theme::text, 16, 12);
  const char *wifi = online ? web::ssid() : net::configured() ? "Reconnecting..." : "Not set up";
  line(net, wifi, &inter_14_500, online ? theme::muted : 0xFF8F45, CW - 16 - 200, 13, 200, LV_TEXT_ALIGN_RIGHT);
  text(net, "Address", &inter_15_500, theme::text, 16, 42);
  web::url(url, sizeof url);
  const size_t n = strlen(url);
  if (n && url[n - 1] == '/') url[n - 1] = 0;  // 192.168.1.20, not 192.168.1.20/
  line(net, url[0] ? url + 7 : "-", &inter_14_500, theme::muted, CW - 16 - 200, 43, 200, LV_TEXT_ALIGN_RIGHT);
  button(net, 12, 136 - 12 - 48, CW - 24, 48, net::configured() ? "Change Wi-Fi" : "Set up Wi-Fi", &ticon_wifi_20,
         BLUE, Style::Tint, go_wifi);
  y += 136 + 10;

  lv_obj_t *pw = box(l, 0, y, CW, 132, 18, theme::surface);
  text(pw, "Password", &inter_15_500, theme::text, 16, 12);
  const std::string p = auth::shown();
  if (!p.empty()) {
    lv_obj_t *t = line(pw, p.c_str(), &inter_22_600, theme::text, 16, 36, CW - 32);
    lv_obj_set_style_text_letter_space(t, 1, 0);
  } else {
    line(pw, "One you chose on the web page", &inter_14_500, theme::muted, 16, 42, CW - 32);
  }
  button(pw, 12, 132 - 12 - 44, CW - 24, 44, "New password", nullptr, BLUE, Style::Plain, renew);
  y += 132 + 12;

  lv_obj_t *d = text(l, "A new password signs every phone and computer out.", &inter_13_500, theme::muted, 4, y);
  lv_obj_set_width(d, CW - 8);
  lv_obj_set_style_text_line_space(d, 4, 0);
  fade_bottom(s, PAD, H - 28, CW, 28);
}

}  // namespace tui
