#include "tailnet.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/ip4.h>
#include <lwip/netif.h>
#include <lwip/pbuf.h>
#include <lwip/prot/ip.h>
#include <lwip/sockets.h>
#include <lwip/tcpip.h>

#include <atomic>
#include <mutex>

#include "host.h"
#include "microlink.h"
#include "net.h"

namespace tailnet {

// ---- The guard: what may cross the tunnel -------------------------------------------
// Only the owner's side of things: the web page and ping, between the board's
// tailnet address and other tailnet addresses. See tailnet.h.

static constexpr uint16_t PORTS[] = {80};  // the web page (esp_http_server)

static std::atomic<uint32_t> dropped_in{0}, dropped_out{0}, bound{0}, refused{0};
static netif_input_fn real_input = nullptr;
static netif_output_fn real_output = nullptr;

static bool tailnet_addr(uint32_t a_net) { return (ntohl(a_net) & 0xFFC00000u) == 0x64400000u; }  // 100.64.0.0/10

static bool allowed(struct pbuf *p, const struct netif *n, bool in) {
  uint8_t h[64];
  const uint16_t got = pbuf_copy_partial(p, h, sizeof h, 0);
  if (got < 20 || (h[0] >> 4) != 4) return false;  // IPv4 only
  const unsigned ihl = (h[0] & 15) * 4;
  if (ihl < 20 || got < ihl) return false;
  uint32_t src, dst;
  memcpy(&src, h + 12, 4);
  memcpy(&dst, h + 16, 4);
  const uint32_t me = ip4_addr_get_u32(netif_ip4_addr(n));
  if (in ? (dst != me || !tailnet_addr(src)) : (src != me || !tailnet_addr(dst))) return false;
  const uint8_t proto = h[9];
  if (proto == IP_PROTO_ICMP) return true;
  const bool later_fragment = ((h[6] & 0x1f) << 8 | h[7]) != 0;
  if (proto != IP_PROTO_TCP || later_fragment || got < ihl + 4) return false;
  const uint16_t port = (uint16_t)(h[ihl + (in ? 2 : 0)] << 8 | h[ihl + (in ? 3 : 1)]);
  for (uint16_t p : PORTS)
    if (port == p) return true;
  return false;
}

static err_t guard_input(struct pbuf *p, struct netif *n) {
  if (allowed(p, n, true)) return real_input(p, n);
  dropped_in++;
  pbuf_free(p);
  return ERR_OK;
}

static err_t guard_output(struct netif *n, struct pbuf *p, const ip4_addr_t *to) {
  if (allowed(p, n, false)) return real_output(n, p, to);
  dropped_out++;
  return ERR_RTE;
}

static bool is_tunnel(const struct netif *n) { return n->name[0] == 'w' && n->name[1] == 'g'; }

// With the TCP/IP core locked (or on its thread).
static void guard(struct netif *n) {
  if (n->output != guard_output) {
    real_output = n->output;
    n->output = guard_output;
  }
  if (n->input != guard_input) {
    real_input = n->input;
    n->input = guard_input;
  }
}

// lwIP calls this on its own thread as the tunnel's interface comes up, before
// it can carry a packet; tick() checks again.
static void on_netif(struct netif *n, netif_nsc_reason_t, const netif_ext_callback_args_t *) {
  if (is_tunnel(n)) guard(n);
}

static esp_netif_t *wifi() { return esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"); }

static void check_routes() {
  bool fixed = false;
  LOCK_TCPIP_CORE();
  for (struct netif *n = netif_list; n; n = n->next) {
    if (!is_tunnel(n)) continue;
    guard(n);
    if (netif_default == n) {  // never: MicroLink does not set it. If it ever did, Wi-Fi takes it back.
      esp_netif_t *w = wifi();
      netif_set_default(w ? (struct netif *)esp_netif_get_netif_impl(w) : nullptr);
      fixed = true;
    }
  }
  UNLOCK_TCPIP_CORE();
  if (fixed) Serial.println("[tailnet] the tunnel was the default route; Wi-Fi is again");
}

}  // namespace tailnet

// Every socket aria2's task opens is bound to Wi-Fi, or not opened at all
// (-Wl,--wrap=lwip_socket in platformio.ini; socket() is lwip_socket()).
extern "C" int __real_lwip_socket(int domain, int type, int protocol);
extern "C" int __wrap_lwip_socket(int domain, int type, int protocol) {
  const int fd = __real_lwip_socket(domain, type, protocol);
  const char *task = pcTaskGetName(nullptr);
  if (fd < 0 || !task || strcmp(task, "aria2") != 0) return fd;
  struct ifreq ifr = {};
  esp_netif_t *w = tailnet::wifi();
  if (w && esp_netif_get_netif_impl_name(w, ifr.ifr_name) == ESP_OK &&
      lwip_setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, &ifr, sizeof ifr) == 0) {
    tailnet::bound++;
    return fd;
  }
  lwip_close(fd);
  tailnet::refused++;
  errno = ENETDOWN;
  return -1;
}

// ---- MicroLink's task stacks in PSRAM -------------------------------------------------
// MicroLink makes four tasks with 42 KB of stack, all in internal RAM, which aria2
// needs for its downloads. Three of them get their stacks in PSRAM instead
// (-Wl,--wrap=xTaskCreatePinnedToCore, matched by name; MicroLink itself is not
// changed). ml_coord stays in internal RAM: it writes NVS (the node's keys, OTA).
//
// A task whose stack is in PSRAM must not touch flash: the cache is off while flash
// is read, written or erased, and with it the stack. MicroLink's tasks do: ml_wg_mgr
// writes the peer cache to NVS (ml_peer_nvs.c), and WireGuard keeps its handshake
// timestamp floor in NVS (wireguard-platform-esp32.c), from whichever task starts a
// handshake. So every flash operation (esp_flash_read/write/erase_region and the
// encrypted ones, which NVS, partitions and OTA all go through) made on a PSRAM stack
// is run on a borrowed internal stack instead (-Wl,--wrap=esp_flash_*). Anything
// that got past this would stop at ESP-IDF's assert
// (esp_task_stack_is_sane_cache_disabled), not corrupt anything.
//
// The stacks come from xTaskCreatePinnedToCoreWithCaps, so they must go with
// vTaskDeleteWithCaps; MicroLink's tasks end themselves with vTaskDelete(NULL)
// (ml_task_exit), which -Wl,--wrap=vTaskDelete turns into that.

#include <esp_expression_with_stack.h>
#include <esp_memory_utils.h>
#include <freertos/idf_additions.h>
#include <freertos/semphr.h>
#include <esp_flash.h>

namespace tailnet {

struct MlTask {
  const char *name;
  bool psram;
  TaskHandle_t h;     // while it runs
  uint32_t size;      // bytes
  uint32_t low;       // the least stack it had free, in bytes; 0 = not seen yet
  bool in_psram;      // where its stack really is (a PSRAM allocation can fail)
};
static MlTask ml_tasks[] = {
    {"ml_net_io", true}, {"ml_derp_tx", true}, {"ml_coord", false}, {"ml_wg_mgr", true}};
static portMUX_TYPE ml_tasks_mux = portMUX_INITIALIZER_UNLOCKED;
// Tasks handed to vTaskDeleteWithCaps, which calls vTaskDelete on them itself (from
// a helper task, for one that ends itself): that call goes straight through.
static TaskHandle_t deleting[4];

static MlTask *ml_task(const char *name) {
  if (!name || strncmp(name, "ml_", 3) != 0) return nullptr;
  for (MlTask &t : ml_tasks)
    if (strcmp(name, t.name) == 0) return &t;
  return nullptr;
}

}  // namespace tailnet

extern "C" BaseType_t __real_xTaskCreatePinnedToCore(TaskFunction_t, const char *const, const uint32_t, void *const,
                                                     UBaseType_t, TaskHandle_t *const, const BaseType_t);
extern "C" BaseType_t __wrap_xTaskCreatePinnedToCore(TaskFunction_t fn, const char *const name, const uint32_t size,
                                                     void *const arg, UBaseType_t prio, TaskHandle_t *const out,
                                                     const BaseType_t core) {
  tailnet::MlTask *t = tailnet::ml_task(name);
  if (!t) return __real_xTaskCreatePinnedToCore(fn, name, size, arg, prio, out, core);
  TaskHandle_t h = nullptr;
  bool psram = t->psram && xTaskCreatePinnedToCoreWithCaps(fn, name, size, arg, prio, &h, core,
                                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
  if (!psram) {
    if (t->psram) Serial.printf("[tailnet] no PSRAM for %s's stack; it goes in internal RAM\n", name);
    if (__real_xTaskCreatePinnedToCore(fn, name, size, arg, prio, &h, core) != pdPASS) return pdFAIL;
  }
  // The task may already be running (and even gone): that is fine, only the report
  // reads these, and the delete wrapper goes by the task's name and stack, not by them.
  portENTER_CRITICAL(&tailnet::ml_tasks_mux);
  t->h = h;
  t->size = size;
  t->in_psram = psram;
  portEXIT_CRITICAL(&tailnet::ml_tasks_mux);
  if (out) *out = h;
  return pdPASS;
}

extern "C" void __real_vTaskDelete(TaskHandle_t);
extern "C" void __wrap_vTaskDelete(TaskHandle_t task) {
  TaskHandle_t target = task ? task : xTaskGetCurrentTaskHandle();
  tailnet::MlTask *t = tailnet::ml_task(pcTaskGetName(target));
  if (!t) return __real_vTaskDelete(task);
  bool inner = false;
  portENTER_CRITICAL(&tailnet::ml_tasks_mux);
  for (TaskHandle_t &d : tailnet::deleting)
    if (d == target) {
      d = nullptr;
      inner = true;
    }
  portEXIT_CRITICAL(&tailnet::ml_tasks_mux);
  if (inner) return __real_vTaskDelete(task);
  const uint32_t free_now = uxTaskGetStackHighWaterMark(target);
  // Only a task created WithCaps above: its stack is in PSRAM. One that fell back to
  // internal RAM was made by xTaskCreatePinnedToCore, and goes the usual way.
  const bool caps = esp_ptr_external_ram(pxTaskGetStackStart(target));
  portENTER_CRITICAL(&tailnet::ml_tasks_mux);
  if (t->h == target) t->h = nullptr;
  if (!t->low || free_now < t->low) t->low = free_now;
  portEXIT_CRITICAL(&tailnet::ml_tasks_mux);
  if (!caps) return __real_vTaskDelete(task);
  // A WithCaps task that ends itself is deleted by a short-lived helper task
  // (configMINIMAL_STACK_SIZE, internal RAM), and ESP-IDF aborts if it cannot make
  // one. Wait for the room, a while; past that, end the usual way and leave the
  // stack behind rather than restart the board.
  if (target == xTaskGetCurrentTaskHandle()) {
    for (int i = 0; heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < 4096; i++) {
      if (i == 50) {
        Serial.printf("[tailnet] no internal RAM to end %s cleanly; %u bytes of PSRAM are lost\n", t->name,
                      (unsigned)t->size);
        return __real_vTaskDelete(task);
      }
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
  bool noted = false;
  portENTER_CRITICAL(&tailnet::ml_tasks_mux);
  for (TaskHandle_t &d : tailnet::deleting)
    if (!noted && !d) {
      d = target;
      noted = true;
    }
  portEXIT_CRITICAL(&tailnet::ml_tasks_mux);
  if (!noted) {  // never: there are only three of them
    Serial.printf("[tailnet] cannot end %s cleanly; %u bytes of PSRAM are lost\n", t->name, (unsigned)t->size);
    return __real_vTaskDelete(task);
  }
  vTaskDeleteWithCaps(task);
}

// Flash from a task whose stack is in PSRAM: on a borrowed internal stack, made for
// the call. Without the room for one, the call fails with ESP_ERR_NO_MEM (NVS then
// fails the write; MicroLink's peer cache and WireGuard's timestamp floor are written
// again next time).
namespace tailnet {
static constexpr size_t FLASH_STACK = 4096;
static SemaphoreHandle_t flash_mu, flash_stack_mu;  // ours; the one esp_execute_shared_stack_function takes
static esp_err_t (*flash_job)(void *);
static void *flash_arg;
static esp_err_t flash_result;
static void flash_run() { flash_result = flash_job(flash_arg); }

static inline bool stack_in_psram() { return esp_ptr_external_ram(__builtin_frame_address(0)); }

static esp_err_t on_internal_stack(esp_err_t (*job)(void *), void *arg) {
  if (!flash_mu) return ESP_ERR_INVALID_STATE;  // begin() makes them, before MicroLink starts
  xSemaphoreTake(flash_mu, portMAX_DELAY);
  void *stack = heap_caps_malloc(FLASH_STACK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  esp_err_t r = ESP_ERR_NO_MEM;
  if (stack) {
    flash_job = job;
    flash_arg = arg;
    esp_execute_shared_stack_function(flash_stack_mu, stack, FLASH_STACK, flash_run);
    r = flash_result;
    free(stack);
  }
  xSemaphoreGive(flash_mu);
  return r;
}

struct FlashCall {
  esp_flash_t *chip;
  void *buf;
  uint32_t addr, len;
};
}  // namespace tailnet

// Each: straight through on an internal stack; otherwise the same call, moved.
#define TAILNET_FLASH_WRAP(name, params, call_args, job_args)                                  \
  extern "C" esp_err_t __real_##name params;                                                   \
  extern "C" esp_err_t __wrap_##name params {                                                  \
    if (!tailnet::stack_in_psram()) return __real_##name call_args;                            \
    tailnet::FlashCall c = job_args;                                                           \
    return tailnet::on_internal_stack(                                                         \
        [](void *p) {                                                                          \
          tailnet::FlashCall *c = (tailnet::FlashCall *)p;                                     \
          (void)c;                                                                             \
          return TAILNET_FLASH_CALL_##name;                                                    \
        },                                                                                     \
        &c);                                                                                   \
  }

#define TAILNET_FLASH_CALL_esp_flash_read __real_esp_flash_read(c->chip, c->buf, c->addr, c->len)
TAILNET_FLASH_WRAP(esp_flash_read, (esp_flash_t * chip, void *buf, uint32_t addr, uint32_t len),
                   (chip, buf, addr, len), (tailnet::FlashCall{chip, buf, addr, len}))
#define TAILNET_FLASH_CALL_esp_flash_write __real_esp_flash_write(c->chip, c->buf, c->addr, c->len)
TAILNET_FLASH_WRAP(esp_flash_write, (esp_flash_t * chip, const void *buf, uint32_t addr, uint32_t len),
                   (chip, buf, addr, len), (tailnet::FlashCall{chip, (void *)buf, addr, len}))
#define TAILNET_FLASH_CALL_esp_flash_erase_region __real_esp_flash_erase_region(c->chip, c->addr, c->len)
TAILNET_FLASH_WRAP(esp_flash_erase_region, (esp_flash_t * chip, uint32_t addr, uint32_t len), (chip, addr, len),
                   (tailnet::FlashCall{chip, nullptr, addr, len}))
#define TAILNET_FLASH_CALL_esp_flash_erase_chip __real_esp_flash_erase_chip(c->chip)
TAILNET_FLASH_WRAP(esp_flash_erase_chip, (esp_flash_t * chip), (chip), (tailnet::FlashCall{chip, nullptr, 0, 0}))
#define TAILNET_FLASH_CALL_esp_flash_write_encrypted \
  __real_esp_flash_write_encrypted(c->chip, c->addr, c->buf, c->len)
TAILNET_FLASH_WRAP(esp_flash_write_encrypted, (esp_flash_t * chip, uint32_t addr, const void *buf, uint32_t len),
                   (chip, addr, buf, len), (tailnet::FlashCall{chip, (void *)buf, addr, len}))
#define TAILNET_FLASH_CALL_esp_flash_read_encrypted \
  __real_esp_flash_read_encrypted(c->chip, c->addr, c->buf, c->len)
TAILNET_FLASH_WRAP(esp_flash_read_encrypted, (esp_flash_t * chip, uint32_t addr, void *buf, uint32_t len),
                   (chip, addr, buf, len), (tailnet::FlashCall{chip, buf, addr, len}))

namespace tailnet {

// ---- The client ------------------------------------------------------------------------

static Preferences prefs;
static std::mutex mu;  // the settings below, shared with the web server's task
static bool want_on = false;
static std::string want_key, want_name;
static bool restart = false, forget = false;
static bool parked = false;  // stopped after the key was refused: no retries until a new key
static char login[MICROLINK_AUTH_URL_MAX] = "";

// The loop task's own.
static microlink_t *ml = nullptr;
static std::string run_key, run_name;  // MicroLink keeps the pointers while it runs
static std::atomic<bool> busy{false};  // a stop (or rebind) is running in its own task
static std::atomic<State> st{State::Off};
static std::atomic<int> peers{0};
static char ip_[16] = "";
static char name_[48] = "";
static bool was_wifi = false;
static netif_ext_callback_t ext_cb;

static bool valid_name(const std::string &s) {
  if (s.empty() || s.size() > 40 || s.front() == '-' || s.back() == '-') return false;
  for (char c : s)
    if (!isalnum((unsigned char)c) && c != '-') return false;
  return true;
}

void begin() {
  flash_mu = xSemaphoreCreateMutex();
  flash_stack_mu = xSemaphoreCreateMutex();
  prefs.begin("tailnet", false);
  want_on = prefs.getBool("on", false);
  want_key = prefs.getString("key", "").c_str();
  want_name = prefs.getString("name", TORRENT_HOST).c_str();
  if (!valid_name(want_name)) want_name = TORRENT_HOST;
  strlcpy(name_, want_name.c_str(), sizeof name_);
  st = want_on ? State::Waiting : State::Off;
  LOCK_TCPIP_CORE();
  netif_add_ext_callback(&ext_cb, on_netif);
  UNLOCK_TCPIP_CORE();
}

static void stop_task(void *arg) {
  microlink_t *h = (microlink_t *)arg;
  while (microlink_stop(h) == ESP_ERR_TIMEOUT) vTaskDelay(pdMS_TO_TICKS(1000));
  microlink_destroy(h);
  Serial.println("[tailnet] stopped");
  busy = false;
  vTaskDelete(nullptr);
}

static void rebind_task(void *arg) {
  microlink_rebind((microlink_t *)arg);
  busy = false;
  vTaskDelete(nullptr);
}

static void start() {
  {
    std::lock_guard<std::mutex> g(mu);
    run_key = want_key;
    run_name = want_name;
  }
  strlcpy(name_, run_name.c_str(), sizeof name_);
  microlink_config_t c = {};
  c.auth_key = run_key.c_str();  // "": an interactive login (a link on the web page)
  c.device_name = run_name.c_str();
  ml = microlink_init(&c);
  if (!ml || microlink_start(ml) != ESP_OK) {
    if (ml) microlink_destroy(ml);
    ml = nullptr;
    st = State::Error;
    Serial.println("[tailnet] could not start");
    return;
  }
  st = State::Connecting;
  Serial.printf("[tailnet] starting as %s (%s)\n", name_, run_key.empty() ? "login link" : "auth key");
}

static State from(microlink_state_t s) {
  switch (s) {
    case ML_STATE_CONNECTED: return State::Connected;
    case ML_STATE_NEEDS_LOGIN: return State::Login;
    case ML_STATE_AUTH_FAILED: return State::KeyRejected;
    case ML_STATE_ERROR: return State::Error;
    default: return State::Connecting;
  }
}

static const char *state_name(State s) {
  switch (s) {
    case State::Off: return "off";
    case State::Waiting: return "waiting";
    case State::Connecting: return "connecting";
    case State::Login: return "login";
    case State::Connected: return "connected";
    case State::KeyRejected: return "key_rejected";
    case State::Error: return "error";
  }
  return "";
}

void tick() {
  const bool wifi_up = net::connected();
  const bool wifi_back = wifi_up && !was_wifi;
  was_wifi = wifi_up;
  if (busy) return;

  bool on, again, drop;
  {
    std::lock_guard<std::mutex> g(mu);
    on = want_on;
    again = restart;
    drop = forget;
    restart = false;
  }
  if (again || drop || !on) parked = false;
  const bool refused_key = ml && st == State::KeyRejected;  // seen by the last poll
  if (ml && (!on || again || drop || refused_key)) {
    busy = true;
    microlink_t *h = ml;
    ml = nullptr;
    ip_[0] = 0;
    peers = 0;
    // A refused key stays refused: MicroLink would try it again every ~20 s, a TLS
    // handshake each time. Stop, and say so, until a new key or a restart.
    parked = refused_key && on && !again && !drop;
    st = parked ? State::KeyRejected : on ? State::Waiting : State::Off;
    if (xTaskCreate(stop_task, "tailnet_stop", 4096, h, 3, nullptr) != pdPASS) {
      microlink_stop(h);
      microlink_destroy(h);
      busy = false;
    }
    return;
  }
  if (!ml && drop) {
    microlink_factory_reset();  // new keys next time: a new node
    std::lock_guard<std::mutex> g(mu);
    forget = false;
    Serial.println("[tailnet] forgot the node's identity");
  }
  if (!ml && parked) return;
  if (!ml) {
    st = !on ? State::Off : st == State::Error ? State::Error : State::Waiting;
    if (on && wifi_up && st != State::Error) start();
    if (!ml) return;
  }

  static uint32_t polled = 0;
  if (millis() - polled < 250) return;
  polled = millis();
  if (wifi_back) {  // the network came back, maybe another one: MicroLink moves its sockets over
    busy = true;
    if (xTaskCreate(rebind_task, "tailnet_rebind", 4096, ml, 3, nullptr) != pdPASS) busy = false;
    return;
  }
  const State before = st;
  const State now = from(microlink_get_state(ml));
  st = now;
  if (now == State::Connected) {
    const uint32_t a = microlink_get_vpn_ip(ml);
    snprintf(ip_, sizeof ip_, "%u.%u.%u.%u", (unsigned)(a >> 24), (unsigned)(a >> 16 & 255), (unsigned)(a >> 8 & 255),
             (unsigned)(a & 255));
    peers = microlink_get_peer_count(ml);
  } else {
    ip_[0] = 0;
  }
  char url[MICROLINK_AUTH_URL_MAX] = "";
  if (now == State::Login) microlink_get_auth_url(ml, url, sizeof url);
  {
    std::lock_guard<std::mutex> g(mu);
    strlcpy(login, url, sizeof login);
  }
  check_routes();
  if (now != before) {
    if (now == State::Connected) Serial.printf("[tailnet] connected: http://%s/ (%s)\n", ip_, name_);
    else if (now == State::Login) Serial.println("[tailnet] waiting for a login: the link is on the web page");
    else if (now == State::KeyRejected) Serial.println("[tailnet] the auth key was refused");
    else Serial.printf("[tailnet] %s\n", state_name(now));
  }
}

State state() { return st; }
bool enabled() {
  std::lock_guard<std::mutex> g(mu);
  return want_on;
}
const char *ip() { return ip_; }
const char *name() { return name_; }

void status_json(std::string &o) {
  bool on, key;
  std::string nm, url;
  {
    std::lock_guard<std::mutex> g(mu);
    on = want_on;
    key = !want_key.empty();
    nm = want_name;
    url = login;
  }
  char b[256];
  snprintf(b, sizeof b,
           "{\"on\":%s,\"state\":\"%s\",\"ip\":\"%s\",\"name\":\"%s\",\"key\":%s,\"peers\":%d,"
           "\"dropped_in\":%lu,\"dropped_out\":%lu,\"bound\":%lu,\"refused\":%lu,\"login\":\"",
           on ? "true" : "false", state_name(st), ip_, nm.c_str(), key ? "true" : "false", (int)peers,
           (unsigned long)dropped_in, (unsigned long)dropped_out, (unsigned long)bound, (unsigned long)refused);
  o = b;
  for (char c : url)  // a URL from the control server: no quotes or backslashes in it, but be sure
    if (c != '"' && c != '\\' && (unsigned char)c >= 0x20) o += c;
  o += "\"}";
}

void configure(int on, const std::string *key, const std::string *name, bool drop) {
  std::lock_guard<std::mutex> g(mu);
  if (on >= 0 && (on != 0) != want_on) {
    want_on = on != 0;
    prefs.putBool("on", want_on);
    st = want_on ? State::Waiting : State::Off;
    if (!want_on) login[0] = 0;
  }
  if (key && *key != want_key) {
    want_key = *key;
    if (want_key.empty()) prefs.remove("key");
    else prefs.putString("key", want_key.c_str());
    if (!want_key.empty()) forget = true;  // a new key: join with it, as a new node
    restart = true;
  }
  if (name && valid_name(*name) && *name != want_name) {
    want_name = *name;
    prefs.putString("name", want_name.c_str());
    restart = true;
  }
  if (drop) forget = true;
  if (restart || forget) {
    st = want_on ? State::Waiting : State::Off;
    login[0] = 0;  // the old link is no good for the new node
  }
}

// ---- Checking the routing rule, over USB ("N", "N<tailnet ip>") ----------------------

void dump(const char *probe) {
  static const char *const SAMPLES[] = {"1.1.1.1", "100.100.100.100", "100.64.0.7", "192.168.1.1"};
  char line[160];
  std::string out;
  LOCK_TCPIP_CORE();
  for (struct netif *n = netif_list; n; n = n->next) {
    char addr[16], mask[16], gw[16];
    strlcpy(addr, ip4addr_ntoa(netif_ip4_addr(n)), sizeof addr);
    strlcpy(mask, ip4addr_ntoa(netif_ip4_netmask(n)), sizeof mask);
    strlcpy(gw, ip4addr_ntoa(netif_ip4_gw(n)), sizeof gw);
    snprintf(line, sizeof line, "[tailnet] netif %c%c%u %s/%s gw %s%s%s%s\n", n->name[0], n->name[1], n->num, addr, mask, gw,
             netif_is_up(n) ? " up" : " down", n == netif_default ? " DEFAULT" : "",
             is_tunnel(n) ? (n->output == guard_output && n->input == guard_input ? " guarded" : " NOT GUARDED") : "");
    out += line;
  }
  for (const char *a : SAMPLES) {
    ip4_addr_t d;
    ip4addr_aton(a, &d);
    const struct netif *n = ip4_route(&d);
    snprintf(line, sizeof line, "[tailnet] route to %-15s -> %c%c\n", a, n ? n->name[0] : '-', n ? n->name[1] : '-');
    out += line;
  }
  UNLOCK_TCPIP_CORE();
  Serial.print(out.c_str());
  Serial.printf("[tailnet] %s %s; aria2 sockets bound to Wi-Fi %lu, refused %lu; tunnel dropped in %lu, out %lu\n",
                state_name(st), ip_, (unsigned long)bound, (unsigned long)refused, (unsigned long)dropped_in,
                (unsigned long)dropped_out);
  // MicroLink's task stacks: the least each had free, live and over the runs so far.
  out.clear();
  portENTER_CRITICAL(&ml_tasks_mux);
  MlTask copy[sizeof ml_tasks / sizeof ml_tasks[0]];
  memcpy(copy, ml_tasks, sizeof copy);
  portEXIT_CRITICAL(&ml_tasks_mux);
  for (MlTask &t : copy) {
    if (!t.size) continue;
    // A live one may end while this reads it; the report is a hint, read while connected.
    uint32_t low = t.low;
    if (t.h) {
      const uint32_t now = uxTaskGetStackHighWaterMark(t.h);
      if (!low || now < low) low = now;
    }
    snprintf(line, sizeof line, "[tailnet] %-10s stack %5u in %s, least free %5u%s\n", t.name, (unsigned)t.size,
             t.in_psram ? "PSRAM   " : "internal", (unsigned)low, t.h ? "" : " (stopped)");
    out += line;
  }
  Serial.print(out.c_str());
  if (!probe || !*probe) return;
  // A connection to <probe>:6881 from a socket of this task, not bound to anything: the
  // route picks the tunnel for a tailnet address, and the guard must refuse it.
  const uint32_t before = dropped_out;
  const int fd = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in to = {};
  to.sin_family = AF_INET;
  to.sin_port = htons(6881);
  inet_aton(probe, &to.sin_addr);
  timeval tv = {3, 0};
  lwip_setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  const int r = lwip_connect(fd, (sockaddr *)&to, sizeof to);
  const int e = errno;
  lwip_close(fd);
  Serial.printf("[tailnet] probe %s:6881 over the tunnel: connect %s (errno %d), guard dropped %lu packet(s)\n", probe,
                r == 0 ? "SUCCEEDED" : "failed", r == 0 ? 0 : e, (unsigned long)(dropped_out - before));
}

}  // namespace tailnet
