// The AC firmware's LVGL configuration, plus the QR code widget for the Add screen.
#ifndef TORRENT_LV_CONF_H
#define TORRENT_LV_CONF_H
#include "../../include/lv_conf.h"
#undef LV_USE_QRCODE
#define LV_USE_QRCODE 1
#endif
