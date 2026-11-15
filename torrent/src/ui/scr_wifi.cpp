// Settings > Web page > Wi-Fi: the board's own network (net.h), with a QR code
// that joins it. The phone then gets a page to pick the network; this screen
// follows along, and says when it worked.
#include <stdio.h>

#include "../net.h"
#include "ui.h"

namespace tui {

static constexpr uint32_t BLUE = 0x46B4FF, GREEN = 0x5FD38D, ORANGE = 0xFF8F45;
static net::Setup shown_st;

void go_wifi(int) {
  net::setup_start();
  show(Screen::Wifi);
}

static void leave(int) {
  net::setup_stop();
  show(Screen::Web);
}

static bool update() { return net::setup() == shown_st; }

static lv_obj_t *para(lv_obj_t *p, const char *s, int y) {
  lv_obj_t *d = text(p, s, &inter_13_500, theme::muted, 20, y);
  lv_obj_set_width(d, CW - 40);
  lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_line_space(d, 3, 0);
  return d;
}

static void ring(lv_obj_t *p, const lv_image_dsc_t *img, uint32_t col, int y) {
  lv_obj_t *r = box(p, (CW - 72) / 2, y, 72, 72, 36, theme::surface);
  lv_obj_set_style_bg_color(r, tint(col), 0);
  lv_obj_t *i = icon(r, img, col, 0, 0);
  lv_obj_center(i);
}

void wifi_screen(lv_obj_t *s) {
  using net::Setup;
  shown_st = net::setup();
  on_update(update);
  header(s, "Wi-Fi", leave);
  const int top = 70, ch = H - 18 - top;
  lv_obj_t *card = box(s, PAD, top, CW, ch, 18, theme::surface);
  char b[128];

  switch (shown_st) {
    case Setup::Off:  // closed by itself (it worked) or never opened
      ring(card, &ticon_wifi_28, BLUE, 70);
      line(card, net::connected() ? net::ssid() : "Not connected", &inter_17_600, theme::text, 0, 160, CW,
           LV_TEXT_ALIGN_CENTER);
      button(card, 16, ch - 16 - 52, CW - 32, 52, "Set up again", nullptr, BLUE, Style::Tint, go_wifi);
      return;
    case Setup::Connecting:
      ring(card, &ticon_wifi_28, BLUE, 70);
      snprintf(b, sizeof b, "Joining %s", net::tried());
      line(card, b, &inter_17_600, theme::text, 16, 160, CW - 32, LV_TEXT_ALIGN_CENTER);
      para(card, "This takes up to 20 seconds.", 190);
      return;
    case Setup::Done:
      ring(card, &ticon_check_28, GREEN, 70);
      snprintf(b, sizeof b, "Connected to %s", net::tried());
      line(card, b, &inter_17_600, theme::text, 16, 160, CW - 32, LV_TEXT_ALIGN_CENTER);
      para(card, "Saved: the board joins it from now on. Its own network closes in a moment.", 190);
      button(card, 16, ch - 16 - 52, CW - 32, 52, "Done", nullptr, GREEN, Style::Tint, leave);
      return;
    default: break;
  }

  // Waiting, Joined, Failed: the QR code that joins the board's network.
  snprintf(b, sizeof b, "WIFI:T:WPA;S:%s;P:%s;;", net::ap_name(), net::ap_pass());
  qr_box(card, (CW - 172) / 2, 16, b);
  const bool failed = shown_st == Setup::Failed, joined = shown_st == Setup::Joined;
  if (failed) snprintf(b, sizeof b, "Could not join %s", net::tried());
  else snprintf(b, sizeof b, joined ? "Phone connected" : "Scan to join %s", net::ap_name());
  line(card, b, &inter_15_600, failed ? ORANGE : theme::text, 16, 200, CW - 32, LV_TEXT_ALIGN_CENTER);
  if (failed) para(card, "Check the password and try again on the phone.", 226);
  else if (joined) para(card, "Pick the network on the page it opened. No page? Open 192.168.4.1 on it.", 226);
  else {
    snprintf(b, sizeof b, "Then pick the network on the page that opens. Or join %s by hand, password:",
             net::ap_name());
    para(card, b, 226);
  }
  lv_obj_t *pw = line(card, net::ap_pass(), &inter_22_600, theme::text, 16, ch - 16 - 30, CW - 32, LV_TEXT_ALIGN_CENTER);
  lv_obj_set_style_text_letter_space(pw, 1, 0);
}

}  // namespace tui
