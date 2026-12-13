// LVGL's allocator (LV_STDLIB_CUSTOM in lv_conf.h): its widgets and styles in PSRAM,
// internal RAM only if PSRAM is full. With plain malloc, every allocation under 4 KB
// goes to internal RAM, and a screen's widgets are small: the list screen, one row per
// torrent, is built while the screen it replaces still exists, and on the board with
// ten torrents that took internal RAM down to 252 bytes free, the moment a download
// started. The display's DMA buffers don't come from here (display.cpp allocates them
// in internal RAM itself), so nothing LVGL allocates needs to be in internal RAM.
#include <esp_heap_caps.h>
#include <lvgl.h>

#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM

static constexpr uint32_t PSRAM = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
static constexpr uint32_t INTERNAL = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

extern "C" {

void lv_mem_init(void) {}
void lv_mem_deinit(void) {}
lv_mem_pool_t lv_mem_add_pool(void *, size_t) { return nullptr; }
void lv_mem_remove_pool(lv_mem_pool_t) {}

void *lv_malloc_core(size_t size) { return heap_caps_malloc_prefer(size, 2, PSRAM, INTERNAL); }
void *lv_realloc_core(void *p, size_t size) { return heap_caps_realloc_prefer(p, size, 2, PSRAM, INTERNAL); }
void lv_free_core(void *p) { heap_caps_free(p); }

void lv_mem_monitor_core(lv_mem_monitor_t *) {}
lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }

}  // extern "C"

#endif
