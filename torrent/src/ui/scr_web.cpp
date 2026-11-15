// Settings > Web page: where the page is, and its password. The board shows
// the password only when it made it up; one chosen on the page stays hidden.
// "New password" makes one up (the way back in when it is forgotten).
#include <string.h>

#include "../auth.h"
#include "../web.h"
#include "ui.h"

namespace tui {

static constexpr uint32_t BLUE = 0x46B4FF;

static void to_settings(int) { show(Screen::Settings); }
static void renew(int) {
  auth::generate();
  rebuild();
}

void web_screen(lv_obj_t *s) {
  header(s, "Web page", to_settings);

  lv_obj_t *net = box(s, PAD, 70, CW, 76, 18, theme::surface);
  text(net, "Wi-Fi", &inter_15_500, theme::text, 16, 12);
  line(net, web::connected() ? web::ssid() : "Not connected", &inter_14_500, theme::muted, CW - 16 - 200, 13, 200,
       LV_TEXT_ALIGN_RIGHT);
  text(net, "Address", &inter_15_500, theme::text, 16, 42);
  char url[48];
  web::url(url, sizeof url);
  const size_t n = strlen(url);
  if (n && url[n - 1] == '/') url[n - 1] = 0;  // 192.168.1.20, not 192.168.1.20/
  line(net, url[0] ? url + 7 : "-", &inter_14_500, theme::muted, CW - 16 - 200, 43, 200, LV_TEXT_ALIGN_RIGHT);

  lv_obj_t *pw = box(s, PAD, 156, CW, 132, 18, theme::surface);
  text(pw, "Password", &inter_15_500, theme::text, 16, 12);
  const std::string p = auth::shown();
  if (!p.empty()) {
    lv_obj_t *l = line(pw, p.c_str(), &inter_22_600, theme::text, 16, 36, CW - 32);
    lv_obj_set_style_text_letter_space(l, 1, 0);
  } else {
    line(pw, "One you chose on the web page", &inter_14_500, theme::muted, 16, 42, CW - 32);
  }
  button(pw, 12, 132 - 12 - 44, CW - 24, 44, "New password", nullptr, BLUE, Style::Tint, renew);

  lv_obj_t *d = text(s,
                     "Sign in on the page with it, or scan the QR code on Add torrent. A new password signs "
                     "every phone and computer out.",
                     &inter_13_500, theme::muted, PAD + 4, 300);
  lv_obj_set_width(d, CW - 8);
  lv_obj_set_style_text_line_space(d, 4, 0);
}

}  // namespace tui
