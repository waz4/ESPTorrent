// Wi-Fi, the network clock, and the web page.
//
// The board joins the network in include/secrets.h and answers as
// esptorrent.local. Its page (web/index.html, served at http://<ip>/) does what
// the screen does: the list, a torrent's details and files, adding by magnet
// link or .torrent file, and the settings. It asks for the password first
// (auth.h); the Add screen's QR code signs a phone in by itself.
//
// The page talks to /api/... (JSON out, form fields in). Everything but
// /api/login needs the session cookie; requests that change something also
// need the header "X-ESPT: 1", which another site's page cannot send.
#pragma once

#include "host.h"

#include <stddef.h>

namespace web {

void begin();
void tick();  // from loop(): NTP, and settings changed on the page

bool connected();
const char *ssid();
void url(char *buf, size_t n);          // "http://192.168.1.108/", or "" while offline
void sign_in_url(char *buf, size_t n);  // the same, with a one-time sign-in key

}  // namespace web
