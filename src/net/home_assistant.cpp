#include "net/home_assistant.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sntp.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "hal/log.h"
#include "net/ca_roots.h"

#if __has_include("secrets.h")
#include "secrets.h"
#define WD_HA_CONFIGURED 1
#else
#define WD_HA_CONFIGURED 0
#define WD_WIFI_SSID ""
#define WD_WIFI_PASS ""
#define WD_HA_URL ""
#define WD_HA_TOKEN ""
#define WD_HA_ENTITY "light.basement"
#define WD_HA_LABEL "BASEMENT"
#endif
#if defined(WD_QUOTA_URL) && defined(WD_QUOTA_TOKEN)
#define WD_QUOTA_CONFIGURED 1
#else
#define WD_QUOTA_CONFIGURED 0
#endif

namespace net {

namespace {

enum class Cmd : uint8_t { Connect, Disconnect, Toggle, Refresh };

constexpr uint32_t kConnectTimeoutMs = 9000;  // per network
constexpr uint16_t kHttpTimeoutMs = 6000;

QueueHandle_t gQueue = nullptr;
portMUX_TYPE gLock = portMUX_INITIALIZER_UNLOCKED;
HaStatus gStatus;  // guarded by gLock
volatile bool gBusy = false;
volatile bool gToggleQueued = false;   // a toggle is queued or running
volatile bool gConnectQueued = false;  // a connect is queued or running
bool gCancelled = false;               // worker-owned: Disconnect seen while linking

template <typename F>
void mutate(F f) {
  portENTER_CRITICAL(&gLock);
  f(gStatus);
  portEXIT_CRITICAL(&gLock);
}

void setPhase(HaPhase p, const char* msg) {
  mutate([&](HaStatus& s) {
    s.phase = p;
    strncpy(s.msg, msg, sizeof(s.msg) - 1);
    s.msg[sizeof(s.msg) - 1] = '\0';
  });
}

void radioOff() {
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
}

struct Net {
  const char* ssid;
  const char* pass;
};
const Net kNets[] = {
    {WD_WIFI_SSID, WD_WIFI_PASS},
#ifdef WD_WIFI_SSID2
    {WD_WIFI_SSID2, WD_WIFI_PASS2},
#endif
};
constexpr int kNetCount = sizeof(kNets) / sizeof(kNets[0]);
int gLastGoodNet = 0;  // try the network that worked last time first

bool tryNet(int i) {
  char msg[24];
  snprintf(msg, sizeof(msg), "LINKING %.15s", kNets[i].ssid);
  setPhase(HaPhase::Connecting, msg);
  WiFi.disconnect(false, true);
  WiFi.begin(kNets[i].ssid, kNets[i].pass);
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    Cmd next;
    if (xQueuePeek(gQueue, &next, 0) == pdTRUE && next == Cmd::Disconnect) {
      LOGI("HA", "link attempt cancelled");
      gCancelled = true;
      return false;
    }
    if (millis() - t0 > kConnectTimeoutMs) {
      LOGW("HA", "wifi '%s' timeout (status %d)", kNets[i].ssid, static_cast<int>(WiFi.status()));
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  const int rssi = WiFi.RSSI();
  mutate([&](HaStatus& s) {
    s.rssi = rssi;
    strncpy(s.ssid, kNets[i].ssid, sizeof(s.ssid) - 1);
    s.ssid[sizeof(s.ssid) - 1] = '\0';
  });
  LOGI("HA", "wifi '%s' up in %lu ms, %d dBm", kNets[i].ssid, static_cast<unsigned long>(millis() - t0), rssi);
  return true;
}

bool connectWifi() {
  WiFi.persistent(false);  // do not wear the flash with credentials
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(true);
  gCancelled = false;
  for (int k = 0; k < kNetCount && !gCancelled; ++k) {
    const int i = (gLastGoodNet + k) % kNetCount;
    if (tryNet(i)) {
      gLastGoodNet = i;
      return true;
    }
  }
  return false;
}

HaLight parseState(const String& body) {
  // Minimal scan for "state":"on" - avoids pulling in a JSON library. The
  // toggle answer lists every changed entity, so start at ours.
  const int at = body.indexOf(String("\"") + WD_HA_ENTITY + "\"");
  if (at < 0) return HaLight::Unknown;
  const int k = body.indexOf("\"state\"", at);
  if (k < 0) return HaLight::Unknown;
  const int q = body.indexOf('"', body.indexOf(':', k) + 1);
  if (q < 0) return HaLight::Unknown;
  const int e = body.indexOf('"', q + 1);
  if (e < 0) return HaLight::Unknown;
  const String v = body.substring(q + 1, e);
  if (v == "on") return HaLight::On;
  if (v == "off") return HaLight::Off;
  if (v == "unavailable") return HaLight::Unavailable;
  return HaLight::Unknown;
}

// Number after "key": in a JSON body, or NAN (also for null / missing).
float numberAfter(const String& body, const char* key) {
  const String k = String("\"") + key + "\"";
  int i = body.indexOf(k);
  if (i < 0) return NAN;
  i = body.indexOf(':', i + k.length());
  if (i < 0) return NAN;
  ++i;
  while (i < static_cast<int>(body.length()) && (body[i] == ' ' || body[i] == '"')) ++i;
  const char ch = i < static_cast<int>(body.length()) ? body[i] : 0;
  if (!(ch == '-' || ch == '.' || (ch >= '0' && ch <= '9'))) return NAN;
  return strtof(body.c_str() + i, nullptr);
}

#if WD_QUOTA_CONFIGURED
// GET the Claude quota from the quota endpoint. The
// certificate is verified against the pinned ISRG roots, so the read token is
// only ever sent to the real endpoint.
constexpr unsigned long kTlsHandshakeS = 40;

int fetchQuota(String* body) {
  WiFiClientSecure tls;  // declared before HTTPClient: must outlive it
  HTTPClient http;
  tls.setCACert(kIsrgRoots);
  // Verifying the ECDSA chain is slow in software on the ESP32: give the
  // handshake room (it runs at idle priority, so the UI is not affected).
  tls.setHandshakeTimeout(kTlsHandshakeS);
  http.setTimeout(kHttpTimeoutMs);
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setReuse(false);
  if (!http.begin(tls, WD_QUOTA_URL)) return -101;
  http.addHeader("Authorization", "Bearer " WD_QUOTA_TOKEN);
  const uint32_t t0 = millis();
  const int code = http.GET();
  if (code == 200) *body = http.getString();
  if (code < 0) {
    char err[64] = "";
    const int e = tls.lastError(err, sizeof(err));
    LOGW("HA", "quota endpoint tls error %d (%s) after %lu ms", e, err, static_cast<unsigned long>(millis() - t0));
  } else {
    LOGI("HA", "quota endpoint answered in %lu ms", static_cast<unsigned long>(millis() - t0));
  }
  http.end();
  return code;
}
#endif

// One HTTP exchange. Returns the status code (or a negative HTTPClient error).
int exchange(const char* method, const String& path, const String& payload, String* body) {
  const String url = String(WD_HA_URL) + path;
  // The transports must outlive the HTTPClient: ~HTTPClient may still call
  // stop() on them, so they are declared first and destroyed last.
  WiFiClientSecure tls;
  WiFiClient plain;
  HTTPClient http;
  http.setTimeout(kHttpTimeoutMs);
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setReuse(false);
  bool ok;
  if (url.startsWith("https://")) {
#if defined(WD_HA_TLS_INSECURE) && WD_HA_TLS_INSECURE
    tls.setInsecure();
    tls.setHandshakeTimeout(kHttpTimeoutMs / 1000);  // seconds; default is 120 s
    ok = http.begin(tls, url);
#else
    return -100;  // rejected up front in runCommand()
#endif
  } else {
    ok = http.begin(plain, url);
  }
  if (!ok) return -101;
  http.addHeader("Authorization", "Bearer " WD_HA_TOKEN);
  http.addHeader("Content-Type", "application/json");
  const int code = http.sendRequest(method, payload);
  if (body && code > 0) *body = http.getString();
  http.end();
  return code;
}

constexpr bool tlsRefused() {
#if defined(WD_HA_TLS_INSECURE) && WD_HA_TLS_INSECURE
  return false;
#else
  // Without a pinned CA the ESP32 cannot verify the server: refuse instead of
  // sending the token to whoever answers.
  return WD_HA_URL[0] == 'h' && WD_HA_URL[4] == 's';
#endif
}

// ---- one HA exchange on an already-up link --------------------------------------
// Returns false when the HTTP side failed.
bool doRequest(Cmd cmd, bool background = false) {
  setPhase(HaPhase::Requesting, cmd == Cmd::Toggle ? "SENDING TOGGLE" : "QUERYING STATE");
  int code = 200;
  HaLight light = HaLight::Unknown;
  if (cmd == Cmd::Toggle) {
    // homeassistant.toggle works for lights, switches, fans... any domain. HA
    // answers with the states that changed, usually including ours.
    String body;
    code = exchange("POST", "/api/services/homeassistant/toggle",
                    String("{\"entity_id\":\"") + WD_HA_ENTITY + "\"}", &body);
    if (code >= 200 && code < 300) light = parseState(body);
    // Otherwise give the integration a moment before asking for the state.
    if (light == HaLight::Unknown && code >= 200 && code < 300) vTaskDelay(pdMS_TO_TICKS(500));
  }
  if (code >= 200 && code < 300 && light == HaLight::Unknown) {
    String body;
    const int gc = exchange("GET", String("/api/states/") + WD_HA_ENTITY, "", &body);
    if (gc == 200) {
      light = parseState(body);
    } else if (cmd != Cmd::Toggle) {
      code = gc;  // for a toggle, the toggle itself already succeeded
    }
  }
  // The Claude quota rides along on every refresh. It comes from the quota endpoint,
  // not from HA, so it also works away from home (e.g. on a phone hotspot).
  float qWeek = NAN, q5h = NAN, qWeekReset = NAN, q5hReset = NAN, qUpdated = NAN;
#if WD_QUOTA_CONFIGURED
  if (cmd != Cmd::Toggle) {
    String qbody;
    const int qc = fetchQuota(&qbody);
    if (qc == 200) {
      qWeek = numberAfter(qbody, "week_pct");
      q5h = numberAfter(qbody, "five_hour_pct");
      qWeekReset = numberAfter(qbody, "week_resets_at");
      q5hReset = numberAfter(qbody, "five_hour_resets_at");
      qUpdated = numberAfter(qbody, "updated_at");
    }
    LOGI("HA", "quota endpoint -> http %d", qc);
  }
#endif
  const bool ok = code >= 200 && code < 300;
  LOGI("HA", "%s -> http %d, state %d", cmd == Cmd::Toggle ? "toggle" : "refresh", code, static_cast<int>(light));
  char msg[24];
  if (ok) {
    snprintf(msg, sizeof(msg), "%s", light == HaLight::On ? "LIGHTS ON" : light == HaLight::Off ? "LIGHTS OFF" : "ACK");
  } else if (code == 401) {
    snprintf(msg, sizeof(msg), "BAD TOKEN");
  } else if (code == 404) {
    snprintf(msg, sizeof(msg), "NO SUCH ENTITY");
  } else if (code < 0) {
    snprintf(msg, sizeof(msg), "HA UNREACHABLE");
  } else {
    snprintf(msg, sizeof(msg), "HTTP %d", code);
  }
  const int rssi = WiFi.RSSI();
  mutate([&](HaStatus& s) {
    s.httpCode = code;
    s.rssi = rssi;
    if (ok) {
      s.light = light;
      s.lastOkMs = millis();
    }
    if (!isnan(qWeek)) {  // independent of HA being reachable
      s.quotaWeek = qWeek;
      s.quota5h = isnan(q5h) ? -1 : q5h;
      s.quotaWeekReset = isnan(qWeekReset) ? 0 : static_cast<uint32_t>(qWeekReset);
      s.quota5hReset = isnan(q5hReset) ? 0 : static_cast<uint32_t>(q5hReset);
      s.quotaUpdated = isnan(qUpdated) ? 0 : static_cast<uint32_t>(qUpdated);
      ++s.quotaSeq;
    }
    s.phase = ok ? HaPhase::Done : HaPhase::Error;
    s.background = background;
    strncpy(s.msg, msg, sizeof(s.msg) - 1);
    s.msg[sizeof(s.msg) - 1] = '\0';
    ++s.seq;
  });
  return ok;
}

// ---- link management -----------------------------------------------------------
constexpr uint32_t kLinkIdleMs = 5UL * 60 * 1000;  // drop the link after 5 min unused
constexpr uint32_t kPollMs = 30000;                // refresh state while linked

bool gLinked = false;        // worker-owned
uint32_t gLastUseMs = 0;     // last user command
uint32_t gLastPollMs = 0;

void setLinked(bool on) {
  gLinked = on;
  mutate([&](HaStatus& s) {
    s.linked = on;
    if (!on) s.rssi = 0;
  });
}

void finish(HaPhase p, const char* msg) {
  setPhase(p, msg);
  mutate([](HaStatus& s) {
    s.background = false;
    ++s.seq;
  });
}

// Sets the system clock (UTC) from NTP when it holds no real date, so TLS
// date checks and the quota countdowns work even after the RTC lost power.
// Leaves TZ alone (configTime() would reset it). Main copies it to the RTC.
void syncClock() {
  constexpr time_t kSane = 1735689600;  // 2025-01-01
  if (time(nullptr) > kSane) return;
  if (!esp_sntp_enabled()) {
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.cloudflare.com");
    esp_sntp_init();
  }
  const uint32_t t0 = millis();
  while (time(nullptr) <= kSane && millis() - t0 < 5000) delay(100);
  esp_sntp_stop();
  if (time(nullptr) > kSane) {
    LOGI("HA", "clock set by NTP in %lu ms", static_cast<unsigned long>(millis() - t0));
    mutate([](HaStatus& s) { ++s.clockSeq; });
  } else {
    LOGW("HA", "NTP: no answer");
  }
}

void linkUp() {
  if (gLinked) return;
  if (tlsRefused()) {
    LOGE("HA", "https needs WD_HA_TLS_INSECURE (or a CA); refusing");
    return finish(HaPhase::Error, "HTTPS: SEE SECRETS");
  }
  if (!connectWifi()) {
    radioOff();
    if (gCancelled) return finish(HaPhase::Idle, "LINK CANCELLED");
    return finish(HaPhase::Error, "NO WIFI");
  }
  setLinked(true);
  syncClock();
  gLastPollMs = millis();
  doRequest(Cmd::Refresh);
}

void linkDown(const char* why) {
  if (!gLinked) return;
  radioOff();
  setLinked(false);
  LOGI("HA", "link down: %s", why);
  finish(HaPhase::Idle, why);
}

void runCommand(Cmd cmd) {
  gLastUseMs = millis();
  switch (cmd) {
    case Cmd::Connect: linkUp(); break;
    case Cmd::Disconnect: linkDown("UNLINKED"); break;
    case Cmd::Toggle:
    case Cmd::Refresh:
      if (!gLinked) return finish(HaPhase::Error, "LINK FIRST");
      if (WiFi.status() != WL_CONNECTED) {
        linkDown("LINK LOST");
        return;
      }
      gLastPollMs = millis();
      doRequest(cmd);
      break;
  }
}

void worker(void*) {
  for (;;) {
    Cmd cmd;
    // Sleep forever while unlinked; wake once a second while linked.
    const TickType_t wait = gLinked ? pdMS_TO_TICKS(1000) : portMAX_DELAY;
    if (xQueueReceive(gQueue, &cmd, wait) == pdTRUE) {
      gBusy = true;
      runCommand(cmd);
      if (cmd == Cmd::Toggle) gToggleQueued = false;
      if (cmd == Cmd::Connect) gConnectQueued = false;
      gBusy = uxQueueMessagesWaiting(gQueue) > 0;
      continue;
    }
    if (!gLinked) continue;
    const uint32_t now = millis();
    if (WiFi.status() != WL_CONNECTED) {
      linkDown("LINK LOST");
    } else if (now - gLastUseMs > kLinkIdleMs) {
      linkDown("IDLE: UNLINKED");
    } else if (now - gLastPollMs > kPollMs) {
      gLastPollMs = now;
      doRequest(Cmd::Refresh, /*background=*/true);
    }
  }
}

bool enqueue(Cmd cmd) {
  if (!gQueue || !WD_HA_CONFIGURED) return false;
  // One pending toggle at most: a second tap would just undo the first.
  if (cmd == Cmd::Toggle) {
    if (gToggleQueued) return false;
    gToggleQueued = true;
  }
  if (cmd == Cmd::Connect) {
    if (gConnectQueued) return false;
    gConnectQueued = true;
  }
  if (xQueueSend(gQueue, &cmd, 0) != pdTRUE) {
    if (cmd == Cmd::Toggle) gToggleQueued = false;
    if (cmd == Cmd::Connect) gConnectQueued = false;
    return false;
  }
  gBusy = true;
  return true;
}

}  // namespace

bool HomeAssistant::begin() {
  if (!WD_HA_CONFIGURED) {
    LOGW("HA", "no include/secrets.h: Home Assistant disabled");
    setPhase(HaPhase::Error, "NO CONFIG");
    return false;
  }
  gQueue = xQueueCreate(4, sizeof(Cmd));
  // TLS handshakes need a deep stack. Idle priority: verifying the quota endpoint's
  // ECDSA certificate chain is seconds of software bignum maths, and at any
  // higher priority it starves IDLE0 and the task watchdog reboots the watch.
  // The Wi-Fi/lwIP tasks keep their own, higher priorities.
  if (!gQueue ||
      xTaskCreatePinnedToCore(worker, "ha", 12288, nullptr, tskIDLE_PRIORITY, nullptr, 0) != pdPASS) {
    LOGE("HA", "worker task create failed");
    gQueue = nullptr;
    setPhase(HaPhase::Error, "NO MEMORY");
    return false;
  }
  LOGI("HA", "ready, entity %s at %s", WD_HA_ENTITY, WD_HA_URL);
  return true;
}

bool HomeAssistant::configured() const { return WD_HA_CONFIGURED; }
const char* HomeAssistant::label() const { return WD_HA_LABEL; }
const char* HomeAssistant::entity() const { return WD_HA_ENTITY; }
bool HomeAssistant::requestConnect() { return enqueue(Cmd::Connect); }
bool HomeAssistant::requestDisconnect() { return enqueue(Cmd::Disconnect); }
bool HomeAssistant::requestToggle() { return enqueue(Cmd::Toggle); }
bool HomeAssistant::requestRefresh() { return enqueue(Cmd::Refresh); }
bool HomeAssistant::busy() const { return gBusy; }

HaStatus HomeAssistant::status() const {
  portENTER_CRITICAL(&gLock);
  HaStatus s = gStatus;
  portEXIT_CRITICAL(&gLock);
  return s;
}

}  // namespace net
