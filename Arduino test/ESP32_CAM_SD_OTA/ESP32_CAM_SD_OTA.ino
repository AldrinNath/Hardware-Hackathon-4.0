/*
  ESP32-CAM (AI-Thinker) + RHYX-M21-45 / GC2145
  Live stream + snapshots + save photos to microSD + timelapse + OTA
  ------------------------------------------------------------------
  Arduino IDE settings:
    Board:            AI Thinker ESP32-CAM
    Partition scheme: Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)   <-- keep this!

  Upload: Tools > Port > Network ports > "esp32cam at 192.168.x.x" > Upload

  Web page: http://<IP>/  or  http://esp32cam.local/
    /                   control page (stream from port 81)
    :81/stream          MJPEG live stream
    /capture            JPEG snapshot in the browser (not saved)
    /save               take a photo and save it to the SD card
    /save?flash=1       same, with the flash LED on
    /photos             list of saved photos (click to view)
    /photo?f=NAME.jpg   view one saved photo
    /timelapse?s=10     save a photo every 10 s   (/timelapse?s=0 = off)
    /flash?on=1 | 0     flash LED

  SD card: microSD, FAT32 (32 GB or smaller works best). Photos go to /photos/.
  The card runs in 1-bit mode so GPIO4 stays free for the flash LED.

  Fix vs previous version: the stream now runs on its own server (port 81), so
  snapshot / flash / save no longer get blocked while the stream is open.
*/

#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include "esp_camera.h"
#include "esp_http_server.h"
#include "img_converters.h"
#include "FS.h"
#include "SD_MMC.h"
#include "time.h"

// ---------- EDIT THESE ----------
const char *WIFI_SSID     = "Aldrin's S25";
const char *WIFI_PASSWORD = "12345677";
const char *HOSTNAME      = "esp32cam";
const char *OTA_PASSWORD  = "changeme";
const int   JPEG_QUALITY  = 85;               // 1-100
const long  TZ_OFFSET_SEC = 19800;            // IST = UTC+5:30 (for photo file names)
// --------------------------------

// AI-Thinker pin map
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
#define RED_LED_PIN     33   // active LOW

httpd_handle_t webServer = NULL;     // port 80: page, capture, save, photos, flash
httpd_handle_t streamServer = NULL;  // port 81: stream only
volatile bool otaRunning = false;
bool sdOK = false;
SemaphoreHandle_t sdMutex;           // only one task writes/reads the SD at a time
uint32_t photoCounter = 0;           // used for names if the clock isn't synced
unsigned long timelapseMs = 0, lastTimelapse = 0;

// ================= Camera =================
bool initCamera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;  c.ledc_timer = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM; c.pin_d1 = Y3_GPIO_NUM; c.pin_d2 = Y4_GPIO_NUM; c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM; c.pin_d5 = Y7_GPIO_NUM; c.pin_d6 = Y8_GPIO_NUM; c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM; c.pin_pclk = PCLK_GPIO_NUM;
  c.pin_vsync = VSYNC_GPIO_NUM; c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM; c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM; c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_RGB565;          // GC2145: no hardware JPEG
  c.frame_size   = FRAMESIZE_QVGA;            // 320x240; try FRAMESIZE_VGA
  c.grab_mode    = CAMERA_GRAB_LATEST;
  c.fb_location  = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  c.fb_count     = psramFound() ? 2 : 1;
  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) { Serial.printf("Camera init failed: 0x%x\n", err); return false; }
  Serial.printf("Camera OK, sensor PID 0x%04X\n", esp_camera_sensor_get()->id.PID);
  return true;
}

// Grab a frame as JPEG. Caller must call releaseJpeg().
bool grabJpeg(uint8_t **jpg, size_t *len, bool *mustFree, camera_fb_t **fbOut) {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) return false;
  if (fb->format == PIXFORMAT_JPEG) {
    *jpg = fb->buf; *len = fb->len; *mustFree = false; *fbOut = fb;
    return true;
  }
  bool ok = frame2jpg(fb, JPEG_QUALITY, jpg, len);
  esp_camera_fb_return(fb);
  *fbOut = NULL; *mustFree = true;
  return ok;
}
void releaseJpeg(uint8_t *jpg, bool mustFree, camera_fb_t *fb) {
  if (fb) esp_camera_fb_return(fb);
  if (mustFree && jpg) free(jpg);
}

// ================= SD card =================
bool initSD() {
  // 1-bit mode: uses GPIO 2, 14, 15 only -> GPIO4 (flash LED) stays free
  if (!SD_MMC.begin("/sdcard", true)) { Serial.println("SD: mount failed / no card"); return false; }
  if (SD_MMC.cardType() == CARD_NONE) { Serial.println("SD: no card"); return false; }
  Serial.printf("SD: %llu MB card, %llu MB used\n",
                SD_MMC.cardSize() / (1024 * 1024), SD_MMC.usedBytes() / (1024 * 1024));
  if (!SD_MMC.exists("/photos")) SD_MMC.mkdir("/photos");
  // continue numbering after existing IMG_xxxxx files
  File dir = SD_MMC.open("/photos");
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    uint32_t n;
    if (sscanf(f.name(), "IMG_%u", &n) == 1 && n >= photoCounter) photoCounter = n + 1;
  }
  return true;
}

// Build a file name: date/time if the clock is synced, else a counter
String newPhotoName() {
  struct tm t;
  char name[48];
  if (getLocalTime(&t, 10)) {
    strftime(name, sizeof(name), "/photos/%Y-%m-%d_%H-%M-%S.jpg", &t);
    if (!SD_MMC.exists(name)) return String(name);
  }
  snprintf(name, sizeof(name), "/photos/IMG_%05u.jpg", photoCounter++);
  return String(name);
}

// Take a photo and write it to the SD card. Returns file name or "" on failure.
String savePhoto(bool useFlash) {
  if (!sdOK || otaRunning) return "";
  if (useFlash) { digitalWrite(FLASH_LED_PIN, HIGH); delay(150); }
  // throw away one frame so the saved one is taken with the flash on / fresh
  camera_fb_t *old = esp_camera_fb_get(); if (old) esp_camera_fb_return(old);
  uint8_t *jpg; size_t len; bool mustFree; camera_fb_t *fb;
  bool ok = grabJpeg(&jpg, &len, &mustFree, &fb);
  if (useFlash) digitalWrite(FLASH_LED_PIN, LOW);
  if (!ok) { Serial.println("Save: capture failed"); return ""; }

  String path = "";
  if (xSemaphoreTake(sdMutex, pdMS_TO_TICKS(3000))) {
    path = newPhotoName();
    File f = SD_MMC.open(path, FILE_WRITE);
    if (f && f.write(jpg, len) == len) {
      Serial.printf("Saved %s (%u bytes)\n", path.c_str(), len);
    } else {
      Serial.println("Save: write failed");
      path = "";
    }
    if (f) f.close();
    xSemaphoreGive(sdMutex);
  }
  releaseJpeg(jpg, mustFree, fb);
  return path;
}

// ================= Web pages =================
static const char INDEX_HTML[] = R"rawliteral(
<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-CAM</title>
<style>body{font-family:sans-serif;background:#111;color:#eee;text-align:center;margin:0;padding:16px}
img{max-width:100%;width:640px;image-rendering:pixelated;border:1px solid #444}
button,input{margin:5px;padding:8px 14px;font-size:15px}#msg{min-height:1.4em;color:#8f8}</style></head><body>
<h2>ESP32-CAM (GC2145)</h2>
<img id="s"><br>
<button onclick="window.open('/capture')">Snapshot</button>
<button onclick="save(0)">Save to SD</button>
<button onclick="save(1)">Save with flash</button>
<button onclick="location='/photos'">Saved photos</button><br>
<button onclick="cmd('/flash?on=1')">Flash on</button>
<button onclick="cmd('/flash?on=0')">Flash off</button>
Timelapse every <input id="tl" type="number" min="0" value="0" style="width:60px"> s
<button onclick="cmd('/timelapse?s='+document.getElementById('tl').value)">Set</button>
<div id="msg"></div>
<script>
document.getElementById('s').src='http://'+location.hostname+':81/stream';
function cmd(u){fetch(u).then(r=>r.text()).then(t=>msg.textContent=t).catch(e=>msg.textContent='error')}
function save(f){msg.textContent='saving...';cmd('/save?flash='+f)}
</script></body></html>)rawliteral";

static esp_err_t indexHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t captureHandler(httpd_req_t *req) {
  uint8_t *jpg; size_t len; bool mustFree; camera_fb_t *fb;
  if (!grabJpeg(&jpg, &len, &mustFree, &fb)) { httpd_resp_send_500(req); return ESP_FAIL; }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
  esp_err_t res = httpd_resp_send(req, (const char *)jpg, len);
  releaseJpeg(jpg, mustFree, fb);
  return res;
}

// read ?key=value from the URL
bool getParam(httpd_req_t *req, const char *key, char *val, size_t n) {
  char q[96];
  return httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
         httpd_query_key_value(q, key, val, n) == ESP_OK;
}

static esp_err_t saveHandler(httpd_req_t *req) {
  char v[4] = "0";
  getParam(req, "flash", v, sizeof(v));
  if (!sdOK) return httpd_resp_send(req, "No SD card", HTTPD_RESP_USE_STRLEN);
  String p = savePhoto(v[0] == '1');
  String msg = p.length() ? "Saved " + p : String("Save failed");
  return httpd_resp_send(req, msg.c_str(), HTTPD_RESP_USE_STRLEN);
}

static esp_err_t flashHandler(httpd_req_t *req) {
  char v[4] = "0";
  getParam(req, "on", v, sizeof(v));
  bool on = (v[0] == '1');
  digitalWrite(FLASH_LED_PIN, on);
  return httpd_resp_send(req, on ? "Flash on" : "Flash off", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t timelapseHandler(httpd_req_t *req) {
  char v[8] = "0";
  getParam(req, "s", v, sizeof(v));
  long s = atol(v);
  if (s > 0 && s < 2) s = 2;                     // a JPEG + SD write takes ~0.5-1 s
  timelapseMs = s * 1000UL;
  lastTimelapse = millis();
  String msg = s ? "Timelapse: every " + String(s) + " s" : String("Timelapse off");
  if (s && !sdOK) msg += " (but no SD card!)";
  return httpd_resp_send(req, msg.c_str(), HTTPD_RESP_USE_STRLEN);
}

static esp_err_t photosHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  httpd_resp_sendstr_chunk(req,
    "<!doctype html><meta name=viewport content='width=device-width'>"
    "<body style='font-family:sans-serif;background:#111;color:#eee'>"
    "<a href='/' style='color:#8cf'>&larr; back</a><h3>Saved photos</h3>");
  if (!sdOK) {
    httpd_resp_sendstr_chunk(req, "No SD card.");
  } else if (xSemaphoreTake(sdMutex, pdMS_TO_TICKS(3000))) {
    File dir = SD_MMC.open("/photos");
    int count = 0;
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      char line[160];
      snprintf(line, sizeof(line), "<a style='color:#8cf' href='/photo?f=%s'>%s</a> (%u KB)<br>",
               f.name(), f.name(), (unsigned)(f.size() / 1024));
      httpd_resp_sendstr_chunk(req, line);
      count++;
    }
    xSemaphoreGive(sdMutex);
    char tail[96];
    snprintf(tail, sizeof(tail), "<p>%d photo(s). Card: %llu / %llu MB used</p>", count,
             SD_MMC.usedBytes() / (1024 * 1024), SD_MMC.totalBytes() / (1024 * 1024));
    httpd_resp_sendstr_chunk(req, tail);
  }
  return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t photoHandler(httpd_req_t *req) {
  char name[64];
  if (!sdOK || !getParam(req, "f", name, sizeof(name)) || strstr(name, "..") || strchr(name, '/')) {
    httpd_resp_send_404(req); return ESP_FAIL;
  }
  String path = String("/photos/") + name;
  if (!xSemaphoreTake(sdMutex, pdMS_TO_TICKS(3000))) { httpd_resp_send_500(req); return ESP_FAIL; }
  File f = SD_MMC.open(path);
  if (!f) { xSemaphoreGive(sdMutex); httpd_resp_send_404(req); return ESP_FAIL; }
  httpd_resp_set_type(req, "image/jpeg");
  static uint8_t buf[4096];
  size_t n;
  while ((n = f.read(buf, sizeof(buf))) > 0) {
    if (httpd_resp_send_chunk(req, (const char *)buf, n) != ESP_OK) break;
  }
  f.close();
  xSemaphoreGive(sdMutex);
  return httpd_resp_send_chunk(req, NULL, 0);
}

#define BOUNDARY "frame"
static esp_err_t streamHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=" BOUNDARY);
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  char part[80];
  while (!otaRunning) {
    uint8_t *jpg; size_t len; bool mustFree; camera_fb_t *fb;
    if (!grabJpeg(&jpg, &len, &mustFree, &fb)) { delay(10); continue; }
    int hl = snprintf(part, sizeof(part),
               "\r\n--" BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n", len);
    esp_err_t res = httpd_resp_send_chunk(req, part, hl);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char *)jpg, len);
    releaseJpeg(jpg, mustFree, fb);
    if (res != ESP_OK) break;
  }
  return ESP_OK;
}

void startServers() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.max_uri_handlers = 10;
  cfg.stack_size = 8192;
  if (httpd_start(&webServer, &cfg) == ESP_OK) {
    httpd_uri_t h[] = {
      {"/",          HTTP_GET, indexHandler,     NULL},
      {"/capture",   HTTP_GET, captureHandler,   NULL},
      {"/save",      HTTP_GET, saveHandler,      NULL},
      {"/flash",     HTTP_GET, flashHandler,     NULL},
      {"/timelapse", HTTP_GET, timelapseHandler, NULL},
      {"/photos",    HTTP_GET, photosHandler,    NULL},
      {"/photo",     HTTP_GET, photoHandler,     NULL},
    };
    for (auto &u : h) httpd_register_uri_handler(webServer, &u);
  }
  // second server just for the never-ending stream
  cfg.server_port = 81;
  cfg.ctrl_port   = 32769;
  if (httpd_start(&streamServer, &cfg) == ESP_OK) {
    httpd_uri_t s = {"/stream", HTTP_GET, streamHandler, NULL};
    httpd_register_uri_handler(streamServer, &s);
  }
}

// ================= OTA =================
void setupOTA() {
  ArduinoOTA.setHostname(HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA
    .onStart([]() {
      otaRunning = true;
      timelapseMs = 0;
      digitalWrite(FLASH_LED_PIN, LOW);
      if (sdOK) SD_MMC.end();          // don't leave the card mid-write during the update
      Serial.println("\nOTA update starting...");
    })
    .onProgress([](unsigned int done, unsigned int total) {
      static int last = -1;
      int pct = done * 100 / total;
      if (pct / 10 != last) { last = pct / 10; Serial.printf("OTA %d%%\n", pct); }
      digitalWrite(RED_LED_PIN, (pct / 2) % 2);
    })
    .onEnd([]() { Serial.println("OTA done, rebooting"); })
    .onError([](ota_error_t e) {
      Serial.printf("OTA error %u, restarting\n", e);
      delay(500);
      ESP.restart();                    // clean restart (SD was unmounted)
    });
  ArduinoOTA.begin();
}

// ================= Main =================
void setup() {
  Serial.begin(115200);
  pinMode(RED_LED_PIN, OUTPUT); digitalWrite(RED_LED_PIN, HIGH);
  Serial.println("\n=== ESP32-CAM SD + OTA ===");

  sdMutex = xSemaphoreCreateMutex();
  bool camOK = initCamera();
  sdOK = initSD();
  pinMode(FLASH_LED_PIN, OUTPUT); digitalWrite(FLASH_LED_PIN, LOW);   // after SD init

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setHostname(HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to Wi-Fi");
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(300); Serial.print(".");
    if (millis() - t0 > 20000) { Serial.println("\nWi-Fi failed, restarting"); ESP.restart(); }
  }
  Serial.printf("\nConnected. IP: %s\n", WiFi.localIP().toString().c_str());

  configTime(TZ_OFFSET_SEC, 0, "pool.ntp.org", "time.google.com");  // for photo names
  setupOTA();
  if (camOK) startServers();
  Serial.printf("Open http://%s/  or  http://%s.local/\n",
                WiFi.localIP().toString().c_str(), HOSTNAME);
  digitalWrite(RED_LED_PIN, LOW);   // ready
}

void loop() {
  ArduinoOTA.handle();

  if (timelapseMs && !otaRunning && millis() - lastTimelapse >= timelapseMs) {
    lastTimelapse = millis();
    savePhoto(false);
  }

  if (WiFi.status() != WL_CONNECTED) {
    static unsigned long lastTry = 0;
    if (millis() - lastTry > 10000) { lastTry = millis(); WiFi.reconnect(); }
  }
  delay(2);
}
