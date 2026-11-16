// The AC firmware's LVGL configuration, plus the QR code widget for the Add screen
// and snapshots (quick settings slides a picture of itself).
#ifndef TORRENT_LV_CONF_H
#define TORRENT_LV_CONF_H
#include "../../include/lv_conf.h"
#undef LV_USE_QRCODE
#define LV_USE_QRCODE 1
#undef LV_USE_SNAPSHOT
#define LV_USE_SNAPSHOT 1
#endif
