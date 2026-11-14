// Catching whatever corrupts internal RAM with DHT on (README, "Open bug").
//
// Serial "w <hex>" with the address of lwIP's g_lwip_protect_mutex (a static,
// so the test script reads it from firmware.elf) arms two checks:
//  - a hardware watchpoint on both cores on the mutex's uxItemSize, which
//    FreeRTOS never writes after creating it: a write there panics with the
//    writer's backtrace;
//  - a task on core 0 that checks the internal heap's canaries (light
//    poisoning is on in the prebuilt core) and the mutex's fixed fields every
//    5 ms, and dumps the memory around the mutex when either goes bad.
#include "memwatch.h"

#include <Arduino.h>
#include <esp_cpu.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <stddef.h>

namespace memwatch {

static volatile uint8_t *mutex = nullptr;  // the StaticQueue_t-shaped object
static volatile bool armed[2] = {false, false};

static constexpr size_t OFF_ITEM_SIZE = offsetof(StaticQueue_t, uxDummy4) + 2 * sizeof(UBaseType_t);
static constexpr size_t OFF_LENGTH = offsetof(StaticQueue_t, uxDummy4) + 1 * sizeof(UBaseType_t);
#if configUSE_QUEUE_SETS
static constexpr size_t OFF_SET = offsetof(StaticQueue_t, pvDummy7);
#endif

static void dump(const char *why) {
  Serial.printf("\n[watch] %s: mutex at %p, %u bytes before and after:\n", why, mutex, 128u);
  const uint8_t *p = (const uint8_t *)mutex - 128;
  for (int row = 0; row < (128 + sizeof(StaticQueue_t) + 128) / 16; row++) {
    Serial.printf("  %p ", p + row * 16);
    for (int i = 0; i < 16; i++) Serial.printf(" %02x", p[row * 16 + i]);
    Serial.print("  ");
    for (int i = 0; i < 16; i++) {
      char c = p[row * 16 + i];
      Serial.print(c >= 32 && c < 127 ? c : '.');
    }
    Serial.println();
  }
  Serial.flush();
}

static bool mutex_ok() {
  const uint8_t *m = (const uint8_t *)mutex;
  if (*(void *const *)m != nullptr) return false;  // pcHead is NULL for a mutex
  if (*(const UBaseType_t *)(m + OFF_LENGTH) != 1) return false;
  if (*(const UBaseType_t *)(m + OFF_ITEM_SIZE) != 0) return false;
#if configUSE_QUEUE_SETS
  if (*(void *const *)(m + OFF_SET) != nullptr) return false;
#endif
  return true;
}

static void arm_here(void *core) {
  // Watchpoint 0: the end-of-stack watchpoint FreeRTOS keeps is the last one.
  esp_cpu_set_watchpoint(0, (const void *)(mutex + OFF_ITEM_SIZE), 4, ESP_CPU_WATCHPOINT_STORE);
  armed[(int)(intptr_t)core] = true;
  vTaskDelete(nullptr);
}

static void checker(void *) {
  for (;;) {
    if (!heap_caps_check_integrity(MALLOC_CAP_INTERNAL, true)) {
      dump("internal heap canary broken");
      for (;;) vTaskDelay(1000);
    }
    if (!mutex_ok()) {
      dump("lwIP mutex fields changed");
      for (;;) vTaskDelay(1000);
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

bool arm(uintptr_t handle_addr) {
  void *h = *(void **)handle_addr;
  if (!h || !esp_ptr_internal(h)) {
    Serial.printf("[watch] no lwIP mutex at %p (got %p)\n", (void *)handle_addr, h);
    return false;
  }
  mutex = (volatile uint8_t *)h;
  if (!mutex_ok()) {
    dump("lwIP mutex does not look like a mutex");
    return false;
  }
  xTaskCreatePinnedToCore(arm_here, "wp0", 2048, (void *)0, 24, nullptr, 0);
  xTaskCreatePinnedToCore(arm_here, "wp1", 2048, (void *)1, 24, nullptr, 1);
  while (!armed[0] || !armed[1]) vTaskDelay(1);
  xTaskCreatePinnedToCore(checker, "memwatch", 3072, nullptr, 2, nullptr, 0);
  Serial.printf("[watch] armed: lwIP mutex %p, watchpoint on %p (uxItemSize) on both cores\n", h,
                (void *)(mutex + OFF_ITEM_SIZE));
  return true;
}

}  // namespace memwatch
