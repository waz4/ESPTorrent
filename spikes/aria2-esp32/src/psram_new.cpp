// Every C++ allocation goes to PSRAM. aria2 allocates with new (thousands of
// small objects); left to malloc's default, everything under 4 KB lands in the
// 300 KB of internal RAM, which ran out the moment a 3024-piece download
// started (328 bytes left) and the Wi-Fi driver corrupted itself on a failed
// allocation. Wi-Fi, lwIP and FreeRTOS are C and keep internal RAM via malloc.
#include <esp_heap_caps.h>

#include <new>

static void *ext(size_t n) {
  void *p = heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_malloc(n ? n : 1, MALLOC_CAP_8BIT);  // PSRAM full: internal as a last resort
  if (!p) throw std::bad_alloc();
  return p;
}

void *operator new(size_t n) { return ext(n); }
void *operator new[](size_t n) { return ext(n); }
void *operator new(size_t n, const std::nothrow_t &) noexcept {
  try { return ext(n); } catch (...) { return nullptr; }
}
void *operator new[](size_t n, const std::nothrow_t &) noexcept {
  try { return ext(n); } catch (...) { return nullptr; }
}
void operator delete(void *p) noexcept { heap_caps_free(p); }
void operator delete[](void *p) noexcept { heap_caps_free(p); }
void operator delete(void *p, size_t) noexcept { heap_caps_free(p); }
void operator delete[](void *p, size_t) noexcept { heap_caps_free(p); }
