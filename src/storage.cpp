#include "storage.h"

#include <Arduino.h>

#include "a2e/ramfs.h"
#include "card.h"
#include "engine.h"
#include "pin_config.h"

namespace storage {

void begin() {
  engine::Config cfg;
  cfg.state = ".esptorrent";  // where 1.0 kept the list and session: cards in use keep their torrents
  cfg.task_core = 1;  // away from Wi-Fi and lwIP on core 0: 22% faster (aria2-embedded PR #4)
  if (card::mount("/sd", card::Pins{SDMMC_CLK, SDMMC_CMD, SDMMC_DATA})) {
    cfg.storage.root = "/sd";
    cfg.storage.total = card::total;
    cfg.storage.used = card::used;
    cfg.storage.fatfs_drive = card::drive();
  }
#ifdef RAM_DISK
  else if (a2e::ramfs::begin("/sd", RAM_DISK)) {
    Serial.printf("[storage] no SD card: a %u KB RAM disk instead\n", (unsigned)(RAM_DISK >> 10));
    cfg.storage.root = "/sd";
    cfg.storage.ram = true;
    cfg.storage.total = [] { return (uint64_t)a2e::ramfs::bytes_cap(); };
    cfg.storage.used = [] { return (uint64_t)a2e::ramfs::bytes_used(); };
  }
#endif
  engine::begin(cfg);
}

}  // namespace storage
