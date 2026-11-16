#include "rtc.h"

#include <Arduino.h>
#include <SensorPCF85063.hpp>
#include <Wire.h>
#include <sys/time.h>

namespace rtc {

static constexpr time_t VALID_AFTER = 1735689600;  // 1 Jan 2025 UTC: anything earlier was never set

static SensorPCF85063 chip;
static bool found = false;

// Seconds since 1970 for a UTC date (newlib has no timegm). Howard Hinnant's
// days_from_civil.
static time_t utc_epoch(int y, unsigned m, unsigned d, unsigned hh, unsigned mm, unsigned ss) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const long days = era * 146097L + (long)doe - 719468L;
  return (time_t)days * 86400 + hh * 3600 + mm * 60 + ss;
}

bool valid() { return time(nullptr) >= VALID_AFTER; }

bool local(struct tm &out) {
  if (!valid()) return false;
  const time_t now = time(nullptr);
  localtime_r(&now, &out);
  return true;
}

void print_now(const char *label) {
  struct tm t;
  if (!local(t)) {
    Serial.printf("[clock] %s: unknown\n", label);
    return;
  }
  char b[40];
  strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S %Z", &t);
  Serial.printf("[clock] %s: %s\n", label, b);
}

bool begin() {
  // The bus is already started on Waveshare's pins: SensorLib's Wire.begin()
  // without pins leaves it as it is.
  found = chip.begin(Wire);
  if (!found) {
    Serial.println("[rtc] PCF85063 did not answer");
    return false;
  }
  const RTC_DateTime d = chip.getDateTime();
  const bool kept = chip.isClockIntegrityGuaranteed();  // the oscillator never stopped
  const time_t t = utc_epoch(d.getYear(), d.getMonth(), d.getDay(), d.getHour(), d.getMinute(), d.getSecond());
  if (kept && t >= VALID_AFTER) {
    const timeval tv = {t, 0};
    settimeofday(&tv, nullptr);
    print_now("from the RTC");
  } else {
    Serial.printf("[rtc] holds %04u-%02u-%02u %02u:%02u:%02u, %s: time unknown until NTP or \"T<epoch>\"\n",
                  d.getYear(), d.getMonth(), d.getDay(), d.getHour(), d.getMinute(), d.getSecond(),
                  kept ? "never set" : "it lost power");
  }
  return true;
}

void save() {
  if (!found || !valid()) return;
  const time_t now = time(nullptr);
  struct tm g;
  gmtime_r(&now, &g);
  chip.setDateTime(RTC_DateTime(g));
}

}  // namespace rtc
