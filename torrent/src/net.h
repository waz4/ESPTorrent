// Wi-Fi: joining the network, getting it back when it drops, and setting it up
// from a phone.
//
// The network to join is the one set up from a phone (kept in NVS), else the
// one in include/secrets.h, else none. When the link drops the driver retries
// at once; if it stays down, tick() starts over every 10 s, backing off to a
// minute, for as long as it takes (a router restart, a trip out of range).
//
// Setup (Settings > Web page > Wi-Fi): the board opens its own network,
// "ESPTorrent-XXXX" with a fresh password, and the screen shows a QR code that
// joins it. The phone then gets a page (a captive portal, so it opens by
// itself) to pick the network and type its password. The board tries it while
// the hotspot stays up, keeps it in NVS when it works, and closes the hotspot a
// little later. When it does not work the old network stays.
#pragma once

#include <stddef.h>

#include <string>

namespace net {

void begin();
void tick();  // from loop(): reconnects, the setup hotspot, its DNS

bool connected();
const char *ssid();  // the network's name while connected, "" otherwise
bool configured();   // there is a network to join

enum class Setup {
  Off,         // no hotspot
  Waiting,     // hotspot up, no phone on it yet
  Joined,      // a phone is on the hotspot
  Connecting,  // trying the network picked on the phone
  Done,        // that network works and is saved; the hotspot closes soon
  Failed,      // it did not work; the hotspot stays up for another try
};
Setup setup();
void setup_start();
void setup_stop();  // closes the hotspot; back to the saved network
const char *ap_name();
const char *ap_pass();
const char *tried();  // the network picked on the phone

// For the setup page (from the web server's task).
bool on_hotspot(int sockfd);          // the request came in over the hotspot
bool scan_json(std::string &out);     // false while a scan runs (one starts if none has)
void pick(const std::string &ssid, const std::string &pass);
void status_json(std::string &out);  // {"st":"connecting","ssid":"..."}

void forget();  // drops the network set up from a phone
void drop();    // test ("w" over USB): leaves the network, as a router going away would

}  // namespace net
