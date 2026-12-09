#include "net_link.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_store.h"
#include "sys_time.h"

namespace {

const char *const kTag = "net";
constexpr char kNs[] = "Net";
constexpr uint32_t kOffDelayMs = 10000;      // radio kept on after the last "wanted" (page swipes, short visits)
constexpr uint32_t kFlushMs = 120000;        // longest wait for the link to send the remaining requests
constexpr uint32_t kPingMs = 60000;
constexpr uint32_t kReconnectMs = 5000;
constexpr int kQueueLen = 8;
constexpr int kScanMax = 12;

// ---------------------------------------------------------------------------------------------------------------
// Settings, status, requests (g_lock)
// ---------------------------------------------------------------------------------------------------------------
struct Config {
  char ssid[33], pass[65];
  char po_user[40], po_token[40];
  char hc_uuid[40], hc_key[48];
};
Config g_cfg = {};

enum ReqType : uint8_t { kReqAlarm, kReqCancel, kReqInfo, kReqTest };
struct Req {
  ReqType type;
  char title[48];
  char msg[200];
  char url[100];
};
EXT_RAM_BSS_ATTR Req g_queue[kQueueLen];
int g_queue_n = 0;

enum SentinelState : uint8_t { kHcPaused, kHcResumed };
bool g_hc_want = false;
SentinelState g_hc_state = kHcPaused;
uint32_t g_ping_due_ms = 0;

SemaphoreHandle_t g_lock = nullptr;
NetStatus g_status = {};
volatile bool g_wanted = false;
bool g_ever_wanted = false;
uint32_t g_wanted_ms = 0;  // last time wanted was true

// WiFi driver state (network task, events)
bool g_driver_ready = false;
bool g_started = false;
volatile bool g_connected = false;
volatile bool g_disconnected_evt = false;
volatile bool g_reconfigure = false;
uint32_t g_reconnect_ms = 0;
esp_netif_t *g_netif = nullptr;
httpd_handle_t g_httpd = nullptr;

char g_scan[kScanMax][33];
int g_scan_n = 0;            // -1 while scanning
volatile bool g_scan_req = false;

struct Lock {
  Lock() { xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_lock); }
};

__attribute__((format(printf, 1, 2))) void setLast(const char *fmt, ...) {
  Lock l;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status.last, sizeof(g_status.last), fmt, ap);
  va_end(ap);
}

void copyStr(char *dst, size_t cap, const char *src) {  // always terminated, truncated to cap - 1
  size_t n = 0;
  if (src != nullptr) {
    while (n + 1 < cap && src[n] != '\0') {
      dst[n] = src[n];
      n++;
    }
  }
  dst[n] = '\0';
}

void loadStr(NvsStore &s, const char *key, char *dst, size_t cap) {
  const size_t n = s.getBlob(key, dst, cap);
  if (n == 0) dst[0] = '\0';
  dst[cap - 1] = '\0';
}

void saveStr(const char *key, const char *value) {
  NvsStore s(kNs, true);
  if (s.ok()) s.putBlob(key, value, strlen(value) + 1);
}

bool pushoverCfg() { return g_cfg.po_user[0] && g_cfg.po_token[0]; }
bool sentinelCfg() { return g_cfg.hc_uuid[0] && g_cfg.hc_key[0]; }

void enqueue(const Req &r) {
  Lock l;
  if (g_queue_n == kQueueLen) {  // full: the oldest information message goes, an alarm is never dropped
    int drop = 0;
    for (int i = 0; i < g_queue_n; i++) {
      if (g_queue[i].type == kReqInfo) {
        drop = i;
        break;
      }
    }
    memmove(&g_queue[drop], &g_queue[drop + 1], sizeof(Req) * (g_queue_n - drop - 1));
    g_queue_n--;
  }
  g_queue[g_queue_n++] = r;
}

int pendingLocked() { return g_queue_n + (g_hc_want != (g_hc_state == kHcResumed) && sentinelCfg() ? 1 : 0); }

// ---------------------------------------------------------------------------------------------------------------
// HTTPS requests
// ---------------------------------------------------------------------------------------------------------------
void urlEncode(char *out, size_t cap, const char *in) {
  static const char kHex[] = "0123456789ABCDEF";
  size_t o = 0;
  for (; *in != '\0' && o + 4 < cap; in++) {
    const unsigned char c = (unsigned char)*in;
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out[o++] = (char)c;
    } else if (c == ' ') {
      out[o++] = '+';
    } else {
      out[o++] = '%';
      out[o++] = kHex[c >> 4];
      out[o++] = kHex[c & 15];
    }
  }
  out[o] = '\0';
}

// Returns the HTTP status, or -1 when the request could not be made.
int httpRequest(esp_http_client_method_t method, const char *url, const char *body, const char *api_key) {
  esp_http_client_config_t c = {};
  c.url = url;
  c.method = method;
  c.timeout_ms = 15000;
  c.crt_bundle_attach = esp_crt_bundle_attach;
  esp_http_client_handle_t h = esp_http_client_init(&c);
  if (h == nullptr) return -1;
  if (body != nullptr) {
    esp_http_client_set_header(h, "Content-Type", "application/x-www-form-urlencoded");
    esp_http_client_set_post_field(h, body, (int)strlen(body));
  }
  if (api_key != nullptr) esp_http_client_set_header(h, "X-Api-Key", api_key);
  const esp_err_t err = esp_http_client_perform(h);
  const int status = err == ESP_OK ? esp_http_client_get_status_code(h) : -1;
  esp_http_client_cleanup(h);
  if (err != ESP_OK) ESP_LOGW(kTag, "request failed: %s", esp_err_to_name(err));
  return status;
}

bool sendPushover(const Req &r) {
  Config cfg;
  {
    Lock l;
    cfg = g_cfg;
  }
  if (!cfg.po_user[0] || !cfg.po_token[0]) {
    setLast("%s", "Pushover non configur\xC3\xA9");
    return true;  // nothing to do: dropped
  }
  EXT_RAM_BSS_ATTR static char body[900];
  char title[160], msg[600], url[300];
  int status;
  if (r.type == kReqCancel) {
    char u[120];
    snprintf(u, sizeof(u), "https://api.pushover.net/1/receipts/cancel_by_tag/anchor.json");
    snprintf(body, sizeof(body), "token=%s", cfg.po_token);
    status = httpRequest(HTTP_METHOD_POST, u, body, nullptr);
  } else {
    urlEncode(title, sizeof(title), r.title);
    urlEncode(msg, sizeof(msg), r.msg);
    urlEncode(url, sizeof(url), r.url);
    const int n = snprintf(body, sizeof(body), "token=%s&user=%s&title=%s&message=%s", cfg.po_token, cfg.po_user,
                           title, msg);
    if (r.url[0]) snprintf(body + n, sizeof(body) - n, "&url=%s&url_title=Position", url);
    const size_t len = strlen(body);
    if (r.type == kReqAlarm) {  // repeated every 60 s for up to 3 h, until acknowledged on the phone or cancelled
      snprintf(body + len, sizeof(body) - len, "&priority=2&retry=60&expire=10800&tags=anchor&sound=siren");
    } else if (r.type == kReqInfo) {
      snprintf(body + len, sizeof(body) - len, "&priority=-1");
    }
    status = httpRequest(HTTP_METHOD_POST, "https://api.pushover.net/1/messages.json", body, nullptr);
  }
  if (status < 0) return false;  // no link: retried
  if (status == 200) setLast("Pushover : %s", r.type == kReqCancel ? "alarme arr\xC3\xAAt\xC3\xA9" "e" : "envoy\xC3\xA9");
  else setLast("Pushover : erreur HTTP %d", status);
  return status < 500;  // 4xx (bad key...): dropped; 5xx: retried
}

void sentinelStep(uint32_t now) {
  bool want;
  SentinelState state;
  Config cfg;
  {
    Lock l;
    want = g_hc_want;
    state = g_hc_state;
    cfg = g_cfg;
  }
  if (!cfg.hc_uuid[0] || !cfg.hc_key[0]) return;
  char url[160];
  if (want != (state == kHcResumed)) {  // healthchecks.io v3: a paused check ignores pings until resumed
    snprintf(url, sizeof(url), "https://healthchecks.io/api/v3/checks/%s/%s", cfg.hc_uuid, want ? "resume" : "pause");
    const int status = httpRequest(HTTP_METHOD_POST, url, "", cfg.hc_key);
    if (status < 0) return;
    Lock l;
    if (status == 200) {
      g_hc_state = want ? kHcResumed : kHcPaused;
      g_ping_due_ms = now;
      snprintf(g_status.last, sizeof(g_status.last), "Sentinelle %s", want ? "active" : "en pause");
    } else {
      snprintf(g_status.last, sizeof(g_status.last), "Sentinelle : erreur HTTP %d", status);
      g_hc_state = want ? kHcResumed : kHcPaused;  // do not insist on a wrong key; the ping shows the problem
    }
    return;
  }
  if (!want || (int32_t)(now - g_ping_due_ms) < 0) return;
  g_ping_due_ms = now + kPingMs;
  snprintf(url, sizeof(url), "https://hc-ping.com/%s", cfg.hc_uuid);
  const int status = httpRequest(HTTP_METHOD_GET, url, nullptr, nullptr);
  Lock l;
  g_status.sentinel_ok = status == 200;
  if (status == 200) g_status.ping_ms = now;
}

// ---------------------------------------------------------------------------------------------------------------
// Web page (keys)
// ---------------------------------------------------------------------------------------------------------------
void masked(char *out, size_t cap, const char *v) {
  const size_t n = strlen(v);
  if (n == 0) snprintf(out, cap, "non renseign&eacute;");
  else snprintf(out, cap, "enregistr&eacute; (&hellip;%s)", v + (n > 4 ? n - 4 : 0));
}

esp_err_t sendPage(httpd_req_t *req, const char *note) {
  Config cfg;
  {
    Lock l;
    cfg = g_cfg;
  }
  char a[48], b[48], c[48], d[48];
  masked(a, sizeof(a), cfg.po_user);
  masked(b, sizeof(b), cfg.po_token);
  masked(c, sizeof(c), cfg.hc_uuid);
  masked(d, sizeof(d), cfg.hc_key);
  EXT_RAM_BSS_ATTR static char html[3000];
  snprintf(html, sizeof(html),
           "<!DOCTYPE html><html lang=fr><head><meta charset=utf-8>"
           "<meta name=viewport content='width=device-width,initial-scale=1'><title>Ca&eacute;o - alertes</title>"
           "<style>body{font-family:sans-serif;margin:16px;max-width:560px;background:#0e1a22;color:#e8eef2}"
           "input{width:100%%;padding:10px;font-size:16px;margin:4px 0 12px;box-sizing:border-box}"
           "button{padding:12px 18px;font-size:16px;margin-right:8px}small{color:#9ab}.n{color:#6d6}</style></head>"
           "<body><h2>Ca&eacute;o &mdash; alertes de mouillage</h2><p class=n>%s</p>"
           "<form method=post action=/save>"
           "<h3>Pushover</h3><small>User key : %s</small><input name=po_user autocomplete=off>"
           "<small>API token de l'application : %s</small><input name=po_token autocomplete=off>"
           "<h3>healthchecks.io (sentinelle)</h3><small>URL de ping ou UUID du contr&ocirc;le : %s</small>"
           "<input name=hc_uuid autocomplete=off>"
           "<small>Cl&eacute; API du projet (lecture-&eacute;criture) : %s</small><input name=hc_key autocomplete=off>"
           "<p><small>Champ vide : inchang&eacute;. Un tiret (-) efface la valeur.</small></p>"
           "<button type=submit>Enregistrer</button></form>"
           "<form method=post action=/test><p><button type=submit>Envoyer une alerte test</button></p></form>"
           "</body></html>",
           note, a, b, c, d);
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
}

esp_err_t onGet(httpd_req_t *req) { return sendPage(req, ""); }

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Value of `key` in an urlencoded body, decoded and trimmed; false when absent.
bool formValue(const char *body, const char *key, char *out, size_t cap) {
  const size_t kl = strlen(key);
  for (const char *p = body; p != nullptr && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : nullptr) {
    if (strncmp(p, key, kl) != 0 || p[kl] != '=') continue;
    size_t o = 0;
    for (const char *v = p + kl + 1; *v && *v != '&' && o + 1 < cap; v++) {
      if (*v == '+') {
        out[o++] = ' ';
      } else if (*v == '%' && hexValue(v[1]) >= 0 && hexValue(v[2]) >= 0) {
        out[o++] = (char)(hexValue(v[1]) * 16 + hexValue(v[2]));
        v += 2;
      } else {
        out[o++] = *v;
      }
    }
    out[o] = '\0';
    while (o > 0 && isspace((unsigned char)out[o - 1])) out[--o] = '\0';
    size_t s = 0;
    while (isspace((unsigned char)out[s])) s++;
    memmove(out, out + s, o - s + 1);
    return true;
  }
  return false;
}

// A full ping URL is accepted: the UUID is its last path element.
void hcUuid(char *v) {
  char *slash = strrchr(v, '/');
  if (slash != nullptr) memmove(v, slash + 1, strlen(slash + 1) + 1);
}

esp_err_t onSave(httpd_req_t *req) {
  char body[700];
  const int len = req->content_len < sizeof(body) - 1 ? (int)req->content_len : (int)sizeof(body) - 1;
  int got = 0;
  while (got < len) {
    const int r = httpd_req_recv(req, body + got, len - got);
    if (r <= 0) return ESP_FAIL;
    got += r;
  }
  body[got] = '\0';
  struct Field {
    const char *key;
    char *dst;
    size_t cap;
  };
  const Field fields[] = {{"po_user", g_cfg.po_user, sizeof(g_cfg.po_user)},
                          {"po_token", g_cfg.po_token, sizeof(g_cfg.po_token)},
                          {"hc_uuid", g_cfg.hc_uuid, sizeof(g_cfg.hc_uuid)},
                          {"hc_key", g_cfg.hc_key, sizeof(g_cfg.hc_key)}};
  int changed = 0;
  for (const Field &f : fields) {
    char v[160];
    if (!formValue(body, f.key, v, sizeof(v)) || v[0] == '\0') continue;
    if (strcmp(v, "-") == 0) v[0] = '\0';
    if (strcmp(f.key, "hc_uuid") == 0) hcUuid(v);
    {
      Lock l;
      copyStr(f.dst, f.cap, v);
      g_status.pushover_cfg = pushoverCfg();
      g_status.sentinel_cfg = sentinelCfg();
    }
    saveStr(f.key, v);
    changed++;
  }
  return sendPage(req, changed ? "Enregistr&eacute;." : "Rien de modifi&eacute;.");
}

esp_err_t onTest(httpd_req_t *req) {
  Net_Test();
  return sendPage(req, "Alerte test envoy&eacute;e (voir le t&eacute;l&eacute;phone).");
}

void startWeb() {
  if (g_httpd != nullptr) return;
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.stack_size = 6144;
  if (httpd_start(&g_httpd, &c) != ESP_OK) {
    g_httpd = nullptr;
    return;
  }
  const httpd_uri_t get = {.uri = "/", .method = HTTP_GET, .handler = onGet, .user_ctx = nullptr};
  const httpd_uri_t save = {.uri = "/save", .method = HTTP_POST, .handler = onSave, .user_ctx = nullptr};
  const httpd_uri_t test = {.uri = "/test", .method = HTTP_POST, .handler = onTest, .user_ctx = nullptr};
  httpd_register_uri_handler(g_httpd, &get);
  httpd_register_uri_handler(g_httpd, &save);
  httpd_register_uri_handler(g_httpd, &test);
}

void stopWeb() {
  if (g_httpd == nullptr) return;
  httpd_stop(g_httpd);
  g_httpd = nullptr;
}

// ---------------------------------------------------------------------------------------------------------------
// WiFi driver
// ---------------------------------------------------------------------------------------------------------------
void onWifiEvent(void *, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    g_connected = false;
    g_disconnected_evt = true;
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
    uint16_t n = 20;
    EXT_RAM_BSS_ATTR static wifi_ap_record_t recs[20];
    if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) n = 0;
    Lock l;
    g_scan_n = 0;
    for (int i = 0; i < n && g_scan_n < kScanMax; i++) {  // sorted by RSSI by the driver; duplicates removed
      const char *s = (const char *)recs[i].ssid;
      if (s[0] == '\0') continue;
      bool dup = false;
      for (int k = 0; k < g_scan_n; k++) dup = dup || strcmp(g_scan[k], s) == 0;
      if (!dup) copyStr(g_scan[g_scan_n++], 33, s);
    }
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const ip_event_got_ip_t *e = static_cast<const ip_event_got_ip_t *>(data);
    Lock l;
    snprintf(g_status.ip, sizeof(g_status.ip), IPSTR, IP2STR(&e->ip_info.ip));
    g_connected = true;
  }
}

uint32_t g_init_retry_ms = 0;

// Network stack (once) and WiFi driver; on failure (memory), retried every 30 s.
bool driverInit(uint32_t now) {
  if (g_driver_ready) return true;
  if (g_init_retry_ms != 0 && (int32_t)(now - g_init_retry_ms) < 0) return false;
  g_init_retry_ms = now + 30000;
  if (g_netif == nullptr) {
    esp_netif_init();
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
    g_netif = esp_netif_create_default_wifi_sta();
    if (g_netif == nullptr) return false;
  }
  ESP_LOGI(kTag, "WiFi init: internal RAM free %u, largest %u, DMA free %u",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));
  wifi_init_config_t c = WIFI_INIT_CONFIG_DEFAULT();
  const esp_err_t werr = esp_wifi_init(&c);
  if (werr != ESP_OK) {
    ESP_LOGE(kTag, "esp_wifi_init: %s", esp_err_to_name(werr));
    setLast("WiFi : m\xC3\xA9moire insuffisante (%s)", esp_err_to_name(werr));
    return false;
  }
  esp_wifi_set_storage(WIFI_STORAGE_RAM);
  esp_wifi_set_mode(WIFI_MODE_STA);
  esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onWifiEvent, nullptr);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onWifiEvent, nullptr);
  esp_netif_set_hostname(g_netif, "caseo");
  g_driver_ready = true;
  return true;
}

void applyWifiConfig() {
  wifi_config_t w = {};
  {
    Lock l;
    memcpy(w.sta.ssid, g_cfg.ssid, strnlen(g_cfg.ssid, sizeof(w.sta.ssid)));  // 32 bytes, no terminator needed
    memcpy(w.sta.password, g_cfg.pass, strnlen(g_cfg.pass, sizeof(w.sta.password)));
  }
  w.sta.threshold.authmode = w.sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
  w.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
  esp_wifi_set_config(WIFI_IF_STA, &w);
}

void radioStart(uint32_t now) {
  if (!driverInit(now)) return;
  applyWifiConfig();
  if (esp_wifi_start() != ESP_OK) return;
  g_started = true;
  g_reconnect_ms = now;  // first connection attempt at once
  ESP_LOGI(kTag, "radio on");
}

void radioStop() {
  stopWeb();
  esp_wifi_stop();
  g_started = false;
  g_connected = false;
  Lock l;
  g_status.ip[0] = '\0';
  g_status.rssi = 0;
  ESP_LOGI(kTag, "radio off");
}

void netTask(void *) {
  uint32_t rssi_ms = 0;
  uint32_t flush_since = 0;
  for (;;) {
    const uint32_t now = millis();
    bool wanted_recent, has_pending, has_ssid;
    {
      Lock l;
      if (g_wanted) {
        g_wanted_ms = now;
        g_ever_wanted = true;
      }
      wanted_recent = g_wanted || (g_ever_wanted && now - g_wanted_ms < kOffDelayMs);
      has_pending = pendingLocked() > 0;
      has_ssid = g_cfg.ssid[0] != '\0';
    }
    // Pending requests keep the radio on for a while (e.g. pausing the sentinel after the anchor is raised).
    if (wanted_recent || !has_pending) flush_since = now;
    const bool on = wanted_recent || (has_pending && now - flush_since < kFlushMs);

    if (on && !g_started) radioStart(now);
    if (!on && g_started) radioStop();

    if (g_started) {
      if (g_reconfigure) {
        g_reconfigure = false;
        esp_wifi_disconnect();
        applyWifiConfig();
        g_reconnect_ms = now + 500;
      }
      if (g_scan_req) {
        g_scan_req = false;
        if (esp_wifi_scan_start(nullptr, false) != ESP_OK) {
          Lock l;
          g_scan_n = 0;
        }
      }
      if (g_disconnected_evt) {
        g_disconnected_evt = false;
        stopWeb();
        g_reconnect_ms = now + kReconnectMs;
        Lock l;
        g_status.ip[0] = '\0';
      }
      if (!g_connected && has_ssid && g_reconnect_ms != 0 && (int32_t)(now - g_reconnect_ms) >= 0) {
        // Next attempt after the DISCONNECTED event, or later if the driver refuses now.
        g_reconnect_ms = esp_wifi_connect() == ESP_OK ? 0 : now + kReconnectMs;
      }
      if (g_connected) {
        startWeb();
        if (now - rssi_ms > 5000) {
          rssi_ms = now;
          wifi_ap_record_t ap;
          if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            Lock l;
            g_status.rssi = ap.rssi;
          }
        }
        // One request per pass.
        Req r;
        bool have = false;
        {
          Lock l;
          if (g_queue_n > 0) {
            r = g_queue[0];
            have = true;
          }
        }
        if (have && sendPushover(r)) {
          Lock l;
          memmove(&g_queue[0], &g_queue[1], sizeof(Req) * (g_queue_n - 1));
          g_queue_n--;
        }
        sentinelStep(now);
      }
    }
    {
      Lock l;
      g_status.state = !g_started ? kNetOff : !has_ssid ? kNetNoConfig : g_connected ? kNetConnected : kNetConnecting;
      copyStr(g_status.ssid, sizeof(g_status.ssid), g_cfg.ssid);
      g_status.sentinel_on = g_hc_want;
      g_status.pending = pendingLocked();
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// API
// ---------------------------------------------------------------------------------------------------------------
void Net_Init() {
  g_lock = xSemaphoreCreateMutex();
  {
    NvsStore s(kNs, false);
    if (s.ok()) {
      loadStr(s, "ssid", g_cfg.ssid, sizeof(g_cfg.ssid));
      loadStr(s, "pass", g_cfg.pass, sizeof(g_cfg.pass));
      loadStr(s, "po_user", g_cfg.po_user, sizeof(g_cfg.po_user));
      loadStr(s, "po_token", g_cfg.po_token, sizeof(g_cfg.po_token));
      loadStr(s, "hc_uuid", g_cfg.hc_uuid, sizeof(g_cfg.hc_uuid));
      loadStr(s, "hc_key", g_cfg.hc_key, sizeof(g_cfg.hc_key));
    }
  }
  g_status.pushover_cfg = pushoverCfg();
  g_status.sentinel_cfg = sentinelCfg();
  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 1, nullptr, 0);
}

void Net_SetWanted(bool on) { g_wanted = on; }

void Net_GetStatus(NetStatus *out) {
  if (g_lock == nullptr) {
    *out = {};
    return;
  }
  Lock l;
  *out = g_status;
}

void Net_SetWifi(const char *ssid, const char *password) {
  {
    Lock l;
    copyStr(g_cfg.ssid, sizeof(g_cfg.ssid), ssid);
    copyStr(g_cfg.pass, sizeof(g_cfg.pass), password);
  }
  saveStr("ssid", g_cfg.ssid);
  saveStr("pass", g_cfg.pass);
  g_reconfigure = true;
}

void Net_StartScan() {
  Lock l;
  g_scan_n = -1;
  g_scan_req = true;
}

int Net_ScanResults(char (*ssids)[33], int max) {
  Lock l;
  if (g_scan_n < 0) return -1;
  const int n = g_scan_n < max ? g_scan_n : max;
  for (int i = 0; i < n; i++) memcpy(ssids[i], g_scan[i], 33);
  return n;
}

void Net_AlarmRaise(const char *title, const char *message, const char *url) {
  Req r = {};
  r.type = kReqAlarm;
  copyStr(r.title, sizeof(r.title), title);
  copyStr(r.msg, sizeof(r.msg), message);
  copyStr(r.url, sizeof(r.url), url);
  enqueue(r);
}

void Net_AlarmCancel() {
  {
    Lock l;  // an alarm not sent yet is simply removed
    for (int i = 0; i < g_queue_n;) {
      if (g_queue[i].type == kReqAlarm) {
        memmove(&g_queue[i], &g_queue[i + 1], sizeof(Req) * (g_queue_n - i - 1));
        g_queue_n--;
      } else {
        i++;
      }
    }
  }
  Req r = {};
  r.type = kReqCancel;
  enqueue(r);
}

void Net_Notify(const char *title, const char *message) {
  Req r = {};
  r.type = kReqInfo;
  copyStr(r.title, sizeof(r.title), title);
  copyStr(r.msg, sizeof(r.msg), message);
  enqueue(r);
}

void Net_Test() {
  Req r = {};
  r.type = kReqTest;
  copyStr(r.title, sizeof(r.title), "Ca\xC3\xA9o : test");
  copyStr(r.msg, sizeof(r.msg), "Alerte test du tableau de bord. Les alarmes de mouillage arriveront ainsi.");
  enqueue(r);
}

void Net_SentinelSet(bool on) {
  Lock l;
  g_hc_want = on;
}
