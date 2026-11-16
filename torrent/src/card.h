#pragma once
// The SD card, mounted at /sd through our own FatFs build (fatfs_exfat), which
// reads exFAT as well as FAT32. Stands in for Arduino's SD_MMC, whose FatFs is
// built without exFAT. 1-bit bus, slot 1, 40 MHz, 5 open files (as SD_MMC).
#include <stdint.h>

namespace card {
bool mount(const char *at);  // false: no card, or not FAT32/exFAT
void unmount();              // flushes and lets go of the card
bool mounted();
uint64_t total();            // bytes
uint64_t used();
bool exfat();                // files over 4 GB fit
const char *drive();         // FatFs drive, "0:"
}  // namespace card
