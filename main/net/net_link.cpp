#include "net_link.h"

#include <ctype.h>
#include <algorithm>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anchor_web.h"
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
#include "lwip/sockets.h"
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
  char pub_url[96];  // optional address of the board from outside (port forwarding...), for the links
};
Config g_cfg = {};

enum ReqType : uint8_t { kReqAlarm, kReqCancel, kReqInfo, kReqTest };
struct Req {
  ReqType type;
  uint32_t id;  // enqueue order, tells the retry state of the head apart
  char title[48];
  char msg[200];
  char url[100];
};
EXT_RAM_BSS_ATTR Req g_queue[kQueueLen];
constexpr uint32_t kRetryFirstMs = 10000, kRetryMaxMs = 300000;
constexpr int kInfoTries = 5;
int g_queue_n = 0;

enum SentinelState : uint8_t { kHcPaused, kHcResumed };
bool g_hc_want = false;
uint32_t g_alive_ms = 0;  // last Net_SentinelAlive(): pings only while recent (board and display working)
constexpr uint32_t kAliveMs = 10000;
SentinelState g_hc_state = kHcPaused;
uint32_t g_ping_due_ms = 0;
uint32_t g_hc_retry_ms = 0;  // resume / pause retried after a transport failure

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
// healthchecks.io: the check UUID (8-4-4-4-12) and a project API key, 32 characters (the API answers "missing api
// key" for any other length).
bool validHcUuid(const char *v) {
  if (strlen(v) != 36) return false;
  for (int i = 0; i < 36; i++) {
    const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
    if (dash ? v[i] != '-' : !isxdigit((unsigned char)v[i])) return false;
  }
  return true;
}
bool validHcKey(const char *v) {
  if (strlen(v) != 32) return false;
  for (const char *p = v; *p; p++)
    if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') return false;
  return true;
}
bool sentinelCfg() { return validHcUuid(g_cfg.hc_uuid) && validHcKey(g_cfg.hc_key); }

// Alarms and their cancellations go before the information messages (after the other alarms, in order): an alarm
// never waits behind a message being retried.
void enqueue(const Req &req) {
  static uint32_t next_id = 1;
  Req r = req;
  Lock l;
  r.id = next_id++;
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
  int at = g_queue_n;
  if (r.type == kReqAlarm || r.type == kReqCancel) {
    at = 0;
    while (at < g_queue_n && (g_queue[at].type == kReqAlarm || g_queue[at].type == kReqCancel)) at++;
  }
  memmove(&g_queue[at + 1], &g_queue[at], sizeof(Req) * (g_queue_n - at));
  g_queue[at] = r;
  g_queue_n++;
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

// Last request's transport error and the start of its response body (for error reports).
esp_err_t g_http_err = ESP_OK;
EXT_RAM_BSS_ATTR char g_http_resp[256];
size_t g_http_resp_len = 0;

esp_err_t onHttpEvent(esp_http_client_event_t *e) {
  if (e->event_id == HTTP_EVENT_ON_DATA && e->data_len > 0) {
    size_t n = (size_t)e->data_len;
    if (n > sizeof(g_http_resp) - 1 - g_http_resp_len) n = sizeof(g_http_resp) - 1 - g_http_resp_len;
    memcpy(g_http_resp + g_http_resp_len, e->data, n);
    g_http_resp_len += n;
    g_http_resp[g_http_resp_len] = '\0';
  }
  return ESP_OK;
}

// Returns the HTTP status, or -1 when the request could not be made (g_http_err says why).
// 15 s per network operation: the TLS handshake (software AES) can take several seconds (5 s was suspected of
// failing the sentinel and the public address).
int httpRequest(esp_http_client_method_t method, const char *url, const char *body, const char *api_key) {
  g_http_resp_len = 0;
  g_http_resp[0] = '\0';
  esp_http_client_config_t c = {};
  c.url = url;
  c.method = method;
  c.timeout_ms = 15000;
  c.crt_bundle_attach = esp_crt_bundle_attach;
  c.event_handler = onHttpEvent;
  c.max_authorization_retries = -1;  // a 401 is returned as such (otherwise the client fails with NOT_SUPPORTED)
  esp_http_client_handle_t h = esp_http_client_init(&c);
  if (h == nullptr) {
    g_http_err = ESP_ERR_NO_MEM;
    return -1;
  }
  char json[80];
  if (api_key != nullptr) {  // healthchecks.io API: the key in the header and in a JSON body (the header alone
                             // was answered "missing api key")
    snprintf(json, sizeof(json), "{\"api_key\":\"%s\"}", api_key);
    esp_http_client_set_header(h, "X-Api-Key", api_key);
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, json, (int)strlen(json));
  } else if (body != nullptr) {
    esp_http_client_set_header(h, "Content-Type", "application/x-www-form-urlencoded");
    esp_http_client_set_post_field(h, body, (int)strlen(body));
  }
  const uint32_t t0 = millis();
  const esp_err_t err = esp_http_client_perform(h);
  g_http_err = err;
  const uint32_t took = millis() - t0;
  if (took > 8000) ESP_LOGW(kTag, "slow request: %lu ms (%s)", (unsigned long)took, esp_err_to_name(err));
  // The server's status is the answer, even when the client ends in an error after it (a 401 from its auth
  // handling, a connection closed while reading...): a request answered 200 was delivered and must not be sent
  // again (a Pushover message was repeated every 2 s that way).
  int status = esp_http_client_get_status_code(h);
  if (err != ESP_OK && status < 100) status = -1;
  esp_http_client_cleanup(h);
  if (status < 0) {
    ESP_LOGW(kTag, "request failed: %s (internal RAM free %u)", esp_err_to_name(err),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  } else if (err != ESP_OK) {
    ESP_LOGW(kTag, "HTTP %d, then client error %s", status, esp_err_to_name(err));
  }
  if (status >= 0 && status != 200) {
    ESP_LOGW(kTag, "HTTP %d: %s", status, g_http_resp);
  }
  return status;
}

// First message of a Pushover error reply ({"errors":["..."]}), or the raw start of the body.
void pushoverError(char *out, size_t size) {
  const char *p = strstr(g_http_resp, "\"errors\":[\"");
  const char *src = p ? p + 11 : g_http_resp;
  size_t o = 0;
  while (src[o] && src[o] != '"' && o + 1 < size) {
    out[o] = src[o];
    ++o;
  }
  out[o] = '\0';
}

// Links to the anchor page for the messages: local address (boat network) and public address (when set).
// Public IPv4 of the boat's internet link, asked to api.ipify.org before a message; kept 10 minutes.
// "" when unknown. Reachable only if the boat router forwards a port to the board (not behind a 4G carrier NAT).
bool publicIp(char *out, size_t cap) {
  static char cached[16] = "";
  static uint32_t when = 0;
  const uint32_t now = millis();
  // Two attempts when no address is known yet (first message after start-up): without it the message has no
  // internet link. On a failure the last known address is kept.
  for (int attempt = 0; attempt < 2 && (!cached[0] || now - when > 600000); attempt++) {
    if (attempt > 0) vTaskDelay(pdMS_TO_TICKS(1000));
    const int status = httpRequest(HTTP_METHOD_GET, "https://api.ipify.org", nullptr, nullptr);
    char v[16] = "";
    int dots = 0;
    size_t n = 0;
    for (const char *p = g_http_resp; status == 200 && *p && *p != '\n' && *p != '\r'; p++) {
      if (!(isdigit((unsigned char)*p) || *p == '.') || n + 1 >= sizeof(v)) {
        n = 0;
        break;
      }
      dots += *p == '.';
      v[n++] = *p;
    }
    v[n] = '\0';
    if (n >= 7 && dots == 3) {
      copyStr(cached, sizeof(cached), v);
      when = now;
    } else {
      ESP_LOGW(kTag, "public IP: HTTP %d", status);
    }
    if (!cached[0]) continue;  // nothing known yet: second attempt
    break;
  }
  if (!cached[0]) ESP_LOGW(kTag, "public IP unknown: no internet link in the message");
  copyStr(out, cap, cached);
  return cached[0] != '\0';
}

// Public link: the address set on the web page ("{ip}" is replaced by the public IP, e.g. http://{ip}:8080),
// else http://<public IP>.
void publicBase(const Config &cfg, char *out, size_t cap) {
  out[0] = '\0';
  char pip[16] = "";
  const char *tag = strstr(cfg.pub_url, "{ip}");
  if (cfg.pub_url[0] && tag == nullptr) {
    copyStr(out, cap, cfg.pub_url);
  } else if (publicIp(pip, sizeof(pip))) {
    if (tag == nullptr) snprintf(out, cap, "http://%s", pip);
    else snprintf(out, cap, "%.*s%s%s", (int)(tag - cfg.pub_url), cfg.pub_url, pip, tag + 4);
  }
}

void anchorPageLinks(const Config &cfg, const char *ip, char *out, size_t cap) {
  int n = 0;
  out[0] = '\0';
  if (ip[0]) n = snprintf(out, cap, "\n<a href=\"http://%s/mouillage\">Suivi du mouillage (r\xC3\xA9seau local)</a>", ip);
  char base[128];
  publicBase(cfg, base, sizeof(base));
  if (base[0] && n >= 0 && (size_t)n < cap) {
    const size_t l = strlen(base);
    snprintf(out + n, cap - n, "\n<a href=\"%s%smouillage\">Suivi du mouillage (internet)</a>", base,
             base[l - 1] == '/' ? "" : "/");
  }
}

// Message text for html=1: & < > escaped, then the links to the anchor page.
void htmlMessage(char *out, size_t cap, const char *msg, const char *links) {
  size_t o = 0;
  for (const char *p = msg; *p && o + 6 < cap; p++) {
    const char *e = *p == '&' ? "&amp;" : *p == '<' ? "&lt;" : *p == '>' ? "&gt;" : nullptr;
    if (e != nullptr) {
      memcpy(out + o, e, strlen(e));
      o += strlen(e);
    } else {
      out[o++] = *p;
    }
  }
  out[o] = '\0';
  snprintf(out + o, cap - o, "%s", links);
}

bool sendPushover(const Req &r) {
  Config cfg;
  char ip[16];
  {
    Lock l;
    cfg = g_cfg;
    copyStr(ip, sizeof(ip), g_status.ip);
  }
  if (!cfg.po_user[0] || !cfg.po_token[0]) {
    setLast("%s", "Pushover non configur\xC3\xA9");
    return true;  // nothing to do: dropped
  }
  EXT_RAM_BSS_ATTR static char body[2600];
  EXT_RAM_BSS_ATTR static char msg[1800];
  char title[160], url[300], link[300], html[560];
  int status;
  if (r.type == kReqCancel) {
    char u[120];
    snprintf(u, sizeof(u), "https://api.pushover.net/1/receipts/cancel_by_tag/anchor.json");
    snprintf(body, sizeof(body), "token=%s", cfg.po_token);
    status = httpRequest(HTTP_METHOD_POST, u, body, nullptr);
  } else {
    urlEncode(title, sizeof(title), r.title);
    anchorPageLinks(cfg, ip, link, sizeof(link));
    htmlMessage(html, sizeof(html), r.msg, link);
    urlEncode(msg, sizeof(msg), html);
    urlEncode(url, sizeof(url), r.url);
    // The message last: every option comes before it, so they cannot be lost with the end of the body.
    int n = snprintf(body, sizeof(body), "token=%s&user=%s&html=1&title=%s", cfg.po_token, cfg.po_user, title);
    if (r.url[0]) n += snprintf(body + n, sizeof(body) - n, "&url=%s&url_title=Position", url);
    if (r.type == kReqAlarm) {  // repeated every 60 s for up to 3 h, until acknowledged on the phone or cancelled
      n += snprintf(body + n, sizeof(body) - n, "&priority=2&retry=60&expire=10800&tags=anchor&sound=siren");
    } else if (r.type == kReqInfo) {
      n += snprintf(body + n, sizeof(body) - n, "&priority=-1");
    }
    snprintf(body + n, sizeof(body) - n, "&message=%s", msg);
    status = httpRequest(HTTP_METHOD_POST, "https://api.pushover.net/1/messages.json", body, nullptr);
  }
  if (status < 0) {  // no link to the server: retried
    setLast("Pushover : pas de r\xC3\xA9ponse (%s), nouvel essai", esp_err_to_name(g_http_err));
    return false;
  }
  if (status == 200) {
    setLast("Pushover : %s", r.type == kReqCancel ? "alarme arr\xC3\xAAt\xC3\xA9" "e" : "envoy\xC3\xA9");
  } else {
    char why[120];
    pushoverError(why, sizeof(why));
    setLast("Pushover : erreur %d %s", status, why);
  }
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
  if (!validHcUuid(cfg.hc_uuid) || !validHcKey(cfg.hc_key)) {
    static bool logged = false;
    if (want && !logged)
      ESP_LOGW(kTag, "sentinel wanted but not configured (uuid length %u, key length %u)",
               (unsigned)strlen(cfg.hc_uuid), (unsigned)strlen(cfg.hc_key));
    logged = want;
    return;
  }
  char url[160];
  if (want != (state == kHcResumed)) {  // healthchecks.io v3 API; a ping also resumes a paused check
    snprintf(url, sizeof(url), "https://healthchecks.io/api/v3/checks/%s/%s", cfg.hc_uuid, want ? "resume" : "pause");
    if ((int32_t)(now - g_hc_retry_ms) < 0) return;
    const int status = httpRequest(HTTP_METHOD_POST, url, nullptr, cfg.hc_key);
    ESP_LOGI(kTag, "sentinel %s: %d %s", want ? "resume" : "pause", status, g_http_resp);
    if (status < 0) {  // no answer: retried in 30 s
      g_hc_retry_ms = now + 30000;
      return;
    }
    Lock l;
    g_ping_due_ms = now;  // first ping right away (a ping also resumes a paused check)
    if (status == 200) {
      g_hc_state = want ? kHcResumed : kHcPaused;
      snprintf(g_status.last, sizeof(g_status.last), "Sentinelle %s", want ? "active" : "en pause");
    } else {
      snprintf(g_status.last, sizeof(g_status.last), "Sentinelle : erreur HTTP %d", status);
      g_hc_state = want ? kHcResumed : kHcPaused;  // do not insist on a wrong key; the ping shows the problem
    }
    return;
  }
  if (!want || (int32_t)(now - g_ping_due_ms) < 0) return;
  uint32_t alive_ms;
  {
    Lock l;
    alive_ms = g_alive_ms;
  }
  // Signed: the sign of life may be newer than `now`, taken at the start of the network loop.
  if (alive_ms == 0 || (int32_t)(now - alive_ms) > (int32_t)kAliveMs) {  // nav or display stuck: no ping
    static uint32_t logged_ms = 0;
    if (now - logged_ms > 60000) {
      logged_ms = now;
      ESP_LOGW(kTag, "sentinel: board not alive, no ping");
    }
    return;
  }
  g_ping_due_ms = now + kPingMs;
  snprintf(url, sizeof(url), "https://hc-ping.com/%s", cfg.hc_uuid);
  const int status = httpRequest(HTTP_METHOD_GET, url, nullptr, nullptr);
  ESP_LOGI(kTag, "sentinel ping: %d %s", status, g_http_resp);
  Lock l;
  g_status.sentinel_ok = status == 200;
  if (status != 200) snprintf(g_status.last, sizeof(g_status.last), "Sentinelle : ping refus\xC3\xA9 (%d)", status);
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
  if (cfg.hc_uuid[0] && !validHcUuid(cfg.hc_uuid)) snprintf(c, sizeof(c), "<b>invalide</b>, &agrave; ressaisir");
  if (cfg.hc_key[0] && !validHcKey(cfg.hc_key))
    snprintf(d, sizeof(d), "<b>invalide</b> (%u car. au lieu de 32)", (unsigned)strlen(cfg.hc_key));
  char e[110];
  snprintf(e, sizeof(e), "%s", cfg.pub_url[0] ? cfg.pub_url : "automatique");
  EXT_RAM_BSS_ATTR static char html[3600];
  snprintf(html, sizeof(html),
           "<!DOCTYPE html><html lang=fr><head><meta charset=utf-8>"
           "<meta name=viewport content='width=device-width,initial-scale=1'><title>Ca&eacute;o - alertes</title>"
           "<style>body{font-family:sans-serif;margin:16px;max-width:560px;background:#0e1a22;color:#e8eef2}"
           "input{width:100%%;padding:10px;font-size:16px;margin:4px 0 12px;box-sizing:border-box}"
           "button{padding:12px 18px;font-size:16px;margin-right:8px}small{color:#9ab}.n{color:#6d6}</style></head>"
           "<body><h2>Ca&eacute;o &mdash; alertes de mouillage</h2><p class=n>%s</p>"
           "<p><a style='color:#7cc4ff' href=/mouillage>Suivi du mouillage</a></p>"
           "<form method=post action=/save>"
           "<h3>Pushover</h3><small>User key : %s</small><input name=po_user autocomplete=off>"
           "<small>API token de l'application : %s</small><input name=po_token autocomplete=off>"
           "<h3>healthchecks.io (sentinelle)</h3><small>URL de ping ou UUID du contr&ocirc;le : %s</small>"
           "<input name=hc_uuid autocomplete=off>"
           "<small>Cl&eacute; API du projet (lecture-&eacute;criture) : %s</small><input name=hc_key autocomplete=off>"
           "<h3>Suivi &agrave; distance</h3><small>Adresse publique de la carte : %s. Vide : http://IP publique "
           "(trouv&eacute;e automatiquement), {ip} la remplace dans une adresse saisie (ex. http://{ip}:8080). "
           "Il faut une redirection de port sur le routeur du bateau.</small>"
           "<input name=pub_url autocomplete=off placeholder='http://{ip}:8080'>"
           "<p><small>Champ vide : inchang&eacute;. Un tiret (-) efface la valeur.</small></p>"
           "<button type=submit>Enregistrer</button></form>"
           "<form method=post action=/test><p><button type=submit>Envoyer une alerte test</button></p></form>"
           "</body></html>",
           note, a, b, c, d, e);
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
}

// Settings page access, per client address (IPv4, network order), approved on the screen.
constexpr uint32_t kAccessMs = 10 * 60 * 1000;  // after the last request
constexpr uint32_t kAskMs = 60 * 1000;          // a request waits that long for an answer
constexpr uint32_t kRefusedMs = 2 * 60 * 1000;  // no new request from a refused address meanwhile
constexpr int kAllowedLen = 4;
struct Allowed {
  uint32_t ip, until;
};
Allowed g_allowed[kAllowedLen] = {};
uint32_t g_ask_ip = 0, g_ask_ms = 0;
uint32_t g_refused_ip = 0, g_refused_until = 0;

enum Access { kAccessOk, kAccessWait, kAccessRefused };

uint32_t peerIp(httpd_req_t *req) {
  struct sockaddr_in6 a = {};
  socklen_t n = sizeof(a);
  if (getpeername(httpd_req_to_sockfd(req), (struct sockaddr *)&a, &n) != 0) return 0;
  uint32_t ip = 0;
  if (a.sin6_family == AF_INET) ip = ((struct sockaddr_in *)&a)->sin_addr.s_addr;
  else if (a.sin6_family == AF_INET6) memcpy(&ip, (const uint8_t *)&a.sin6_addr + 12, 4);  // IPv4-mapped
  return ip;
}

void ipText(char *out, size_t cap, uint32_t ip) {
  const uint8_t *b = (const uint8_t *)&ip;
  snprintf(out, cap, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

bool privateIp(uint32_t ip) {
  const uint8_t *b = (const uint8_t *)&ip;
  return b[0] == 10 || (b[0] == 172 && (b[1] & 0xF0) == 16) || (b[0] == 192 && b[1] == 168) || b[0] == 127;
}

// ask: a page request that may put up the question on the screen (not the form posts).
Access access(uint32_t ip, bool ask) {
  const uint32_t now = millis();
  Lock l;
  if (ip == 0) return kAccessRefused;
  for (Allowed &a : g_allowed) {
    if (a.ip == ip && (int32_t)(a.until - now) > 0) {
      a.until = now + kAccessMs;
      return kAccessOk;
    }
  }
  if (ip == g_refused_ip && (int32_t)(g_refused_until - now) > 0) return kAccessRefused;
  if (ask && (g_ask_ip != ip || now - g_ask_ms > kAskMs)) {  // the latest request replaces a waiting one
    g_ask_ip = ip;
    g_ask_ms = now;
  }
  return kAccessWait;
}

esp_err_t sendAccessPage(httpd_req_t *req, Access a, uint32_t ip) {
  char addr[16], html[900];
  ipText(addr, sizeof(addr), ip);
  snprintf(html, sizeof(html),
           "<!DOCTYPE html><html lang=fr><head><meta charset=utf-8>%s"
           "<meta name=viewport content='width=device-width,initial-scale=1'><title>Ca&eacute;o - acc&egrave;s</title>"
           "<style>body{font-family:sans-serif;margin:16px;max-width:560px;background:#0e1a22;color:#e8eef2}"
           "a{color:#7cc4ff}</style></head><body><h2>Ca&eacute;o &mdash; r&eacute;glages</h2><p>%s</p>"
           "<p><small>Adresse : %s</small></p><p><a href=/mouillage>Suivi du mouillage</a></p></body></html>",
           a == kAccessWait ? "<meta http-equiv=refresh content='3;url=/'>" : "",
           a == kAccessWait ? "Demande d'acc&egrave;s envoy&eacute;e : validez-la sur l'&eacute;cran du tableau de "
                              "bord. Cette page s'ouvrira d&egrave;s l'accord."
                            : "Acc&egrave;s refus&eacute;.",
           addr);
  httpd_resp_set_status(req, "403 Forbidden");
  httpd_resp_set_type(req, "text/html");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
}

esp_err_t onGet(httpd_req_t *req) {
  const uint32_t ip = peerIp(req);
  const Access a = access(ip, true);
  if (a != kAccessOk) return sendAccessPage(req, a, ip);
  return sendPage(req, "");
}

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

// Public address: http(s)://..., no characters that would break the page or the message link.
bool validPubUrl(const char *v) {
  if (strncmp(v, "http://", 7) != 0 && strncmp(v, "https://", 8) != 0) return false;
  for (const char *p = v; *p; p++)
    if ((unsigned char)*p <= ' ' || strchr("\"'<>\\`", *p) != nullptr) return false;
  return true;
}

// A full ping URL is accepted: the UUID is its last path element.
void hcUuid(char *v) {
  char *slash = strrchr(v, '/');
  if (slash != nullptr) memmove(v, slash + 1, strlen(slash + 1) + 1);
}

esp_err_t onSave(httpd_req_t *req) {
  const uint32_t ip = peerIp(req);
  const Access a = access(ip, false);
  if (a != kAccessOk) return sendAccessPage(req, a, ip);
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
                          {"hc_key", g_cfg.hc_key, sizeof(g_cfg.hc_key)},
                          {"pub_url", g_cfg.pub_url, sizeof(g_cfg.pub_url)}};
  int changed = 0, bad = 0, bad_url = 0;
  for (const Field &f : fields) {
    char v[160];
    if (!formValue(body, f.key, v, sizeof(v)) || v[0] == '\0') continue;
    if (strcmp(v, "-") == 0) v[0] = '\0';
    if (strcmp(f.key, "hc_uuid") == 0) hcUuid(v);
    if (v[0] != '\0' && ((strcmp(f.key, "hc_uuid") == 0 && !validHcUuid(v)) ||
                         (strcmp(f.key, "hc_key") == 0 && !validHcKey(v)))) {
      bad++;
      continue;
    }
    if (v[0] != '\0' && strcmp(f.key, "pub_url") == 0 && (!validPubUrl(v) || strlen(v) >= f.cap)) {
      bad_url++;
      continue;
    }
    {
      Lock l;
      copyStr(f.dst, f.cap, v);
      g_status.pushover_cfg = pushoverCfg();
      g_status.sentinel_cfg = sentinelCfg();
    }
    saveStr(f.key, v);
    changed++;
  }
  if (bad_url)
    return sendPage(req, "Adresse publique refus&eacute;e : http://... ou https://..., sans espace ni guillemet.");
  if (bad)
    return sendPage(req, "healthchecks.io : valeur refus&eacute;e. L'UUID est dans l'URL de ping "
                         "(hc-ping.com/xxxxxxxx-xxxx-...), la cl&eacute; API (32 caract&egrave;res) dans "
                         "Settings &gt; API Access du projet, pas la &laquo; ping key &raquo;.");
  return sendPage(req, changed ? "Enregistr&eacute;." : "Rien de modifi&eacute;.");
}

esp_err_t onTest(httpd_req_t *req) {
  const uint32_t ip = peerIp(req);
  const Access a = access(ip, false);
  if (a != kAccessOk) return sendAccessPage(req, a, ip);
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
  AnchorWeb_Register(g_httpd);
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
        // A failed request is retried after 10 s, then 20, 40... up to 5 min; an information message is given up
        // after kInfoTries attempts (an alarm or its cancellation never).
        static uint32_t retry_ms = 0, head_id = 0;
        static int fails = 0;
        if (have && r.id != head_id) {  // a new head (sent, or an alarm put in front): its own retry state
          head_id = r.id;
          fails = 0;
        }
        const bool send_now = have && (fails == 0 || (int32_t)(now - retry_ms) >= 0);
        if (send_now) {
          bool done = sendPushover(r);
          if (done) {
            fails = 0;
          } else {
            fails++;
            retry_ms = now + std::min(kRetryFirstMs << std::min(fails - 1, 5), kRetryMaxMs);
            if ((r.type == kReqInfo || r.type == kReqTest) && fails >= kInfoTries) {
              ESP_LOGW(kTag, "message dropped after %d attempts", fails);
              done = true;
              fails = 0;
            }
          }
          if (done) {
            Lock l;
            if (g_queue_n > 0) {
              memmove(&g_queue[0], &g_queue[1], sizeof(Req) * (g_queue_n - 1));
              g_queue_n--;
            }
          }
        }
        // The sentinel only when no message is ready to go: messages first, one request per pass.
        if (!send_now) sentinelStep(now);
      }
    }
    {
      Lock l;
      g_status.state = !g_started ? kNetOff : !has_ssid ? kNetNoConfig : g_connected ? kNetConnected : kNetConnecting;
      copyStr(g_status.ssid, sizeof(g_status.ssid), g_cfg.ssid);
      g_status.sentinel_on = g_hc_want;
      g_status.pending = pendingLocked();
    }
    // State once a minute while the radio is on: tells a stuck request, a lost WiFi link or a sentinel not wanted
    // apart when the pings stop.
    static uint32_t state_log_ms = 0;
    if (g_started && now - state_log_ms > 60000) {
      state_log_ms = now;
      Lock l;
      ESP_LOGI(kTag, "state: wifi %s, sentinel want %d state %d, queue %d, alive %ld ms ago, last ping %ld s ago",
               g_connected ? "connected" : "down", (int)g_hc_want, (int)g_hc_state, g_queue_n,
               g_alive_ms ? (long)(now - g_alive_ms) : -1L,
               g_status.ping_ms ? (long)((now - g_status.ping_ms) / 1000) : -1L);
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
  AnchorWeb_Init();
  {
    NvsStore s(kNs, false);
    if (s.ok()) {
      loadStr(s, "ssid", g_cfg.ssid, sizeof(g_cfg.ssid));
      loadStr(s, "pass", g_cfg.pass, sizeof(g_cfg.pass));
      loadStr(s, "po_user", g_cfg.po_user, sizeof(g_cfg.po_user));
      loadStr(s, "po_token", g_cfg.po_token, sizeof(g_cfg.po_token));
      loadStr(s, "hc_uuid", g_cfg.hc_uuid, sizeof(g_cfg.hc_uuid));
      loadStr(s, "hc_key", g_cfg.hc_key, sizeof(g_cfg.hc_key));
      loadStr(s, "pub_url", g_cfg.pub_url, sizeof(g_cfg.pub_url));
    }
  }
  g_status.pushover_cfg = pushoverCfg();
  g_status.sentinel_cfg = sentinelCfg();
  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 1, nullptr, 1);  // core 1, with the WiFi driver (see sdkconfig.defaults)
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

void Net_Notify(const char *title, const char *message, const char *url) {
  Req r = {};
  r.type = kReqInfo;
  copyStr(r.title, sizeof(r.title), title);
  copyStr(r.msg, sizeof(r.msg), message);
  if (url != nullptr) copyStr(r.url, sizeof(r.url), url);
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

void Net_SentinelAlive() {
  Lock l;
  g_alive_ms = millis();
}

bool Net_AccessRequest(char *ip, size_t cap, bool *local) {
  Lock l;
  if (g_ask_ip == 0 || millis() - g_ask_ms > kAskMs) return false;
  ipText(ip, cap, g_ask_ip);
  *local = privateIp(g_ask_ip);
  return true;
}

void Net_AccessAnswer(bool allow) {
  const uint32_t now = millis();
  Lock l;
  if (g_ask_ip == 0) return;
  if (allow) {
    Allowed *slot = &g_allowed[0];  // the same address, else a free or expired slot, else the one ending first
    for (Allowed &a : g_allowed) {
      if (a.ip == g_ask_ip) {
        slot = &a;
        break;
      }
      if ((int32_t)(a.until - now) <= 0 || (int32_t)(a.until - slot->until) < 0) slot = &a;
    }
    slot->ip = g_ask_ip;
    slot->until = now + kAccessMs;
    if (g_refused_ip == g_ask_ip) g_refused_ip = 0;
  } else {
    g_refused_ip = g_ask_ip;
    g_refused_until = now + kRefusedMs;
  }
  g_ask_ip = 0;
}
