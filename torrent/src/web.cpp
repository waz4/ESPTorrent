#include "web.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_http_server.h>
#include <esp_sntp.h>
#include <sys/stat.h>

#include <string>

#include "engine.h"
#include "hal/rtc.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

// ESP-IDF's HTTP server, not Arduino's WebServer: aria2's source folder has its
// own base64.h, which WebServer would include in place of Arduino's. The server
// runs in its own task; the engine's commands are safe to call from it.

namespace web {

static httpd_handle_t server = nullptr;
static volatile bool ntp_synced = false;
static constexpr size_t MAX_TORRENT = 4 * 1024 * 1024;

static const char PAGE[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESPTorrent</title>
<style>
body{margin:0;background:#000;color:#F2F4F7;font:16px/1.45 -apple-system,system-ui,sans-serif;padding:24px 20px}
h1{font-size:24px;margin:0 0 4px}p{color:#8B93A1;margin:0 0 20px}
form{background:#121417;border-radius:18px;padding:16px;margin-bottom:14px}
label{display:block;font-weight:600;margin-bottom:10px}
textarea{width:100%;box-sizing:border-box;min-height:96px;border-radius:12px;border:2px solid #2A2F37;background:#000;color:#F2F4F7;padding:10px;font:14px ui-monospace,monospace}
input[type=file]{color:#8B93A1;max-width:100%}
button{margin-top:12px;width:100%;height:50px;border:0;border-radius:16px;background:#46B4FF;color:#000;font:600 16px system-ui}
#msg{display:none;background:rgba(70,180,255,.14);color:#46B4FF;border-radius:14px;padding:12px 14px;margin-bottom:16px}
#msg.err{background:rgba(255,143,69,.14);color:#FF8F45}
</style></head><body>
<h1>Add a torrent</h1><p>It opens on the board's screen, where you choose the files.</p>
<div id="msg"></div>
<form id="fm"><label for="m">Magnet link</label>
<textarea id="m" placeholder="magnet:?xt=urn:btih:..." required></textarea>
<button>Add magnet link</button></form>
<form id="ff"><label for="f">.torrent file</label>
<input id="f" type="file" accept=".torrent,application/x-bittorrent" required>
<button>Upload</button></form>
<script>
const msg=(t,e)=>{const m=document.getElementById('msg');m.textContent=t;m.className=e?'err':'';m.style.display='block';scrollTo(0,0)};
async function send(url,body){try{const r=await fetch(url,{method:'POST',body});const t=await r.text();msg(t,!r.ok);return r.ok}catch(e){msg('The board did not answer.',true)}}
document.getElementById('fm').onsubmit=async e=>{e.preventDefault();const m=document.getElementById('m');if(await send('/magnet',m.value.trim()))m.value=''};
document.getElementById('ff').onsubmit=async e=>{e.preventDefault();const f=document.getElementById('f').files[0];if(!f)return;
 if(await send('/upload?name='+encodeURIComponent(f.name),f))document.getElementById('f').value=''};
</script>
</body></html>)HTML";

static esp_err_t reply(httpd_req_t *r, const char *status, const char *text) {
  httpd_resp_set_status(r, status);
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  return httpd_resp_sendstr(r, text);
}

static esp_err_t on_page(httpd_req_t *r) {
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  return httpd_resp_send(r, PAGE, HTTPD_RESP_USE_STRLEN);
}

static bool read_body(httpd_req_t *r, std::string &out, size_t max) {
  if (r->content_len > max) return false;
  out.resize(r->content_len);
  size_t got = 0;
  while (got < r->content_len) {
    const int n = httpd_req_recv(r, &out[got], r->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (n <= 0) return false;
    got += n;
  }
  return true;
}

static esp_err_t on_magnet(httpd_req_t *r) {
  std::string m;
  if (!read_body(r, m, 8192)) return reply(r, "400 Bad Request", "That link is too long.");
  while (!m.empty() && isspace((unsigned char)m.back())) m.pop_back();
  if (m.rfind("magnet:?", 0) != 0) return reply(r, "400 Bad Request", "That is not a magnet link.");
  if (!engine::sd_ok()) return reply(r, "503 Service Unavailable", "The board has no SD card.");
  engine::add_magnet(m, true, true);
  return reply(r, "200 OK", "Added. Choose the files on the board.");
}

static std::string safe_name(const char *n) {
  std::string out;
  for (const char *c = n; *c; c++) {
    if (*c == '/' || *c == '\\') {
      out.clear();
      continue;
    }
    out += (isalnum((unsigned char)*c) || strchr(" ._-()[]", *c)) ? *c : '_';
  }
  if (out.empty() || out[0] == '.') out = "upload" + out;
  if (out.size() < 8 || out.compare(out.size() - 8, 8, ".torrent")) out += ".torrent";
  return out;
}

static void url_decode(char *s) {
  char *o = s;
  for (; *s; s++) {
    if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
      char h[3] = {s[1], s[2], 0};
      *o++ = (char)strtol(h, nullptr, 16);
      s += 2;
    } else {
      *o++ = *s == '+' ? ' ' : *s;
    }
  }
  *o = 0;
}

static esp_err_t on_upload(httpd_req_t *r) {
  if (!engine::sd_ok()) return reply(r, "503 Service Unavailable", "The board has no SD card.");
  char q[300] = "", name[256] = "upload.torrent";
  if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK) {
    if (httpd_query_key_value(q, "name", name, sizeof name) == ESP_OK) url_decode(name);
  }
  std::string body;
  if (!read_body(r, body, MAX_TORRENT) || body.empty() || body[0] != 'd')  // a .torrent is a bencoded dictionary
    return reply(r, "400 Bad Request", "That is not a .torrent file.");
  const std::string path = std::string(engine::torrent_dir()) + "/" + safe_name(name);
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return reply(r, "500 Internal Server Error", "Could not save it on the card.");
  const bool ok = fwrite(body.data(), 1, body.size(), f) == body.size();
  fclose(f);
  if (!ok) return reply(r, "500 Internal Server Error", "Could not save it on the card.");
  engine::add_torrent(path, true);
  return reply(r, "200 OK", "Added. Choose the files on the board.");
}

static void start_server() {
  if (server) return;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.stack_size = 8192;
  cfg.lru_purge_enable = true;
  if (httpd_start(&server, &cfg) != ESP_OK) {
    server = nullptr;
    return;
  }
  static const httpd_uri_t uris[] = {
      {"/", HTTP_GET, on_page, nullptr},
      {"/magnet", HTTP_POST, on_magnet, nullptr},
      {"/upload", HTTP_POST, on_upload, nullptr},
  };
  for (const auto &u : uris) httpd_register_uri_handler(server, &u);
  MDNS.begin("esptorrent");
  MDNS.addService("http", "tcp", 80);
  Serial.printf("[web] http://%s/ and http://esptorrent.local/\n", WiFi.localIP().toString().c_str());
}

void begin() {
  sntp_set_time_sync_notification_cb([](timeval *) { ntp_synced = true; });
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // modem sleep costs throughput
  WiFi.setHostname("esptorrent");
  WiFi.setAutoReconnect(true);
#if defined(WIFI_SSID) && defined(WIFI_PASSWORD)
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("[web] joining %s\n", WIFI_SSID);
#else
  WiFi.begin();
  Serial.println("[web] no include/secrets.h: trying the network the Wi-Fi driver saved");
#endif
  configTzTime(getenv("TZ") ? getenv("TZ") : "WET0WEST,M3.5.0/1,M10.5.0", "pool.ntp.org", "time.google.com");
}

void tick() {
  if (WiFi.status() == WL_CONNECTED && !server) start_server();
  if (ntp_synced) {
    ntp_synced = false;
    rtc::save();
    rtc::print_now("NTP");
  }
}

bool connected() { return WiFi.status() == WL_CONNECTED; }

const char *ssid() {
  static String s;
  s = connected() ? WiFi.SSID() : String();
  return s.c_str();
}

void url(char *buf, size_t n) {
  if (connected())
    snprintf(buf, n, "http://%s/", WiFi.localIP().toString().c_str());
  else if (n)
    buf[0] = 0;
}

}  // namespace web
