// LV_ATTRIBUTE_* overrides for the ESP32-S3, included by lv_conf_internal.h.
//
// LVGL marks its pixel loops (blending, masks, colour ops) LV_ATTRIBUTE_FAST_MEM.
// tools/build/lv_fast_iram.py defines LV_FAST_IRAM for the LVGL files whose
// FAST_MEM code should run from IRAM; everywhere else the attribute stays empty.
#pragma once

#if defined(LV_FAST_IRAM) && !defined(__ASSEMBLER__)
#include <esp_attr.h>
#define LV_ATTRIBUTE_FAST_MEM IRAM_ATTR
#endif
