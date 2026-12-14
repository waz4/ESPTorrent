#include "auth.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_random.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

#include <mutex>
#include <vector>

#include "settings.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

namespace auth {

static constexpr int ITERATIONS = 4000;  // about 40 ms on the S3's SHA hardware
static constexpr size_t MAX_SESSIONS = 8, TOKEN = 32;  // hex characters
static constexpr uint32_t KEY_LIFE_MS = 10 * 60 * 1000;

static std::mutex lock;
static Preferences prefs;
static uint8_t salt[16], hash[32];
static std::string made_up;               // the board's own password, shown on its screen
static std::vector<std::string> sessions;  // oldest first
static int fails = 0;
static uint32_t locked_until = 0;

struct Key {
  std::string key;
  uint32_t made;
};
static std::vector<Key> keys;

static std::string random_hex(size_t chars) {
  static const char hex[] = "0123456789abcdef";
  std::string s;
  while (s.size() < chars) {
    const uint32_t r = esp_random();
    for (int i = 0; i < 8 && s.size() < chars; i++) s += hex[(r >> (i * 4)) & 15];
  }
  return s;
}

static void derive(const std::string &pw, const uint8_t *salt_, uint8_t *out) {
  mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const unsigned char *)pw.data(), pw.size(), salt_, sizeof salt,
                                ITERATIONS, 32, out);
}

static bool same(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i];
  return d == 0;
}

static bool same(const std::string &a, const std::string &b) {
  return a.size() == b.size() && same((const uint8_t *)a.data(), (const uint8_t *)b.data(), a.size());
}

static void save_sessions() {
  std::string all;
  for (const auto &s : sessions) all += s;
  prefs.putString("sess", all.c_str());
}

// Under lock.
static void store(const std::string &pw, bool show) {
  esp_fill_random(salt, sizeof salt);
  derive(pw, salt, hash);
  prefs.putBytes("salt", salt, sizeof salt);
  prefs.putBytes("hash", hash, sizeof hash);
  made_up = show ? pw : "";
  prefs.putString("shown", made_up.c_str());
}

static std::string make_up() {
  // Easy to read off the screen and type: no 0/o, 1/l/i.
  static const char set[] = "abcdefghjkmnpqrstuvwxyz23456789";
  std::string p;
  for (int i = 0; i < 10; i++) {
    if (i == 5) p += '-';
    p += set[esp_random() % (sizeof set - 1)];
  }
  return p;
}

void begin() {
  std::lock_guard<std::mutex> g(lock);
  prefs.begin("web", false);
  if (prefs.getBytesLength("hash") == sizeof hash && prefs.getBytesLength("salt") == sizeof salt) {
    prefs.getBytes("salt", salt, sizeof salt);
    prefs.getBytes("hash", hash, sizeof hash);
    made_up = prefs.getString("shown", "").c_str();
  } else {
#ifdef WEB_PASSWORD
    store(WEB_PASSWORD, false);
    Serial.println("[auth] web password from include/secrets.h");
#else
    store(make_up(), true);
    Serial.println("[auth] made up a web password: Settings > Web page on the board shows it");
#endif
  }
  const std::string all = prefs.getString("sess", "").c_str();
  for (size_t i = 0; i + TOKEN <= all.size() && sessions.size() < MAX_SESSIONS; i += TOKEN)
    sessions.push_back(all.substr(i, TOKEN));
}

Result check(const std::string &password, uint32_t *wait_s) {
  std::lock_guard<std::mutex> g(lock);
  const uint32_t now = millis();
  if (locked_until && (int32_t)(locked_until - now) > 0) {
    if (wait_s) *wait_s = (locked_until - now + 999) / 1000;
    return Result::Locked;
  }
  uint8_t h[32];
  derive(password, salt, h);
  if (same(h, hash, sizeof h)) {
    fails = 0;
    locked_until = 0;
    return Result::Ok;
  }
  if (++fails >= 5) {
    const int over = fails - 5 < 5 ? fails - 5 : 5;
    locked_until = (now + (30000u << over)) | 1;  // 30 s, 1 min, ... up to 16 min
    if (wait_s) *wait_s = (30u << over);
    Serial.printf("[auth] %d wrong passwords: locked for %u s\n", fails, 30u << over);
    return Result::Locked;
  }
  return Result::Wrong;
}

std::string new_session() {
  std::lock_guard<std::mutex> g(lock);
  std::string t = random_hex(TOKEN);
  if (sessions.size() >= MAX_SESSIONS) sessions.erase(sessions.begin());
  sessions.push_back(t);
  save_sessions();
  return t;
}

bool session_ok(const std::string &token) {
  if (token.size() != TOKEN) return false;
  std::lock_guard<std::mutex> g(lock);
  bool ok = false;
  for (const auto &s : sessions) ok |= same(s, token);  // every one, in constant time
  return ok;
}

void end_session(const std::string &token) {
  std::lock_guard<std::mutex> g(lock);
  for (size_t i = 0; i < sessions.size(); i++)
    if (same(sessions[i], token)) {
      sessions.erase(sessions.begin() + i);
      save_sessions();
      return;
    }
}

bool set_password(const std::string &password, const std::string &keep) {
  if (password.size() < 6 || password.size() > 64) return false;
  std::lock_guard<std::mutex> g(lock);
  store(password, false);
  sessions.clear();
  if (keep.size() == TOKEN) sessions.push_back(keep);
  save_sessions();
  Serial.println("[auth] password changed on the web page");
  return true;
}

// Lockdown (settings.h) says the board is not to be trusted: while it is on the
// board can't make up a password, show one, or hand out sign-in keys. Only the
// web page, behind the password, changes anything.
bool generate() {
  if (settings::lockdown()) {
    Serial.println("[auth] lockdown: no new password from the board");
    return false;
  }
  std::lock_guard<std::mutex> g(lock);
  store(make_up(), true);
  sessions.clear();
  keys.clear();
  save_sessions();
  fails = 0;
  locked_until = 0;
  Serial.println("[auth] new password from the board; everyone signed out");
  return true;
}

std::string shown() {
  if (settings::lockdown()) return "";
  std::lock_guard<std::mutex> g(lock);
  return made_up;
}

std::string new_key() {
  if (settings::lockdown()) return "";
  std::lock_guard<std::mutex> g(lock);
  const uint32_t now = millis();
  for (size_t i = 0; i < keys.size();)
    if (now - keys[i].made > KEY_LIFE_MS) keys.erase(keys.begin() + i);
    else i++;
  if (keys.size() >= 4) keys.erase(keys.begin());
  keys.push_back({random_hex(TOKEN), now});
  return keys.back().key;
}

bool use_key(const std::string &key) {
  if (key.size() != TOKEN || settings::lockdown()) return false;
  std::lock_guard<std::mutex> g(lock);
  const uint32_t now = millis();
  for (size_t i = 0; i < keys.size(); i++)
    if (same(keys[i].key, key)) {
      const bool fresh = now - keys[i].made <= KEY_LIFE_MS;
      keys.erase(keys.begin() + i);
      return fresh;
    }
  return false;
}

void drop_keys() {
  std::lock_guard<std::mutex> g(lock);
  keys.clear();
}

}  // namespace auth
