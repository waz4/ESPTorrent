#include "net.h"
#include "host.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_random.h>
#include <lwip/sockets.h>

#include <algorithm>
#include <mutex>
#include <vector>

#include "settings.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

namespace net {

static constexpr uint32_t RETRY_FIRST = 10000, RETRY_MAX = 60000;  // ms between fresh tries while down
static constexpr uint32_t TRY_FOR = 20000;     // a network picked on the phone gets this long
static constexpr uint32_t CLOSE_AFTER = 20000;  // the hotspot stays this long after it worked
static constexpr uint32_t SCAN_FRESH = 20000;

static Preferences prefs;
static std::string want_ssid, want_pass;  // the network to join
static char name[33] = "";
static bool was_up = false;
static uint32_t next_try = 0, backoff = RETRY_FIRST;

static volatile bool ev_ip = false, ev_down = false;
static volatile uint8_t down_reason = 0;

static DNSServer dns;
static Setup st = Setup::Off;
static char ap_n[20] = "", ap_p[12] = "";
static std::string tried_ssid, tried_pass;
static uint32_t deadline = 0;

// What the web server's task hands over, and gets back.
static std::mutex mu;
static bool pick_waiting = false, scan_wanted = false, scanning = false;
static std::string pick_ssid, pick_pass, scan_cache;
static uint32_t scan_at = 0;
static bool scan_have = false;

static void on_event(arduino_event_id_t e, arduino_event_info_t info) {
  if (e == ARDUINO_EVENT_WIFI_STA_GOT_IP) ev_ip = true;
  if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    down_reason = info.wifi_sta_disconnected.reason;
    ev_down = true;
  }
}

static void join(const std::string &s, const std::string &p) {
  WiFi.disconnect(false, false);
  WiFi.begin(s.c_str(), p.empty() ? nullptr : p.c_str());
}

static void load() {
  want_ssid = prefs.getString("ssid", "").c_str();
  want_pass = prefs.getString("pass", "").c_str();
#if defined(WIFI_SSID) && defined(WIFI_PASSWORD)
  if (want_ssid.empty()) {
    want_ssid = WIFI_SSID;
    want_pass = WIFI_PASSWORD;
  }
#endif
}

bool connected() { return WiFi.status() == WL_CONNECTED; }
const char *ssid() { return name; }
bool configured() { return !want_ssid.empty(); }
Setup setup() { return st; }
const char *ap_name() { return ap_n; }
const char *ap_pass() { return ap_p; }
const char *tried() { return tried_ssid.c_str(); }

void begin() {
  prefs.begin("net", false);
  load();
  WiFi.persistent(false);  // the network lives in our NVS keys, not the driver's
  WiFi.onEvent(on_event);
  WiFi.setHostname(TORRENT_HOST);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // modem sleep costs throughput
  WiFi.setAutoReconnect(true);
  if (configured()) {
    join(want_ssid, want_pass);
    Serial.printf("[net] joining %s (%s)\n", want_ssid.c_str(),
                  prefs.isKey("ssid") ? "saved on the board" : "secrets.h");
  } else {
    Serial.println("[net] no network set up: Settings > Web page > Wi-Fi");
  }
  next_try = millis() + RETRY_FIRST;
}

void setup_start() {
  // In lockdown the board is not trusted: its setup page changes the Wi-Fi with no password.
  if (st != Setup::Off || settings::lockdown()) return;
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(ap_n, sizeof ap_n, "ESPTorrent-%02X%02X", mac[4], mac[5]);
  static const char ABC[] = "abcdefghjkmnpqrstuvwxyz23456789";  // nothing that reads as another
  for (int i = 0; i < 10; i++) ap_p[i] = ABC[esp_random() % (sizeof ABC - 1)];
  ap_p[10] = 0;
  // A link being retried hops channels, which the phone on the hotspot feels;
  // one that is up stays (the hotspot shares its channel).
  if (!connected()) {
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
  }
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(ap_n, ap_p);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(53, "*", WiFi.softAPIP());
  st = Setup::Waiting;
  {
    std::lock_guard<std::mutex> g(mu);
    tried_ssid.clear();
    scan_wanted = true;
    scan_have = false;
  }
  Serial.printf("[net] hotspot %s up at %s\n", ap_n, WiFi.softAPIP().toString().c_str());
}

void setup_stop() {
  if (st == Setup::Off) return;
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  st = Setup::Off;
  if (!connected() && configured()) {
    join(want_ssid, want_pass);
    backoff = RETRY_FIRST;
    next_try = millis() + backoff;
  }
  Serial.println("[net] hotspot closed");
}

void forget() {
  prefs.remove("ssid");
  prefs.remove("pass");
  load();
  Serial.printf("[net] forgot the saved network; now %s\n", configured() ? want_ssid.c_str() : "none");
}

void drop() {
  Serial.println("[net] dropping the link (test)");
  WiFi.disconnect(false, false);  // the driver does not retry after this; tick() has to
}

static void finish_scan() {
  const int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  struct Net {
    String s;
    int r;
    bool k;
  };
  std::vector<Net> v;
  for (int i = 0; i < n; i++) {
    const String s = WiFi.SSID(i);
    if (!s.length()) continue;  // hidden
    auto same = std::find_if(v.begin(), v.end(), [&](const Net &x) { return x.s == s; });
    const int r = WiFi.RSSI(i);
    if (same != v.end()) same->r = std::max(same->r, r);
    else v.push_back({s, r, WiFi.encryptionType(i) != WIFI_AUTH_OPEN});
  }
  WiFi.scanDelete();
  std::sort(v.begin(), v.end(), [](const Net &a, const Net &b) { return a.r > b.r; });
  std::string o = "[";
  for (const Net &x : v) {
    if (o.size() > 1) o += ',';
    o += "{\"s\":\"";
    for (char c : std::string(x.s.c_str())) {
      if (c == '"' || c == '\\') o += '\\';
      if ((unsigned char)c >= 0x20) o += c;
    }
    char b[32];
    snprintf(b, sizeof b, "\",\"r\":%d,\"k\":%d}", x.r, x.k ? 1 : 0);
    o += b;
  }
  o += ']';
  std::lock_guard<std::mutex> g(mu);
  scan_cache = o;
  scan_have = true;
  scan_at = millis();
  scanning = false;
  Serial.printf("[net] scan: %u networks\n", (unsigned)v.size());
}

static void fail(const char *why) {
  Serial.printf("[net] %s did not work (%s)\n", tried_ssid.c_str(), why);
  st = Setup::Failed;
  WiFi.disconnect(false, false);
  if (configured()) join(want_ssid, want_pass);  // back to the old one
}

void tick() {
  const uint32_t now = millis();

  if (ev_ip) {
    ev_ip = false;
    strlcpy(name, WiFi.SSID().c_str(), sizeof name);
    Serial.printf("[net] connected to %s as %s\n", name, WiFi.localIP().toString().c_str());
    backoff = RETRY_FIRST;
    if (st == Setup::Connecting && tried_ssid == name) {
      prefs.putString("ssid", tried_ssid.c_str());
      prefs.putString("pass", tried_pass.c_str());
      want_ssid = tried_ssid;
      want_pass = tried_pass;
      st = Setup::Done;
      deadline = now + CLOSE_AFTER;
      WiFi.setAutoReconnect(true);
      Serial.printf("[net] saved %s\n", name);
    }
  }
  if (ev_down) {
    ev_down = false;
    if (name[0]) {
      Serial.printf("[net] lost %s (reason %u)\n", name, down_reason);
    } else {
      // A join that did not work: 201 network not seen, 15/204 wrong password, 205 refused.
      static uint8_t last = 0;
      static uint32_t last_at = 0;
      if (down_reason != last || now - last_at > 30000) {
        Serial.printf("[net] could not join (reason %u)\n", down_reason);
        last = down_reason;
        last_at = now;
      }
    }
    name[0] = 0;
    // A wrong password shows as these; a missing network just times out.
    const uint8_t r = down_reason;
    if (st == Setup::Connecting && (r == WIFI_REASON_AUTH_FAIL || r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                                    r == WIFI_REASON_HANDSHAKE_TIMEOUT || r == WIFI_REASON_AUTH_EXPIRE))
      fail("wrong password?");
  }
  const bool up = connected();
  if (up != was_up) {
    was_up = up;
    if (!up) {
      backoff = RETRY_FIRST;
      next_try = now + backoff;
    }
  }

  // Down with the hotspot off: start over now and then, in case the driver gave up.
  if (!up && st == Setup::Off && configured() && (int32_t)(now - next_try) >= 0) {
    Serial.printf("[net] still down, trying %s again\n", want_ssid.c_str());
    join(want_ssid, want_pass);
    backoff = std::min(backoff * 2, RETRY_MAX);
    next_try = now + backoff;
  }

  if (st == Setup::Off) return;
  dns.processNextRequest();

  bool picked = false, scan = false;
  {
    std::lock_guard<std::mutex> g(mu);
    if (pick_waiting && !scanning) {  // not while a scan runs: the join would fail
      pick_waiting = false;
      picked = true;
      tried_ssid = pick_ssid;
      tried_pass = pick_pass;
    }
    if (scan_wanted && !scanning && st != Setup::Connecting) {
      scan_wanted = false;
      scanning = scan = true;
    }
  }
  if (scan && WiFi.scanNetworks(true, false) == WIFI_SCAN_FAILED) {
    std::lock_guard<std::mutex> g(mu);
    scanning = false;
    scan_cache = "[]";
    scan_have = true;
    scan_at = now;
  }
  if (scanning) finish_scan();
  if (picked) {
    Serial.printf("[net] trying %s from the phone\n", tried_ssid.c_str());
    st = Setup::Connecting;
    deadline = now + TRY_FOR;
    WiFi.setAutoReconnect(true);
    name[0] = 0;
    join(tried_ssid, tried_pass);
  }

  switch (st) {
    case Setup::Waiting:
    case Setup::Joined:
      st = WiFi.softAPgetStationNum() > 0 ? Setup::Joined : Setup::Waiting;
      break;
    case Setup::Connecting:
      if ((int32_t)(now - deadline) >= 0) fail("timed out");
      break;
    case Setup::Done:
      if ((int32_t)(now - deadline) >= 0) setup_stop();
      break;
    default: break;
  }
}

// ---- The setup page's side -------------------------------------------------------

bool on_hotspot(int fd) {
  if (st == Setup::Off) return false;
  sockaddr_storage a{};
  socklen_t n = sizeof a;
  if (getsockname(fd, (sockaddr *)&a, &n) != 0) return false;
  uint32_t ip = 0;
  if (a.ss_family == AF_INET) {
    ip = ((sockaddr_in *)&a)->sin_addr.s_addr;
  } else if (a.ss_family == AF_INET6) {
    const uint8_t *b = ((sockaddr_in6 *)&a)->sin6_addr.s6_addr;  // ::ffff:a.b.c.d
    memcpy(&ip, b + 12, 4);
  }
  return ip == (uint32_t)WiFi.softAPIP();
}

bool scan_json(std::string &out) {
  std::lock_guard<std::mutex> g(mu);
  if (scan_have && millis() - scan_at < SCAN_FRESH) {
    out = scan_cache;
    return true;
  }
  scan_wanted = true;
  return false;
}

void pick(const std::string &s, const std::string &p) {
  std::lock_guard<std::mutex> g(mu);
  pick_ssid = s;
  pick_pass = p;
  pick_waiting = true;
}

void status_json(std::string &out) {
  static const char *const W[] = {"off", "waiting", "joined", "connecting", "done", "failed"};
  std::lock_guard<std::mutex> g(mu);
  out = "{\"st\":\"";
  out += W[(int)st];
  out += "\",\"ssid\":\"";
  for (char c : tried_ssid) {
    if (c == '"' || c == '\\') out += '\\';
    if ((unsigned char)c >= 0x20) out += c;
  }
  out += "\"}";
}

}  // namespace net
