// Settings > Wi-Fi: the network the board is on, its address, and Tailscale
// when it is turned on (from the web page). "Change Wi-Fi" opens the setup
// hotspot (scr_wifi.cpp), which comes back here. Not in lockdown: go_wifi()
// refuses then, as the setup page changes the Wi-Fi with no password.
#include <WiFi.h>

#include "../net.h"
#include "../tailnet.h"
#include "../web.h"
#include "ui.h"

namespace tui {

static bool online;
static tailnet::State ts;

static void to_settings(int) { show(Screen::Settings); }
static bool update() { return web::connected() == online && tailnet::state() == ts; }

void network_screen(lv_obj_t *s) {
  online = web::connected();
  ts = tailnet::state();
  on_update(update);
  header(s, "Wi-Fi", to_settings);

  const bool set_up = net::configured();
  int y = 80;
  const int step = NARROW ? 56 : 50;
  fact(s, y, "Network", online ? web::ssid() : set_up ? "-" : "None", col::SUB);
  fact(s, y += step, "Status", online ? "Connected" : set_up ? "Reconnecting" : "Not set up",
       online ? col::ACC : col::WARN);
  char ip[24] = "-";
  if (online) snprintf(ip, sizeof ip, "%s", WiFi.localIP().toString().c_str());
  fact(s, y += step, "Address", ip, col::SUB);
  if (ts != tailnet::State::Off) {  // turned on from the web page
    using tailnet::State;
    const char *v = ts == State::Connected ? tailnet::ip()
                    : ts == State::Login ? "Login on page"
                    : ts == State::KeyRejected ? "Key refused"
                    : ts == State::Error ? "Error"
                    : ts == State::Waiting ? "Waiting" : "Connecting";
    fact(s, y += step, "Tailscale", v, ts == State::Connected ? col::SUB : col::WARN);
  }
  hr(s, y + step);
  button(s, PAD, FOOT, CW, 60, set_up ? "Change Wi-Fi" : "Set up Wi-Fi", &ticon_wifi_22, col::ACC,
         set_up ? Style::Tint : Style::Solid, go_wifi);
}

}  // namespace tui
