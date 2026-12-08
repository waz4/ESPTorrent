// Where downloads go: the SD card on this board's pins, mounted at /sd, or in
// the torrent_ramdisk build with no card, a RAM disk in PSRAM. Then the engine.
#pragma once

namespace storage {
void begin();  // after Wi-Fi is started: mounts, then starts the engine
}
