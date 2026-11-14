// Wi-Fi, the network clock, and the page a phone adds torrents on.
//
// The board joins the network in include/secrets.h and answers as
// esptorrent.local. Its page (http://<ip>/, the Add screen's QR code) takes a
// magnet link or a .torrent file: a magnet goes straight to the engine, a file
// is saved in /sd/torrents first. Either way the board's screen then shows the
// file picker.
#pragma once

#include <stddef.h>

namespace web {

void begin();
void tick();  // from loop()

bool connected();
const char *ssid();
void url(char *buf, size_t n);  // "http://192.168.1.108/", or "" while offline

}  // namespace web
