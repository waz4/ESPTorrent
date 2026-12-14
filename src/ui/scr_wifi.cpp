// Settings > Web page > Wi-Fi: the board's own network (net.h), with a QR code
// that joins it. The phone then gets a page to pick the network; this screen
// follows along, and says when it worked.
#include <stdio.h>

#include "../net.h"
#include "ui.h"

namespace tui {

static net::Setup shown_st;

void go_wifi(int) {
  if (locked_down()) return;  // the setup page changes the Wi-Fi with no password
  net::setup_start();
  show(Screen::Wifi);
}

static void leave(int) {
  net::setup_stop();
  show(Screen::Network);
}

static bool update() { return net::setup() == shown_st; }

// An icon, a title and a paragraph, from the left.
static void notice(lv_obj_t *s, const lv_image_dsc_t *img, uint32_t color, const char *title, const char *body) {
  icon(s, img, color, PAD, 104);
  if (NARROW) {  // the title may take two lines
    lv_obj_t *t = text(s, title, &inter_22_600, col::INK, PAD, 154);
    lv_obj_set_width(t, CW);
    lv_obj_update_layout(t);
    if (body) para(s, body, col::SUB, PAD, 154 + lv_obj_get_height(t) + 12, CW);
    return;
  }
  line(s, title, &inter_22_600, col::INK, PAD, 154, CW);
  if (body) para(s, body, col::SUB, PAD, 192, CW);
}

void wifi_screen(lv_obj_t *s) {
  using net::Setup;
  shown_st = net::setup();
  on_update(update);
  header(s, "Wi-Fi", leave);
  char b[128];

  switch (shown_st) {
    case Setup::Off:  // closed by itself (it worked) or never opened
      notice(s, &ticon_wifi_32, net::connected() ? col::ACC : col::SUB, net::connected() ? net::ssid() : "Not connected",
             nullptr);
      button(s, PAD, FOOT, CW, 60, "Set up again", nullptr, col::ACC, Style::Tint, go_wifi);
      return;
    case Setup::Connecting:
      snprintf(b, sizeof b, "Joining %s", net::tried());
      notice(s, &ticon_wifi_32, col::ACC, b, "This takes up to 20 seconds.");
      return;
    case Setup::Done:
      snprintf(b, sizeof b, "Connected to %s", net::tried());
      notice(s, &ticon_check_32, col::ACC, b, "Saved: the board joins it from now on. Its own network closes in a moment.");
      button(s, PAD, FOOT, CW, 60, "Done", nullptr, col::ACC, Style::Solid, leave);
      return;
    default: break;
  }

  // Waiting, Joined, Failed: the QR code that joins the board's network.
  snprintf(b, sizeof b, "WIFI:T:WPA;S:%s;P:%s;;", net::ap_name(), net::ap_pass());
  qr_box(s, (W - QR) / 2, 72, b);
  const int ty = 72 + QR + 12;  // the text under the code
  const bool failed = shown_st == Setup::Failed, joined = shown_st == Setup::Joined;
  if (failed) snprintf(b, sizeof b, "Could not join %s", net::tried());
  else snprintf(b, sizeof b, joined ? "Phone connected" : "Scan to join %s", net::ap_name());
  lv_obj_t *head;
  if (NARROW) {  // the line may wrap
    head = text(s, b, &inter_17_600, failed ? col::WARN : col::INK, PAD, ty);
    lv_obj_set_width(head, CW);
    lv_obj_set_style_text_align(head, LV_TEXT_ALIGN_CENTER, 0);
  } else {
    head = line(s, b, &inter_17_600, failed ? col::WARN : col::INK, PAD, ty, CW, LV_TEXT_ALIGN_CENTER);
  }
  lv_obj_update_layout(head);
  const int py = ty + lv_obj_get_height(head) + 8;
  lv_obj_t *body;
  if (failed) body = para(s, "Check the password and try again on the phone.", col::SUB, PAD, py, CW, LV_TEXT_ALIGN_CENTER);
  else if (joined)
    body = para(s, "Pick the network on the page it opened. No page? Open 192.168.4.1 on it.", col::SUB, PAD, py, CW,
                LV_TEXT_ALIGN_CENTER);
  else {
    snprintf(b, sizeof b, "Then pick the network on the page that opens. Or join it by hand, password:");
    body = para(s, b, col::SUB, PAD, py, CW, LV_TEXT_ALIGN_CENTER);
  }
  lv_obj_update_layout(body);
  const int hy = NARROW ? py + lv_obj_get_height(body) + 14 : 356;
  hr(s, hy);
  cap(s, "Password", col::SUB, PAD, hy + 28);
  lv_obj_t *pw = NARROW ? line(s, net::ap_pass(), &inter_22_600, col::INK, PAD, hy + 50, CW)
                        : line(s, net::ap_pass(), &inter_22_600, col::INK, W - PAD - 220, hy + 22, 220, LV_TEXT_ALIGN_RIGHT);
  lv_obj_set_style_text_letter_space(pw, 1, 0);
}

}  // namespace tui
