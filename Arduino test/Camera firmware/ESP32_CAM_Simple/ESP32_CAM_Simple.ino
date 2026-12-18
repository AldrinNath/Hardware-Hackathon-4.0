/*
  ESP32-CAM (AI-Thinker) + OV3660 — simple Wi-Fi AP camera
  ---------------------------------------------------------
  Board: AI Thinker ESP32-CAM   (any partition scheme)

  1. Join Wi-Fi  "ESP32-CAM"  password "esp32cam123"
  2. Open        http://192.168.4.1          page with live view + resolution menu

  Direct links:
     http://192.168.4.1:81/stream            MJPEG stream (browser, VLC, OpenCV)
     http://192.168.4.1/capture              single JPEG
     http://192.168.4.1/res?size=VGA         change resolution
        sizes: QVGA CIF VGA SVGA XGA HD SXGA UXGA QXGA

  Serial monitor (115200) prints the stream fps every 5 s and any camera errors.
*/

#include <WiFi.h>
#include "esp_camera.h"
#include "esp_http_server.h"

const char *AP_SSID     = "ESP32-CAM";
const char *AP_PASSWORD = "esp32cam123";   // at least 8 characters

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
  httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=" BOUNDARY);
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  Serial.println("Stream client connected");

  char part[96];
  while (true) {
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
  s->set_vflip(s, 1);                   // OV3660 image is upside down otherwise
  s->set_brightness(s, 1);
  s->set_saturation(s, -2);
  return true;
}

void startServers() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.server_port = 80;
  httpd_uri_t indexUri   = {"/",        HTTP_GET, indexHandler,   NULL};
  httpd_uri_t resUri     = {"/res",     HTTP_GET, resHandler,     NULL};
  httpd_uri_t captureUri = {"/capture", HTTP_GET, captureHandler, NULL};
  if (httpd_start(&webServer, &cfg) == ESP_OK) {
    httpd_register_uri_handler(webServer, &indexUri);
    httpd_register_uri_handler(webServer, &resUri);
    httpd_register_uri_handler(webServer, &captureUri);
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

  if (!initCamera()) {
    Serial.println("Check the camera ribbon cable and power, then reset.");
    return;
  }
  startServers();
  Serial.println("Ready.");
}

void loop() {
  static uint32_t lastFrames = 0;
  delay(5000);
  uint32_t f = framesSent;
  Serial.printf("stream fps: %.1f   grab failures: %u   free heap: %u   clients: %u\n",
                (f - lastFrames) / 5.0, (unsigned)grabFails, ESP.getFreeHeap(),
                WiFi.softAPgetStationNum());
  lastFrames = f;
}
