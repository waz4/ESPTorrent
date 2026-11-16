#include "card.h"

#include <Arduino.h>
#include <driver/sdmmc_host.h>
#include <sdmmc_cmd.h>

#include "../../spikes/aria2-esp32/lib/fatfs_exfat/esp_vfs_fat.h"
#include "../../spikes/aria2-esp32/lib/fatfs_exfat/diskio_sdmmc.h"
#include "pin_config.h"

namespace card {

static sdmmc_card_t *sd = nullptr;
static char path[16] = "/sd";
static char drv[4] = "0:";

bool mount(const char *at) {
  if (sd) return true;
  snprintf(path, sizeof(path), "%s", at);
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.slot = SDMMC_HOST_SLOT_1;
  host.flags = SDMMC_HOST_FLAG_1BIT;
  host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.clk = (gpio_num_t)SDMMC_CLK;
  slot.cmd = (gpio_num_t)SDMMC_CMD;
  slot.d0 = (gpio_num_t)SDMMC_DATA;
  slot.d1 = slot.d2 = slot.d3 = GPIO_NUM_NC;
  slot.width = 1;
  esp_vfs_fat_sdmmc_mount_config_t cfg = {};
  cfg.format_if_mount_failed = false;  // never wipe a card on its own
  cfg.max_files = 5;
  esp_err_t r = esp_vfs_fat_sdmmc_mount(path, &host, &slot, &cfg, &sd);
  if (r != ESP_OK) {
    Serial.printf("[card] mount failed: %s\n", esp_err_to_name(r));
    sd = nullptr;
    return false;
  }
  snprintf(drv, sizeof(drv), "%u:", (unsigned)ff_diskio_get_pdrv_card(sd));
  Serial.printf("[card] %s at %s (%s)\n", exfat() ? "exFAT" : "FAT", path, drv);
  return true;
}

void unmount() {
  if (!sd) return;
  esp_vfs_fat_sdcard_unmount(path, sd);
  sd = nullptr;
}

bool mounted() { return sd != nullptr; }

static FATFS *fs(DWORD *free_clusters) {
  FATFS *f = nullptr;
  if (!sd || f_getfree(drv, free_clusters, &f) != FR_OK) return nullptr;
  return f;
}

static uint64_t cluster_bytes(FATFS *f) {
#if FF_MAX_SS != FF_MIN_SS
  return (uint64_t)f->csize * f->ssize;
#else
  return (uint64_t)f->csize * FF_SS_SDCARD;
#endif
}

uint64_t total() {
  DWORD n;
  FATFS *f = fs(&n);
  return f ? (uint64_t)(f->n_fatent - 2) * cluster_bytes(f) : 0;
}

uint64_t used() {
  DWORD n;
  FATFS *f = fs(&n);
  return f ? (uint64_t)(f->n_fatent - 2 - n) * cluster_bytes(f) : 0;
}

bool exfat() {
  DWORD n;
  FATFS *f = fs(&n);
  return f && f->fs_type == FS_EXFAT;
}

const char *drive() { return drv; }

}  // namespace card
