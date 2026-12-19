/*
  ESP32-CAM (AI-Thinker) + RHYX-M21-45 / GC2145
  Live stream + snapshot web page + OTA (wireless) uploads
  ---------------------------------------------------------
  Arduino IDE settings:
    Board:            AI Thinker ESP32-CAM
    Partition scheme: Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)   <-- REQUIRED for OTA

  First time: Export Compiled Binary and flash the .merged.bin through the Glyph
  bridge with esptool (as before). After that, upload wirelessly:
    Tools > Port > Network ports > "esp32cam at 192.168.x.x"  ->  Upload

  Web page:  http://<IP>/  or  http://esp32cam.local/
    /         page with live stream
    /stream   MJPEG stream (open in browser / VLC)
    /capture  single JPEG snapshot
    /flash?on=1  /flash?on=0   flash LED

  IMPORTANT: every sketch you upload later must also contain the OTA code
  (setupOTA() + ArduinoOTA.handle()), or you lose wireless upload and need the
  Glyph bridge again.
*/

#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include "esp_camera.h"
#include "esp_http_server.h"
#include "img_converters.h"

// ---------- EDIT THESE ----------
const char *WIFI_SSID     = "Nothing Phone (2a)_1694";
const char *WIFI_PASSWORD = "nevergonnagiveyouup";
const char *HOSTNAME      = "esp32cam";       // -> esp32cam.local
const char *OTA_PASSWORD  = "changeme";       // asked by Arduino IDE on upload
const int   JPEG_QUALITY  = 80;               // 1-100 (software JPEG for GC2145)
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

httpd_handle_t server = NULL;
volatile bool otaRunning = false;

// ---------------- Camera ----------------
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
  c.frame_size   = FRAMESIZE_QVGA;            // 320x240; try FRAMESIZE_VGA later
  c.grab_mode    = CAMERA_GRAB_LATEST;
  c.fb_location  = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  c.fb_count     = psramFound() ? 2 : 1;

  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    return false;
  }
  sensor_t *s = esp_camera_sensor_get();
  Serial.printf("Camera OK, sensor PID 0x%04X\n", s->id.PID);
  return true;
}

// Grab a frame and return it as JPEG (converts in software if needed)
bool grabJpeg(uint8_t **jpg, size_t *len, bool *mustFree, camera_fb_t **fbOut) {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) return false;
  if (fb->format == PIXFORMAT_JPEG) {          // (in case a JPEG sensor is fitted)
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

// ---------------- Web handlers ----------------
static const char INDEX_HTML[] = R"rawliteral(
<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-CAM</title>
<style>body{font-family:sans-serif;background:#111;color:#eee;text-align:center;margin:0;padding:16px}
img{max-width:100%;width:640px;image-rendering:pixelated;border:1px solid #444}
button{margin:6px;padding:8px 16px;font-size:15px}</style></head><body>
<h2>ESP32-CAM (GC2145)</h2>
<img id="s" src="/stream"><br>
<button onclick="window.open('/capture')">Snapshot</button>
<button onclick="fetch('/flash?on=1')">Flash on</button>
<button onclick="fetch('/flash?on=0')">Flash off</button>
</body></html>)rawliteral";

static esp_err_t indexHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t captureHandler(httpd_req_t *req) {
  uint8_t *jpg; size_t len; bool mustFree; camera_fb_t *fb;
  if (!grabJpeg(&jpg, &len, &mustFree, &fb)) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
  esp_err_t res = httpd_resp_send(req, (const char *)jpg, len);
  releaseJpeg(jpg, mustFree, fb);
  return res;
}

#define BOUNDARY "frame"
static esp_err_t streamHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=" BOUNDARY);
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  char part[64];
  while (!otaRunning) {                       // stop streaming while an OTA update runs
    uint8_t *jpg; size_t len; bool mustFree; camera_fb_t *fb;
    if (!grabJpeg(&jpg, &len, &mustFree, &fb)) { delay(10); continue; }
    int hl = snprintf(part, sizeof(part),
                      "\r\n--" BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n", len);
    esp_err_t res = httpd_resp_send_chunk(req, part, hl);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char *)jpg, len);
    releaseJpeg(jpg, mustFree, fb);
    if (res != ESP_OK) break;                 // browser closed the stream
  }
  return ESP_OK;
}

static esp_err_t flashHandler(httpd_req_t *req) {
  char q[16], v[4];
  bool on = false;
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
      httpd_query_key_value(q, "on", v, sizeof(v)) == ESP_OK) on = (v[0] == '1');
  digitalWrite(FLASH_LED_PIN, on);
  return httpd_resp_send(req, on ? "on" : "off", HTTPD_RESP_USE_STRLEN);
}

void startServer() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.max_uri_handlers = 8;
  if (httpd_start(&server, &cfg) != ESP_OK) { Serial.println("HTTP server failed"); return; }
  httpd_uri_t u1 = {"/",        HTTP_GET, indexHandler,   NULL};
  httpd_uri_t u2 = {"/capture", HTTP_GET, captureHandler, NULL};
  httpd_uri_t u3 = {"/stream",  HTTP_GET, streamHandler,  NULL};
  httpd_uri_t u4 = {"/flash",   HTTP_GET, flashHandler,   NULL};
  httpd_register_uri_handler(server, &u1);
  httpd_register_uri_handler(server, &u2);
  httpd_register_uri_handler(server, &u3);
  httpd_register_uri_handler(server, &u4);
}

// ---------------- OTA ----------------
void setupOTA() {
  ArduinoOTA.setHostname(HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA
    .onStart([]() {
      otaRunning = true;
      digitalWrite(FLASH_LED_PIN, LOW);
      Serial.println("\nOTA update starting...");
    })
    .onProgress([](unsigned int done, unsigned int total) {
      static int last = -1;
      int pct = done * 100 / total;
      if (pct / 10 != last) { last = pct / 10; Serial.printf("OTA %d%%\n", pct); }
      digitalWrite(RED_LED_PIN, (pct / 2) % 2);   // red LED flickers during update
    })
    .onEnd([]() { Serial.println("OTA done, rebooting"); })
    .onError([](ota_error_t e) {
      otaRunning = false;
      Serial.printf("OTA error %u\n", e);
    });
  ArduinoOTA.begin();          // also starts mDNS as <HOSTNAME>.local
}

// ---------------- Main ----------------
void setup() {
  Serial.begin(115200);
  pinMode(FLASH_LED_PIN, OUTPUT); digitalWrite(FLASH_LED_PIN, LOW);
  pinMode(RED_LED_PIN, OUTPUT);   digitalWrite(RED_LED_PIN, HIGH);

  Serial.println("\n=== ESP32-CAM OTA stream ===");
  bool camOK = initCamera();      // OTA still starts even if the camera fails

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);           // smoother streaming
  WiFi.setHostname(HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to Wi-Fi");
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(300); Serial.print(".");
    if (millis() - t0 > 20000) { Serial.println("\nWi-Fi failed, restarting"); ESP.restart(); }
  }
  Serial.printf("\nConnected. IP: %s\n", WiFi.localIP().toString().c_str());

  setupOTA();
  if (camOK) startServer();
  Serial.printf("Open http://%s/  or  http://%s.local/\n",
                WiFi.localIP().toString().c_str(), HOSTNAME);
  digitalWrite(RED_LED_PIN, LOW);  // red LED on = ready
}

void loop() {
  ArduinoOTA.handle();             // must run often - keep loop() free of long delays
  if (WiFi.status() != WL_CONNECTED) {
    static unsigned long lastTry = 0;
    if (millis() - lastTry > 10000) { lastTry = millis(); WiFi.reconnect(); }
  }
  delay(2);
}
