// The board's network name: mDNS NAME.local and the DHCP host name. A second
// board builds with another one (-DTORRENT_HOST), so both can share a network.
#pragma once

#ifndef TORRENT_HOST
#define TORRENT_HOST "esptorrent"
#endif
