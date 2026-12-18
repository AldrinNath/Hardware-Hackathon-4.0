/*
  ESP32-CAM (AI-Thinker) + OV3660  —  standalone Wi-Fi AP camera
  ----------------------------------------------------------------
  Arduino-ESP32 core 3.x (tested against 3.3.x), esp32-camera + esp_http_server.

  Arduino IDE settings:
    Board:            AI Thinker ESP32-CAM
    CPU:              240 MHz
    Partition scheme: Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)   <-- needed for /ota
    PSRAM:            enabled (default for this board)

  Network:   SoftAP, WPA2, 192.168.4.1, DHCP, max 4 stations.
             Defaults below; change at runtime via POST /control + /settings/save + reboot.

  Control server (port 80)
    GET  /                          Web UI (offline, single page)
    GET  /capture?flash=1&size=QXGA JPEG snapshot (size and flash optional, works while streaming)
    GET  /status                    Settings + system status (JSON)
    POST /control                   Set settings, JSON body e.g. {"brightness":1,"vflip":true}
    POST /flash                     {"on":true,"level":40}   (query ?on=1&level=40 also accepted)
    POST /settings/save             Save current settings to NVS
    POST /settings/reset            Erase saved settings (defaults after reboot)
    POST /ota                       Raw firmware .bin as request body
    POST /reboot                    Restart
  Stream server (port 81)
    GET  /stream                    MJPEG (browser, VLC, ffplay, OpenCV)

  Examples:
    curl http://192.168.4.1/status
    curl -o snap.jpg "http://192.168.4.1/capture?size=QXGA&flash=1"
    curl -X POST -d '{"framesize":"VGA","quality":12,"fps":20}' http://192.168.4.1/control
    curl -X POST --data-binary @ESP32_CAM_AP.ino.bin http://192.168.4.1/ota
*/

#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <Update.h>
#include "esp_camera.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "web_ui.h"

// ------------------------- Defaults (overridable, saved in NVS) -------------------------
#define DEFAULT_AP_SSID       "ESP32-CAM"
#define DEFAULT_AP_PASSWORD   "esp32cam123"     // WPA2 needs 8..63 chars
#define DEFAULT_AP_CHANNEL    6
#define AP_MAX_CLIENTS        4

#define DEFAULT_FPS_CAP       20                // 0 = unlimited
#define DEFAULT_FLASH_CAP     60                // % max duty the flash may ever use
#define DEFAULT_FLASH_TIMEOUT 30                // s, auto-off for manually switched flash
#define DEFAULT_FLASH_LEVEL   60                // % used by /capture?flash=1

#define MAX_STREAMS           3                 // concurrent MJPEG clients
#define CAM_XCLK_HZ           20000000

// ------------------------- Pins (AI-Thinker, fixed) -------------------------
#define PWDN_GPIO_NUM   32
#define RESET_GPIO_NUM  -1
#define XCLK_GPIO_NUM    0
#define SIOD_GPIO_NUM   26
#define SIOC_GPIO_NUM   27
#define Y9_GPIO_NUM     35
#define Y8_GPIO_NUM     34
#define Y7_GPIO_NUM     39
#define Y6_GPIO_NUM     36
#define Y5_GPIO_NUM     21
#define Y4_GPIO_NUM     19
#define Y3_GPIO_NUM     18
#define Y2_GPIO_NUM      5
#define VSYNC_GPIO_NUM  25
#define HREF_GPIO_NUM   23
#define PCLK_GPIO_NUM   22

#define FLASH_LED_PIN    4
#define STATUS_LED_PIN  33      // active LOW
#define FLASH_LEDC_CH    7      // channel 7 -> LEDC timer 3; camera XCLK uses channel 0 / timer 0
#define FLASH_PWM_HZ     5000
#define FLASH_PWM_BITS   8

// ------------------------- Persistent config -------------------------
#define CFG_MAGIC 0xCA3660A1u

struct AppCfg {
  uint32_t magic;
  char     ssid[33];
  char     pass[65];
  uint8_t  channel;
  uint8_t  fpsCap;
  uint8_t  flashCap;
  uint8_t  flashLevel;
  uint16_t flashTimeout;
};

struct CamCfg {
  uint32_t magic;
  uint8_t  framesize, quality;
  int8_t   brightness, contrast, saturation, sharpness, ae_level;
  uint8_t  special_effect, wb_mode;
  uint8_t  awb, awb_gain, aec, aec2, agc, bpc, wpc, raw_gma, lenc, hmirror, vflip, dcw;
  uint16_t aec_value;
  uint8_t  agc_gain, gainceiling;
};

typedef void (*JsonPairCb)(const char *key, const char *val, void *ctx);

static AppCfg app;
static CamCfg savedCam;
static bool   haveSavedCam = false;
static Preferences prefs;

// ------------------------- Runtime state -------------------------
static SemaphoreHandle_t camMutex;
static httpd_handle_t    ctrlServer   = nullptr;
static httpd_handle_t    streamServer = nullptr;
static volatile int      activeStreams = 0;
static volatile bool     otaActive     = false;
static volatile uint32_t rebootAt      = 0;
static volatile float    streamFps     = 0;
static volatile uint32_t framesServed  = 0;
static volatile uint32_t captureCount  = 0;
static volatile uint32_t camErrors     = 0;
static uint16_t          sensorPid     = 0;

// flash
static volatile uint8_t  flashLevelNow = 0;   // % actually applied
static volatile bool     flashManualOn = false;
static volatile uint32_t flashOnAtMs   = 0;
static portMUX_TYPE      flashMux = portMUX_INITIALIZER_UNLOCKED;

// ========================================================================
// Frame-size names
// ========================================================================
struct FsName { const char *name; framesize_t fs; };
static const FsName FS_NAMES[] = {
  {"QQVGA", FRAMESIZE_QQVGA}, {"QCIF", FRAMESIZE_QCIF}, {"HQVGA", FRAMESIZE_HQVGA},
  {"240X240", FRAMESIZE_240X240}, {"QVGA", FRAMESIZE_QVGA}, {"CIF", FRAMESIZE_CIF},
  {"HVGA", FRAMESIZE_HVGA}, {"VGA", FRAMESIZE_VGA}, {"SVGA", FRAMESIZE_SVGA},
  {"XGA", FRAMESIZE_XGA}, {"HD", FRAMESIZE_HD}, {"SXGA", FRAMESIZE_SXGA},
  {"UXGA", FRAMESIZE_UXGA}, {"FHD", FRAMESIZE_FHD}, {"QXGA", FRAMESIZE_QXGA},
};

static int parseFramesize(const char *v) {
  if (!v || !*v) return -1;
  if (isdigit((unsigned char)v[0])) {
    int n = atoi(v);
    return (n >= 0 && n <= FRAMESIZE_QXGA) ? n : -1;
  }
  for (auto &f : FS_NAMES) if (strcasecmp(f.name, v) == 0) return f.fs;
  return -1;
}

static const char *framesizeName(int fs) {
  for (auto &f : FS_NAMES) if (f.fs == fs) return f.name;
  return "?";
}

// ========================================================================
// Flash LED
// ========================================================================
static void flashApply(uint8_t pct) {
  if (pct > app.flashCap) pct = app.flashCap;        // duty cap always enforced
  flashLevelNow = pct;
  uint32_t duty = ((1u << FLASH_PWM_BITS) - 1) * pct / 100;
  ledcWrite(FLASH_LED_PIN, duty);
}

static void flashSetManual(bool on, int levelPct) {
  portENTER_CRITICAL(&flashMux);
  flashManualOn = on && levelPct > 0;
  flashOnAtMs   = millis();
  portEXIT_CRITICAL(&flashMux);
  flashApply(flashManualOn ? (uint8_t)levelPct : 0);
}

// ========================================================================
// Camera
// ========================================================================
static void camDefaults(CamCfg &c) {
  memset(&c, 0, sizeof(c));
  c.magic = CFG_MAGIC;
  c.framesize = FRAMESIZE_VGA; c.quality = 12;
  c.brightness = 1; c.contrast = 0; c.saturation = -2; c.sharpness = 0; c.ae_level = 0;
  c.special_effect = 0; c.wb_mode = 0;
  c.awb = 1; c.awb_gain = 1; c.aec = 1; c.aec2 = 0; c.agc = 1;
  c.bpc = 0; c.wpc = 1; c.raw_gma = 1; c.lenc = 1; c.hmirror = 0; c.vflip = 1; c.dcw = 1;
  c.aec_value = 300; c.agc_gain = 0; c.gainceiling = 0;
}

static void camApplyCfg(const CamCfg &c) {
  sensor_t *s = esp_camera_sensor_get();
  if (!s) return;
  s->set_framesize(s, (framesize_t)c.framesize);
  s->set_quality(s, c.quality);
  s->set_brightness(s, c.brightness);
  s->set_contrast(s, c.contrast);
  s->set_saturation(s, c.saturation);
  s->set_sharpness(s, c.sharpness);
  s->set_special_effect(s, c.special_effect);
  s->set_whitebal(s, c.awb);
  s->set_awb_gain(s, c.awb_gain);
  s->set_wb_mode(s, c.wb_mode);
  s->set_exposure_ctrl(s, c.aec);
  s->set_aec2(s, c.aec2);
  s->set_ae_level(s, c.ae_level);
  s->set_aec_value(s, c.aec_value);
  s->set_gain_ctrl(s, c.agc);
  s->set_agc_gain(s, c.agc_gain);
  s->set_gainceiling(s, (gainceiling_t)c.gainceiling);
  s->set_bpc(s, c.bpc);
  s->set_wpc(s, c.wpc);
  s->set_raw_gma(s, c.raw_gma);
  s->set_lenc(s, c.lenc);
  s->set_hmirror(s, c.hmirror);
  s->set_vflip(s, c.vflip);
  s->set_dcw(s, c.dcw);
}

static void camReadCfg(CamCfg &c) {
  sensor_t *s = esp_camera_sensor_get();
  camDefaults(c);
  if (!s) return;
  const camera_status_t &st = s->status;
  c.framesize = st.framesize; c.quality = st.quality;
  c.brightness = st.brightness; c.contrast = st.contrast; c.saturation = st.saturation;
  c.sharpness = st.sharpness; c.ae_level = st.ae_level;
  c.special_effect = st.special_effect; c.wb_mode = st.wb_mode;
  c.awb = st.awb; c.awb_gain = st.awb_gain; c.aec = st.aec; c.aec2 = st.aec2; c.agc = st.agc;
  c.bpc = st.bpc; c.wpc = st.wpc; c.raw_gma = st.raw_gma; c.lenc = st.lenc;
  c.hmirror = st.hmirror; c.vflip = st.vflip; c.dcw = st.dcw;
  c.aec_value = st.aec_value; c.agc_gain = st.agc_gain; c.gainceiling = st.gainceiling;
}

static bool camInit() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;  c.ledc_timer = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM; c.pin_d1 = Y3_GPIO_NUM; c.pin_d2 = Y4_GPIO_NUM; c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM; c.pin_d5 = Y7_GPIO_NUM; c.pin_d6 = Y8_GPIO_NUM; c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM; c.pin_pclk = PCLK_GPIO_NUM;
  c.pin_vsync = VSYNC_GPIO_NUM; c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM; c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM; c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = CAM_XCLK_HZ;
  c.pixel_format = PIXFORMAT_JPEG;
  // Buffers are sized for the largest frame so /capture can switch to QXGA on the fly.
  c.frame_size   = FRAMESIZE_QXGA;
  c.jpeg_quality = 12;
  c.fb_count     = 2;
  c.fb_location  = CAMERA_FB_IN_PSRAM;
  c.grab_mode    = CAMERA_GRAB_LATEST;

  if (!psramFound()) {
    Serial.println("[cam] PSRAM not found - cannot run QXGA buffers");
    return false;
  }
  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) {
    Serial.printf("[cam] init failed 0x%x\n", err);
    return false;
  }
  sensor_t *s = esp_camera_sensor_get();
  sensorPid = s->id.PID;
  Serial.printf("[cam] sensor PID 0x%04x\n", sensorPid);
  if (sensorPid != OV3660_PID) Serial.println("[cam] WARNING: sensor is not an OV3660");

  CamCfg cfg;
  if (haveSavedCam) cfg = savedCam; else camDefaults(cfg);
  camApplyCfg(cfg);
  return true;
}

// Grab the newest frame and copy it into a caller-owned PSRAM buffer, so the
// driver buffer is returned at once and slow clients never starve others.
static bool camGrabCopy(uint8_t **buf, size_t *cap, size_t *len, int discard = 0) {
  if (xSemaphoreTake(camMutex, pdMS_TO_TICKS(3000)) != pdTRUE) return false;
  camera_fb_t *fb = nullptr;
  for (int i = 0; i <= discard; i++) {
    if (fb) esp_camera_fb_return(fb);
    fb = esp_camera_fb_get();
    if (!fb) break;
  }
  bool ok = false;
  if (fb && fb->len > 2 && fb->buf[0] == 0xFF && fb->buf[1] == 0xD8) {
    if (fb->len > *cap) {
      size_t ncap = fb->len + 16 * 1024;
      uint8_t *nb = (uint8_t *)heap_caps_realloc(*buf, ncap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (nb) { *buf = nb; *cap = ncap; }
    }
    if (fb->len <= *cap) {
      memcpy(*buf, fb->buf, fb->len);
      *len = fb->len;
      ok = true;
    }
  }
  if (fb) esp_camera_fb_return(fb);
  xSemaphoreGive(camMutex);
  if (!ok) camErrors++;
  return ok;
}

// ========================================================================
// Config persistence
// ========================================================================
static void appDefaults(AppCfg &a) {
  memset(&a, 0, sizeof(a));
  a.magic = CFG_MAGIC;
  strlcpy(a.ssid, DEFAULT_AP_SSID, sizeof(a.ssid));
  strlcpy(a.pass, DEFAULT_AP_PASSWORD, sizeof(a.pass));
  a.channel = DEFAULT_AP_CHANNEL;
  a.fpsCap = DEFAULT_FPS_CAP;
  a.flashCap = DEFAULT_FLASH_CAP;
  a.flashLevel = DEFAULT_FLASH_LEVEL;
  a.flashTimeout = DEFAULT_FLASH_TIMEOUT;
}

static void loadConfig() {
  appDefaults(app);
  prefs.begin("camcfg", true);
  AppCfg a;
  if (prefs.getBytes("app", &a, sizeof(a)) == sizeof(a) && a.magic == CFG_MAGIC) app = a;
  CamCfg c;
  if (prefs.getBytes("cam", &c, sizeof(c)) == sizeof(c) && c.magic == CFG_MAGIC) {
    savedCam = c; haveSavedCam = true;
  }
  prefs.end();
}

static bool saveConfig() {
  CamCfg c;
  if (xSemaphoreTake(camMutex, pdMS_TO_TICKS(3000)) != pdTRUE) return false;
  camReadCfg(c);
  xSemaphoreGive(camMutex);
  prefs.begin("camcfg", false);
  bool ok = prefs.putBytes("app", &app, sizeof(app)) == sizeof(app) &&
            prefs.putBytes("cam", &c, sizeof(c)) == sizeof(c);
  prefs.end();
  return ok;
}

static void resetConfig() {
  prefs.begin("camcfg", false);
  prefs.clear();
  prefs.end();
}

// ========================================================================
// Settings: one entry point for every key (used by /control)
// ========================================================================
enum { SET_OK = 0, SET_UNKNOWN = -1, SET_INVALID = -2, SET_BUSY = -3 };

static bool parseBool(const char *v, int *out) {
  if (!strcasecmp(v, "true") || !strcmp(v, "1") || !strcasecmp(v, "on"))  { *out = 1; return true; }
  if (!strcasecmp(v, "false") || !strcmp(v, "0") || !strcasecmp(v, "off")) { *out = 0; return true; }
  return false;
}

static bool parseInt(const char *v, int lo, int hi, int *out) {
  char *end;
  long n = strtol(v, &end, 10);
  if (end == v || *end) return false;
  if (n < lo || n > hi) return false;
  *out = (int)n;
  return true;
}

static int applySetting(const char *key, const char *val) {
  int n;
  // ---- application settings ----
  if (!strcmp(key, "fps"))           { if (!parseInt(val, 0, 60, &n)) return SET_INVALID; app.fpsCap = n; return SET_OK; }
  if (!strcmp(key, "flash_cap"))     { if (!parseInt(val, 0, 100, &n)) return SET_INVALID; app.flashCap = n; flashApply(flashLevelNow); return SET_OK; }
  if (!strcmp(key, "flash_level"))   { if (!parseInt(val, 0, 100, &n)) return SET_INVALID; app.flashLevel = n; return SET_OK; }
  if (!strcmp(key, "flash_timeout")) { if (!parseInt(val, 1, 3600, &n)) return SET_INVALID; app.flashTimeout = n; return SET_OK; }
  if (!strcmp(key, "ap_ssid")) {
    size_t l = strlen(val); if (l < 1 || l > 32) return SET_INVALID;
    strlcpy(app.ssid, val, sizeof(app.ssid)); return SET_OK;
  }
  if (!strcmp(key, "ap_password")) {
    size_t l = strlen(val); if (l < 8 || l > 63) return SET_INVALID;
    strlcpy(app.pass, val, sizeof(app.pass)); return SET_OK;
  }
  if (!strcmp(key, "ap_channel"))    { if (!parseInt(val, 1, 13, &n)) return SET_INVALID; app.channel = n; return SET_OK; }

  // ---- sensor settings ----
  if (xSemaphoreTake(camMutex, pdMS_TO_TICKS(3000)) != pdTRUE) return SET_BUSY;
  sensor_t *s = esp_camera_sensor_get();
  int r = SET_UNKNOWN;
#define RANGE(lo, hi, call) do { r = parseInt(val, lo, hi, &n) ? ((call) == 0 ? SET_OK : SET_INVALID) : SET_INVALID; } while (0)
#define BOOL(call)          do { r = parseBool(val, &n)        ? ((call) == 0 ? SET_OK : SET_INVALID) : SET_INVALID; } while (0)
  if (!s) r = SET_BUSY;
  else if (!strcmp(key, "framesize")) {
    n = parseFramesize(val);
    r = (n >= 0 && s->set_framesize(s, (framesize_t)n) == 0) ? SET_OK : SET_INVALID;
  }
  else if (!strcmp(key, "quality"))        RANGE(6, 63, s->set_quality(s, n));
  else if (!strcmp(key, "brightness"))     RANGE(-3, 3, s->set_brightness(s, n));
  else if (!strcmp(key, "contrast"))       RANGE(-3, 3, s->set_contrast(s, n));
  else if (!strcmp(key, "saturation"))     RANGE(-4, 4, s->set_saturation(s, n));
  else if (!strcmp(key, "sharpness"))      RANGE(-3, 3, s->set_sharpness(s, n));
  else if (!strcmp(key, "special_effect")) RANGE(0, 6, s->set_special_effect(s, n));
  else if (!strcmp(key, "wb_mode"))        RANGE(0, 4, s->set_wb_mode(s, n));
  else if (!strcmp(key, "awb"))            BOOL(s->set_whitebal(s, n));
  else if (!strcmp(key, "awb_gain"))       BOOL(s->set_awb_gain(s, n));
  else if (!strcmp(key, "aec"))            BOOL(s->set_exposure_ctrl(s, n));
  else if (!strcmp(key, "aec2"))           BOOL(s->set_aec2(s, n));
  else if (!strcmp(key, "ae_level"))       RANGE(-2, 2, s->set_ae_level(s, n));
  else if (!strcmp(key, "aec_value"))      RANGE(0, 1200, s->set_aec_value(s, n));
  else if (!strcmp(key, "agc"))            BOOL(s->set_gain_ctrl(s, n));
  else if (!strcmp(key, "agc_gain"))       RANGE(0, 30, s->set_agc_gain(s, n));
  else if (!strcmp(key, "gainceiling"))    RANGE(0, 6, s->set_gainceiling(s, (gainceiling_t)n));
  else if (!strcmp(key, "hmirror"))        BOOL(s->set_hmirror(s, n));
  else if (!strcmp(key, "vflip"))          BOOL(s->set_vflip(s, n));
  else if (!strcmp(key, "bpc"))            BOOL(s->set_bpc(s, n));
  else if (!strcmp(key, "wpc"))            BOOL(s->set_wpc(s, n));
  else if (!strcmp(key, "raw_gma"))        BOOL(s->set_raw_gma(s, n));
  else if (!strcmp(key, "lenc"))           BOOL(s->set_lenc(s, n));
  else if (!strcmp(key, "dcw"))            BOOL(s->set_dcw(s, n));
#undef RANGE
#undef BOOL
  xSemaphoreGive(camMutex);
  return r;
}

// ========================================================================
// Tiny flat-JSON reader: {"key": value, ...}  (strings, numbers, true/false)
// ========================================================================

static bool jsonForEach(const char *js, JsonPairCb cb, void *ctx) {
  const char *p = strchr(js, '{');
  if (!p) return false;
  p++;
  char key[32], val[72];
  while (true) {
    while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
    if (*p == '}') return true;
    if (*p != '"') return false;
    p++;
    size_t k = 0;
    while (*p && *p != '"') { if (k < sizeof(key) - 1) key[k++] = *p; p++; }
    if (*p != '"') return false;
    key[k] = 0; p++;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p != ':') return false;
    p++;
    while (*p && isspace((unsigned char)*p)) p++;
    size_t v = 0;
    if (*p == '"') {
      p++;
      while (*p && *p != '"') {
        if (*p == '\\' && p[1]) p++;
        if (v < sizeof(val) - 1) val[v++] = *p;
        p++;
      }
      if (*p != '"') return false;
      p++;
    } else {
      while (*p && *p != ',' && *p != '}' && !isspace((unsigned char)*p)) {
        if (v < sizeof(val) - 1) val[v++] = *p;
        p++;
      }
    }
    val[v] = 0;
    cb(key, val, ctx);
  }
}

// ========================================================================
// HTTP helpers
// ========================================================================
static void setCommonHeaders(httpd_req_t *req) {
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
}

static esp_err_t sendJson(httpd_req_t *req, const char *json, const char *status = "200 OK") {
  setCommonHeaders(req);
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

// Reads the request body (up to max-1 bytes) into buf, NUL-terminated.
static int readBody(httpd_req_t *req, char *buf, size_t max) {
  size_t total = req->content_len;
  if (total >= max) return -1;
  size_t got = 0;
  while (got < total) {
    int r = httpd_req_recv(req, buf + got, total - got);
    if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (r <= 0) return -1;
    got += r;
  }
  buf[got] = 0;
  return (int)got;
}

static bool queryParam(httpd_req_t *req, const char *key, char *out, size_t outLen) {
  char q[160];
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) return false;
  return httpd_query_key_value(q, key, out, outLen) == ESP_OK;
}

// ========================================================================
// Handlers: control server (port 80)
// ========================================================================
static esp_err_t indexHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t statusHandler(httpd_req_t *req) {
  CamCfg c;
  if (xSemaphoreTake(camMutex, pdMS_TO_TICKS(3000)) != pdTRUE) return sendJson(req, "{\"error\":\"busy\"}", "503 Service Unavailable");
  camReadCfg(c);
  xSemaphoreGive(camMutex);

  char *b = (char *)malloc(2048);
  if (!b) return httpd_resp_send_500(req);
  int n = snprintf(b, 2048,
    "{"
    "\"framesize\":%u,\"framesize_name\":\"%s\",\"quality\":%u,"
    "\"brightness\":%d,\"contrast\":%d,\"saturation\":%d,\"sharpness\":%d,"
    "\"special_effect\":%u,\"wb_mode\":%u,\"awb\":%u,\"awb_gain\":%u,"
    "\"aec\":%u,\"aec2\":%u,\"ae_level\":%d,\"aec_value\":%u,"
    "\"agc\":%u,\"agc_gain\":%u,\"gainceiling\":%u,"
    "\"bpc\":%u,\"wpc\":%u,\"raw_gma\":%u,\"lenc\":%u,\"dcw\":%u,"
    "\"hmirror\":%u,\"vflip\":%u,"
    "\"fps\":%u,\"flash_cap\":%u,\"flash_level\":%u,\"flash_timeout\":%u,"
    "\"ap_ssid\":\"%s\",\"ap_channel\":%u,"
    "\"flash\":{\"on\":%s,\"level\":%u},"
    "\"system\":{\"uptime_s\":%lu,\"free_heap\":%u,\"min_free_heap\":%u,\"free_psram\":%u,"
    "\"clients\":%u,\"streams\":%d,\"stream_fps\":%.1f,\"frames\":%lu,\"captures\":%lu,"
    "\"cam_errors\":%lu,\"sensor_pid\":\"0x%04x\",\"ip\":\"%s\","
    "\"fw\":\"%s %s\"}"
    "}",
    c.framesize, framesizeName(c.framesize), c.quality,
    c.brightness, c.contrast, c.saturation, c.sharpness,
    c.special_effect, c.wb_mode, c.awb, c.awb_gain,
    c.aec, c.aec2, c.ae_level, c.aec_value,
    c.agc, c.agc_gain, c.gainceiling,
    c.bpc, c.wpc, c.raw_gma, c.lenc, c.dcw,
    c.hmirror, c.vflip,
    app.fpsCap, app.flashCap, app.flashLevel, app.flashTimeout,
    app.ssid, app.channel,
    flashLevelNow ? "true" : "false", flashLevelNow,
    (unsigned long)(esp_timer_get_time() / 1000000ULL),
    (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getFreePsram(),
    (unsigned)WiFi.softAPgetStationNum(), activeStreams, streamFps,
    (unsigned long)framesServed, (unsigned long)captureCount, (unsigned long)camErrors,
    sensorPid, WiFi.softAPIP().toString().c_str(),
    __DATE__, __TIME__);
  esp_err_t r = (n > 0 && n < 2048) ? sendJson(req, b) : httpd_resp_send_500(req);
  free(b);
  return r;
}

struct ControlCtx { char *out; size_t outLen; size_t pos; int bad; };

static void controlCb(const char *key, const char *val, void *vctx) {
  ControlCtx *ctx = (ControlCtx *)vctx;
  int r = applySetting(key, val);
  if (r != SET_OK) {
    ctx->bad++;
    const char *why = r == SET_UNKNOWN ? "unknown" : r == SET_BUSY ? "busy" : "invalid";
    int n = snprintf(ctx->out + ctx->pos, ctx->outLen - ctx->pos, "%s\"%s\":\"%s\"",
                     ctx->bad > 1 ? "," : "", key, why);
    if (n > 0 && ctx->pos + n < ctx->outLen) ctx->pos += n;
  }
}

static esp_err_t controlHandler(httpd_req_t *req) {
  char body[768];
  if (readBody(req, body, sizeof(body)) < 0) return sendJson(req, "{\"ok\":false,\"error\":\"body too large or unreadable\"}", "400 Bad Request");
  char errs[384] = {0};
  ControlCtx ctx = {errs, sizeof(errs), 0, 0};
  if (!jsonForEach(body, controlCb, &ctx)) return sendJson(req, "{\"ok\":false,\"error\":\"bad JSON\"}", "400 Bad Request");
  char resp[480];
  if (ctx.bad) snprintf(resp, sizeof(resp), "{\"ok\":false,\"errors\":{%s}}", errs);
  else         strcpy(resp, "{\"ok\":true}");
  return sendJson(req, resp, ctx.bad ? "400 Bad Request" : "200 OK");
}

struct FlashCtx { int on; int level; };
static void flashCb(const char *key, const char *val, void *vctx) {
  FlashCtx *f = (FlashCtx *)vctx; int n;
  if (!strcmp(key, "on") && parseBool(val, &n)) f->on = n;
  else if (!strcmp(key, "level") && parseInt(val, 0, 100, &n)) f->level = n;
}

static esp_err_t flashHandler(httpd_req_t *req) {
  FlashCtx f = {-1, -1};
  char body[128];
  if (req->content_len > 0) {
    if (readBody(req, body, sizeof(body)) < 0) return sendJson(req, "{\"ok\":false}", "400 Bad Request");
    jsonForEach(body, flashCb, &f);
  }
  char v[12]; int n;
  if (queryParam(req, "on", v, sizeof(v)) && parseBool(v, &n)) f.on = n;
  if (queryParam(req, "level", v, sizeof(v)) && parseInt(v, 0, 100, &n)) f.level = n;

  if (f.level >= 0) app.flashLevel = f.level;
  bool on = f.on >= 0 ? f.on : (f.level > 0);
  flashSetManual(on, app.flashLevel);

  char resp[128];
  snprintf(resp, sizeof(resp), "{\"ok\":true,\"on\":%s,\"level\":%u,\"cap\":%u,\"timeout_s\":%u}",
           flashLevelNow ? "true" : "false", flashLevelNow, app.flashCap, app.flashTimeout);
  return sendJson(req, resp);
}

static esp_err_t captureHandler(httpd_req_t *req) {
  if (otaActive) return sendJson(req, "{\"error\":\"ota in progress\"}", "503 Service Unavailable");
  char v[16];
  bool useFlash = false; int n;
  if (queryParam(req, "flash", v, sizeof(v)) && parseBool(v, &n)) useFlash = n;
  int size = -1;
  if (queryParam(req, "size", v, sizeof(v))) {
    size = parseFramesize(v);
    if (size < 0) return sendJson(req, "{\"error\":\"bad size\"}", "400 Bad Request");
  }

  int64_t t0 = esp_timer_get_time();
  uint8_t *buf = nullptr; size_t cap = 0, len = 0;
  bool ok = false;

  if (xSemaphoreTake(camMutex, pdMS_TO_TICKS(5000)) != pdTRUE) return sendJson(req, "{\"error\":\"busy\"}", "503 Service Unavailable");
  sensor_t *s = esp_camera_sensor_get();
  if (!s) { xSemaphoreGive(camMutex); return sendJson(req, "{\"error\":\"camera not initialised\"}", "500 Internal Server Error"); }
  int prevSize = s->status.framesize;
  bool sizeChange = size >= 0 && size != prevSize;
  uint8_t prevFlash = flashLevelNow;

  if (useFlash) { flashApply(app.flashLevel); vTaskDelay(pdMS_TO_TICKS(120)); }
  if (sizeChange) s->set_framesize(s, (framesize_t)size);
  xSemaphoreGive(camMutex);   // camGrabCopy takes the mutex itself; streams are paused only briefly

  // Drop frames exposed before the flash / exposed at the old size.
  int discard = (sizeChange ? 2 : 0) + (useFlash ? 2 : 0);
  for (int attempt = 0; attempt < 3 && !ok; attempt++) ok = camGrabCopy(&buf, &cap, &len, discard);

  if (xSemaphoreTake(camMutex, pdMS_TO_TICKS(5000)) == pdTRUE) {
    if (sizeChange) s->set_framesize(s, (framesize_t)prevSize);
    xSemaphoreGive(camMutex);
  }
  if (useFlash) flashApply(flashManualOn ? prevFlash : 0);

  if (!ok) { free(buf); return sendJson(req, "{\"error\":\"capture failed\"}", "500 Internal Server Error"); }
  captureCount++;

  char hdr[48];
  setCommonHeaders(req);
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
  snprintf(hdr, sizeof(hdr), "%lld", (long long)((esp_timer_get_time() - t0) / 1000));
  httpd_resp_set_hdr(req, "X-Capture-Ms", hdr);
  esp_err_t r = httpd_resp_send(req, (const char *)buf, len);
  free(buf);
  return r;
}

static esp_err_t saveHandler(httpd_req_t *req) {
  return saveConfig() ? sendJson(req, "{\"ok\":true}") : sendJson(req, "{\"ok\":false}", "500 Internal Server Error");
}

static esp_err_t resetHandler(httpd_req_t *req) {
  resetConfig();
  return sendJson(req, "{\"ok\":true,\"note\":\"defaults apply after reboot\"}");
}

static esp_err_t rebootHandler(httpd_req_t *req) {
  rebootAt = millis() + 500;
  return sendJson(req, "{\"ok\":true}");
}

static esp_err_t otaHandler(httpd_req_t *req) {
  if (req->content_len <= 0) return sendJson(req, "{\"ok\":false,\"error\":\"empty body\"}", "400 Bad Request");
  if (otaActive) return sendJson(req, "{\"ok\":false,\"error\":\"busy\"}", "409 Conflict");
  otaActive = true;
  for (int i = 0; i < 40 && activeStreams > 0; i++) vTaskDelay(pdMS_TO_TICKS(50));   // let streams close
  flashApply(0);

  if (!Update.begin(req->content_len, U_FLASH)) {
    otaActive = false;
    return sendJson(req, "{\"ok\":false,\"error\":\"no OTA partition / too big\"}", "500 Internal Server Error");
  }
  const size_t CH = 4096;
  uint8_t *chunk = (uint8_t *)malloc(CH);
  size_t remaining = req->content_len;
  bool ok = chunk != nullptr;
  int timeouts = 0;
  while (ok && remaining > 0) {
    int r = httpd_req_recv(req, (char *)chunk, remaining < CH ? remaining : CH);
    if (r == HTTPD_SOCK_ERR_TIMEOUT) { if (++timeouts > 10) ok = false; continue; }
    if (r <= 0) { ok = false; break; }
    timeouts = 0;
    if (Update.write(chunk, r) != (size_t)r) { ok = false; break; }
    remaining -= r;
  }
  free(chunk);
  if (ok && Update.end(true)) {
    Serial.println("[ota] success, rebooting");
    rebootAt = millis() + 1000;
    return sendJson(req, "{\"ok\":true,\"note\":\"rebooting\"}");
  }
  Update.abort();
  otaActive = false;
  char resp[128];
  snprintf(resp, sizeof(resp), "{\"ok\":false,\"error\":\"%s\"}", Update.errorString());
  return sendJson(req, resp, "500 Internal Server Error");
}

// ========================================================================
// Stream server (port 81): each client gets its own task (async request),
// so several viewers can watch while the httpd task stays free.
// ========================================================================
#define PART_BOUNDARY "123456789000000000000987654321"
static const char *STREAM_CT    = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char *STREAM_PART  = "\r\n--" PART_BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\nX-Timestamp: %lld\r\n\r\n";
static portMUX_TYPE streamMux = portMUX_INITIALIZER_UNLOCKED;

static void streamTask(void *arg) {
  httpd_req_t *req = (httpd_req_t *)arg;
  httpd_resp_set_type(req, STREAM_CT);
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Framerate", "60");

  uint8_t *buf = nullptr; size_t cap = 0, len = 0;
  char part[160];
  int64_t lastFrame = 0, fpsWindow = esp_timer_get_time();
  uint32_t fpsCount = 0;
  int failures = 0;

  while (!otaActive) {
    uint8_t fpsCap = app.fpsCap;
    if (fpsCap) {
      int64_t wait = (1000000LL / fpsCap) - (esp_timer_get_time() - lastFrame);
      if (wait > 1000) { vTaskDelay(pdMS_TO_TICKS(wait / 1000)); continue; }
    }
    lastFrame = esp_timer_get_time();
    if (!camGrabCopy(&buf, &cap, &len)) {
      if (++failures > 50) break;
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    failures = 0;
    int hl = snprintf(part, sizeof(part), STREAM_PART, (unsigned)len, (long long)(lastFrame / 1000));
    if (httpd_resp_send_chunk(req, part, hl) != ESP_OK) break;
    if (httpd_resp_send_chunk(req, (const char *)buf, len) != ESP_OK) break;
    framesServed++;
    fpsCount++;
    int64_t now = esp_timer_get_time();
    if (now - fpsWindow >= 1000000) {
      streamFps = fpsCount * 1e6f / (now - fpsWindow);
      fpsCount = 0; fpsWindow = now;
    }
  }
  heap_caps_free(buf);
  httpd_req_async_handler_complete(req);
  portENTER_CRITICAL(&streamMux);
  activeStreams--;
  portEXIT_CRITICAL(&streamMux);
  if (activeStreams == 0) streamFps = 0;
  vTaskDelete(NULL);
}

static esp_err_t streamHandler(httpd_req_t *req) {
  if (otaActive) { httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA in progress"); return ESP_FAIL; }
  bool full;
  portENTER_CRITICAL(&streamMux);
  full = activeStreams >= MAX_STREAMS;
  if (!full) activeStreams++;
  portEXIT_CRITICAL(&streamMux);
  if (full) {
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_send(req, "Too many stream clients", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
  }
  httpd_req_t *copy = nullptr;
  if (httpd_req_async_handler_begin(req, &copy) != ESP_OK ||
      xTaskCreatePinnedToCore(streamTask, "mjpeg", 6144, copy, 5, nullptr, 1) != pdPASS) {
    if (copy) httpd_req_async_handler_complete(copy);
    portENTER_CRITICAL(&streamMux);
    activeStreams--;
    portEXIT_CRITICAL(&streamMux);
    return ESP_FAIL;
  }
  return ESP_OK;
}

// ========================================================================
// Server startup
// ========================================================================
static void startServers() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port      = 80;
  cfg.ctrl_port        = 32768;
  cfg.max_uri_handlers = 12;
  cfg.stack_size       = 8192;
  cfg.lru_purge_enable = true;
  cfg.recv_wait_timeout = 10;
  cfg.send_wait_timeout = 10;

  const httpd_uri_t uris[] = {
    {"/",               HTTP_GET,  indexHandler,   nullptr},
    {"/status",         HTTP_GET,  statusHandler,  nullptr},
    {"/capture",        HTTP_GET,  captureHandler, nullptr},
    {"/control",        HTTP_POST, controlHandler, nullptr},
    {"/flash",          HTTP_POST, flashHandler,   nullptr},
    {"/settings/save",  HTTP_POST, saveHandler,    nullptr},
    {"/settings/reset", HTTP_POST, resetHandler,   nullptr},
    {"/ota",            HTTP_POST, otaHandler,     nullptr},
    {"/reboot",         HTTP_POST, rebootHandler,  nullptr},
  };
  if (httpd_start(&ctrlServer, &cfg) == ESP_OK) {
    for (auto &u : uris) httpd_register_uri_handler(ctrlServer, &u);
    Serial.println("[http] control server on :80");
  }

  httpd_config_t scfg = HTTPD_DEFAULT_CONFIG();
  scfg.server_port      = 81;
  scfg.ctrl_port        = 32769;
  scfg.max_open_sockets = MAX_STREAMS + 1;
  scfg.lru_purge_enable = false;
  scfg.send_wait_timeout = 5;
  httpd_uri_t streamUri = {"/stream", HTTP_GET, streamHandler, nullptr};
  if (httpd_start(&streamServer, &scfg) == ESP_OK) {
    httpd_register_uri_handler(streamServer, &streamUri);
    Serial.println("[http] stream server on :81");
  }
}

// ========================================================================
// Setup / loop
// ========================================================================
static void startAP() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  if (!WiFi.softAP(app.ssid, app.pass, app.channel, 0, AP_MAX_CLIENTS)) {
    Serial.println("[wifi] softAP failed with saved config, falling back to defaults");
    appDefaults(app);
    WiFi.softAP(app.ssid, app.pass, app.channel, 0, AP_MAX_CLIENTS);
  }
  WiFi.setSleep(false);   // lower latency for streaming
  Serial.printf("[wifi] AP \"%s\" ch %u at %s\n", app.ssid, app.channel, WiFi.softAPIP().toString().c_str());
}

void setup() {
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, LOW);       // on while booting
  ledcAttachChannel(FLASH_LED_PIN, FLASH_PWM_HZ, FLASH_PWM_BITS, FLASH_LEDC_CH);
  ledcWrite(FLASH_LED_PIN, 0);

  Serial.begin(115200);
  Serial.println("\n[boot] ESP32-CAM OV3660 AP camera");

  camMutex = xSemaphoreCreateMutex();
  loadConfig();
  startAP();                                // AP first: up well within 5 s

  if (!camInit()) {
    Serial.println("[boot] camera init failed - UI/API still up, /capture and /stream will fail");
  }
  startServers();
  Serial.printf("[boot] ready. heap %u, psram %u\n", ESP.getFreeHeap(), ESP.getFreePsram());
}

void loop() {
  uint32_t now = millis();

  // Flash auto-off for manually switched flash.
  if (flashManualOn && now - flashOnAtMs > (uint32_t)app.flashTimeout * 1000UL) {
    flashSetManual(false, 0);
    Serial.println("[flash] auto-off");
  }

  // Status LED (active LOW): solid = client connected, slow blink = waiting, fast blink = OTA.
  uint8_t clients = WiFi.softAPgetStationNum();
  bool led;
  if (otaActive)        led = (now / 100) % 2;
  else if (clients > 0) led = true;
  else                  led = (now / 1000) % 2;
  digitalWrite(STATUS_LED_PIN, led ? LOW : HIGH);

  if (rebootAt && (int32_t)(now - rebootAt) >= 0) {
    flashApply(0);
    ESP.restart();
  }
  delay(20);
}
