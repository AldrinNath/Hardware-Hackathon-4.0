/*
  ESP32-CAM (AI-Thinker) + OV3660 — simple Wi-Fi AP camera
  ---------------------------------------------------------
  Board: AI Thinker ESP32-CAM
  Partition scheme: Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)   <-- required for OTA

  1. Join Wi-Fi  "ESP32-CAM"  password "esp32cam123"
  2. Open        http://192.168.4.1          page with live view + resolution menu

  Direct links:
     http://192.168.4.1:81/stream            MJPEG stream (browser, VLC, OpenCV)
     http://192.168.4.1/capture              single JPEG
     http://192.168.4.1/res?size=VGA         change resolution
        sizes: QVGA CIF VGA SVGA XGA HD SXGA UXGA QXGA

  OTA (wireless firmware update) - two ways:
     a) Arduino IDE: Tools > Port > Network ports > "esp32cam at 192.168.4.1" > Upload
        (asks for OTA_PASSWORD below)
     b) Browser: http://192.168.4.1/update  -> choose the .bin -> Upload
        or:  curl.exe --data-binary "@ESP32_CAM_Simple.ino.bin" http://192.168.4.1/update
  Every sketch you upload later must contain this OTA code too, or you need USB again.

  Serial monitor (115200) prints the stream fps every 5 s and any camera errors.
*/

#include <WiFi.h>
#include "esp_camera.h"
#include "esp_http_server.h"
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <Update.h>

const char *AP_SSID     = "ESP32-CAM";
const char *AP_PASSWORD = "esp32cam123";   // at least 8 characters
const char *HOSTNAME     = "esp32cam";      // Arduino IDE shows "esp32cam at 192.168.4.1"
const char *OTA_PASSWORD = "esp32cam";      // asked by Arduino IDE on upload - change it

// AI-Thinker pins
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

httpd_handle_t webServer    = NULL;
httpd_handle_t streamServer = NULL;

volatile uint32_t framesSent = 0;
volatile uint32_t grabFails  = 0;
volatile bool     otaRunning = false;      // stops the stream while firmware is written
volatile uint32_t rebootAt   = 0;

struct Res { const char *name; framesize_t fs; };
const Res RESOLUTIONS[] = {
  {"QVGA", FRAMESIZE_QVGA}, {"CIF", FRAMESIZE_CIF},   {"VGA", FRAMESIZE_VGA},
  {"SVGA", FRAMESIZE_SVGA}, {"XGA", FRAMESIZE_XGA},   {"HD", FRAMESIZE_HD},
  {"SXGA", FRAMESIZE_SXGA}, {"UXGA", FRAMESIZE_UXGA}, {"QXGA", FRAMESIZE_QXGA},
};

// ---------------------------------------------------------------- web page
static const char INDEX_HTML[] = R"rawliteral(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-CAM</title>
<style>
body{margin:0;background:#111;color:#eee;font:16px system-ui,sans-serif;text-align:center}
img{width:100%;max-width:1024px;background:#000;display:block;margin:0 auto}
.bar{padding:10px;display:flex;gap:8px;justify-content:center;flex-wrap:wrap}
select,button,a{font:inherit;padding:8px 12px;border-radius:6px;border:0;background:#333;color:#eee;text-decoration:none}
</style></head><body>
<img id="v">
<div class="bar">
 <select id="r">
  <option>QVGA</option><option>CIF</option><option selected>VGA</option><option>SVGA</option>
  <option>XGA</option><option>HD</option><option>SXGA</option><option>UXGA</option><option>QXGA</option>
 </select>
 <button onclick="go()">Restart stream</button>
 <a href="/capture" target="_blank">Snapshot</a>
 <a href="/update">Firmware update</a>
</div>
<script>
const v=document.getElementById('v'), r=document.getElementById('r');
const url='http://'+location.hostname+':81/stream';
let retry=null;
// Pointing src at a new URL closes the old stream by itself; never set src='' (that fires onerror).
function go(){ clearTimeout(retry); retry=null; v.src=url+'?t='+Date.now(); }
r.onchange=()=>fetch('/res?size='+r.value).then(go);
fetch('/res').then(x=>x.text()).then(t=>{ if(t) r.value=t; });
// Reconnect only if the stream really failed, and only one retry pending at a time.
v.onerror=()=>{ if(!retry) retry=setTimeout(go,2000); };
go();
</script></body></html>)rawliteral";

// ---------------------------------------------------------------- handlers
static esp_err_t indexHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

// GET /res?size=VGA  -> sets resolution;  GET /res -> returns current name
static esp_err_t resHandler(httpd_req_t *req) {
  sensor_t *s = esp_camera_sensor_get();
  if (!s) return httpd_resp_send_500(req);

  char query[32], size[12];
  if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
      httpd_query_key_value(query, "size", size, sizeof(size)) == ESP_OK) {
    for (auto &r : RESOLUTIONS) {
      if (strcasecmp(r.name, size) == 0) {
        s->set_framesize(s, r.fs);
        Serial.printf("Resolution -> %s\n", r.name);
        return httpd_resp_sendstr(req, r.name);
      }
    }
    httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, "unknown size");
  }
  for (auto &r : RESOLUTIONS)
    if (r.fs == s->status.framesize) return httpd_resp_sendstr(req, r.name);
  return httpd_resp_sendstr(req, "");
}

static esp_err_t captureHandler(httpd_req_t *req) {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) { grabFails++; return httpd_resp_send_500(req); }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
  esp_err_t res = httpd_resp_send(req, (const char *)fb->buf, fb->len);
  esp_camera_fb_return(fb);
  return res;
}

#define BOUNDARY "frameboundary"
static esp_err_t streamHandler(httpd_req_t *req) {
  if (!esp_camera_sensor_get()) return httpd_resp_send_500(req);   // camera failed to start
  httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=" BOUNDARY);
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  Serial.println("Stream client connected");

  char part[96];
  while (!otaRunning) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) { grabFails++; delay(10); continue; }

    int hlen = snprintf(part, sizeof(part),
                        "--" BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                        (unsigned)fb->len);
    esp_err_t res = httpd_resp_send_chunk(req, part, hlen);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char *)fb->buf, fb->len);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, "\r\n", 2);
    esp_camera_fb_return(fb);

    if (res != ESP_OK) break;   // client went away
    framesSent++;
  }
  Serial.println("Stream client disconnected");
  return ESP_OK;
}

// ---------------------------------------------------------------- OTA via browser
static const char UPDATE_HTML[] = R"rawliteral(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Firmware update</title>
<style>body{background:#111;color:#eee;font:16px system-ui,sans-serif;padding:20px;max-width:500px;margin:auto}
button,input{font:inherit;margin:8px 0}progress{width:100%}</style></head><body>
<h2>Firmware update</h2>
<p>Choose the <b>.bin</b> file (not the .merged.bin) from Sketch &gt; Export Compiled Binary.</p>
<input type="file" id="f" accept=".bin"><br>
<button onclick="up()">Upload</button>
<progress id="p" value="0" max="100"></progress>
<p id="s"></p><p><a href="/" style="color:#8af">Back to camera</a></p>
<script>
function up(){
 const f=document.getElementById('f').files[0], s=document.getElementById('s');
 if(!f){s.textContent='Choose a file first';return;}
 const x=new XMLHttpRequest();
 x.upload.onprogress=e=>document.getElementById('p').value=e.loaded*100/e.total;
 x.onload=()=>{s.textContent=x.responseText; if(x.status==200) setTimeout(()=>location.href='/',15000);};
 x.onerror=()=>s.textContent='Upload failed (connection lost)';
 s.textContent='Uploading... do not close this page';
 x.open('POST','/update'); x.send(f);
}
</script></body></html>)rawliteral";

static esp_err_t updatePageHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, UPDATE_HTML, HTTPD_RESP_USE_STRLEN);
}

// POST /update  with the raw .bin file as the request body
static esp_err_t updateHandler(httpd_req_t *req) {
  if (req->content_len <= 0) {
    httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, "Empty upload");
  }
  otaRunning = true;
  delay(300);                                 // let the stream loop stop
  Serial.printf("Browser OTA: receiving %d bytes\n", req->content_len);

  if (!Update.begin(req->content_len)) {
    otaRunning = false;
    httpd_resp_set_status(req, "500 Internal Server Error");
    return httpd_resp_sendstr(req, "No OTA space - set partition scheme to Minimal SPIFFS and flash once over USB");
  }

  static uint8_t chunk[4096];
  int remaining = req->content_len, timeouts = 0;
  bool ok = true;
  while (remaining > 0) {
    int n = httpd_req_recv(req, (char *)chunk, remaining < (int)sizeof(chunk) ? remaining : sizeof(chunk));
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 10) continue;
    if (n <= 0 || Update.write(chunk, n) != (size_t)n) { ok = false; break; }
    timeouts = 0;
    remaining -= n;
  }

  if (ok && Update.end(true)) {
    Serial.println("Browser OTA: success, rebooting");
    rebootAt = millis() + 1000;
    return httpd_resp_sendstr(req, "Update OK - rebooting, page reloads in 15 s");
  }
  Update.abort();
  otaRunning = false;
  Serial.printf("Browser OTA failed: %s\n", Update.errorString());
  httpd_resp_set_status(req, "500 Internal Server Error");
  return httpd_resp_sendstr(req, Update.errorString());
}

// ---------------------------------------------------------------- OTA via Arduino IDE
void setupArduinoOTA() {
  MDNS.begin(HOSTNAME);
  ArduinoOTA.setHostname(HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { otaRunning = true; Serial.println("IDE OTA: start"); });
  ArduinoOTA.onEnd([]() { Serial.println("\nIDE OTA: done, rebooting"); });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    static int last = -1;
    int pct = done * 100 / total;
    if (pct / 10 != last) { last = pct / 10; Serial.printf("IDE OTA: %d%%\n", pct); }
  });
  ArduinoOTA.onError([](ota_error_t e) { otaRunning = false; Serial.printf("IDE OTA error %u\n", e); });
  ArduinoOTA.begin();
}

// ---------------------------------------------------------------- setup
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
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size   = FRAMESIZE_QXGA;      // buffers sized for the largest resolution
  c.jpeg_quality = 12;
  c.fb_count     = 2;
  c.fb_location  = CAMERA_FB_IN_PSRAM;
  c.grab_mode    = CAMERA_GRAB_LATEST;

  if (!psramFound()) {
    Serial.println("No PSRAM found - using small single buffer");
    c.frame_size = FRAMESIZE_SVGA;
    c.fb_count = 1;
    c.fb_location = CAMERA_FB_IN_DRAM;
    c.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  }

  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    return false;
  }

  sensor_t *s = esp_camera_sensor_get();
  Serial.printf("Camera sensor PID: 0x%04x\n", s->id.PID);
  s->set_framesize(s, FRAMESIZE_VGA);   // start at 640x480
  // Orientation: the image was upside down AND mirrored (= rotated 180 deg) with vflip=1,
  // so flip both axes relative to that. If it is still wrong, try the other combinations.
  s->set_vflip(s, 0);
  s->set_hmirror(s, 1);
  s->set_brightness(s, 1);
  s->set_saturation(s, -2);
  return true;
}

void startServers() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port = 80;
  cfg.stack_size  = 8192;          // room for the firmware upload handler
  httpd_uri_t indexUri   = {"/",        HTTP_GET, indexHandler,   NULL};
  httpd_uri_t resUri     = {"/res",     HTTP_GET, resHandler,     NULL};
  httpd_uri_t captureUri = {"/capture", HTTP_GET, captureHandler, NULL};
  httpd_uri_t updPageUri = {"/update",  HTTP_GET,  updatePageHandler, NULL};
  httpd_uri_t updateUri  = {"/update",  HTTP_POST, updateHandler,     NULL};
  if (httpd_start(&webServer, &cfg) == ESP_OK) {
    httpd_register_uri_handler(webServer, &indexUri);
    httpd_register_uri_handler(webServer, &resUri);
    httpd_register_uri_handler(webServer, &captureUri);
    httpd_register_uri_handler(webServer, &updPageUri);
    httpd_register_uri_handler(webServer, &updateUri);
  }

  // The stream gets its own server so it never blocks the page or /res.
  cfg.server_port = 81;
  cfg.ctrl_port  += 1;
  httpd_uri_t streamUri = {"/stream", HTTP_GET, streamHandler, NULL};
  if (httpd_start(&streamServer, &cfg) == ESP_OK) {
    httpd_register_uri_handler(streamServer, &streamUri);
  }
}

void setup() {
  Serial.begin(115200);
  Serial.println();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  WiFi.setSleep(false);
  Serial.printf("Wi-Fi \"%s\" up, open http://%s\n", AP_SSID, WiFi.softAPIP().toString().c_str());

  setupArduinoOTA();                 // before the camera, so OTA works even if the camera fails

  if (!initCamera()) {
    Serial.println("Check the camera ribbon cable and power, then reset.");
  }
  startServers();
  Serial.println("Ready.");
}

void loop() {
  ArduinoOTA.handle();

  if (rebootAt && (int32_t)(millis() - rebootAt) >= 0) ESP.restart();

  static uint32_t lastFrames = 0, lastPrint = 0;
  delay(10);
  if (otaRunning || millis() - lastPrint < 5000) return;
  lastPrint = millis();
  uint32_t f = framesSent;
  Serial.printf("stream fps: %.1f   grab failures: %u   free heap: %u   clients: %u\n",
                (f - lastFrames) / 5.0, (unsigned)grabFails, ESP.getFreeHeap(),
                WiFi.softAPgetStationNum());
  lastFrames = f;
}
