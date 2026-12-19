/*
  ESP32-CAM (AI-Thinker) + RHYX-M21-45 / GC2145 camera test
  ---------------------------------------------------------
  No Wi-Fi needed. Everything is reported over serial (through the Glyph bridge).

  Checks:
    1. Chip + PSRAM detected
    2. Camera initialises and reports its sensor ID (expects GC2145, PID 0x2145)
    3. Frames can be captured (size, format, frames per second)
    4. The image has real content: prints a 40x15 ASCII "picture" + average
       brightness. Cover the lens / point it at a light and watch it change.
    5. Flash LED (GPIO4) and red LED (GPIO33) blink once at start-up

  Arduino IDE settings:
    Board:            AI Thinker ESP32-CAM
    Partition scheme: Huge APP (3MB No OTA)   (any scheme works for this test)
  Build with Sketch > Export Compiled Binary, then flash with esptool through the
  Glyph bridge. Serial Monitor: Glyph's COM port, 115200.
*/

#include "esp_camera.h"

// ---- AI-Thinker ESP32-CAM pin map ----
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

#define FLASH_LED_PIN    4   // bright white LED (active HIGH)
#define RED_LED_PIN     33   // small red LED on the back (active LOW)

bool camOK = false;

void blinkLeds() {
  pinMode(FLASH_LED_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);
  digitalWrite(RED_LED_PIN, LOW);     // red on
  digitalWrite(FLASH_LED_PIN, HIGH);  // flash on (brief - it's bright!)
  delay(80);
  digitalWrite(FLASH_LED_PIN, LOW);
  delay(400);
  digitalWrite(RED_LED_PIN, HIGH);    // red off
}

bool initCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk  = XCLK_GPIO_NUM;
  config.pin_pclk  = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href  = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn  = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;

  // GC2145 has no JPEG encoder -> raw RGB565, small frames
  config.pixel_format = PIXFORMAT_RGB565;
  config.frame_size   = FRAMESIZE_QVGA;          // 320x240
  config.grab_mode    = CAMERA_GRAB_LATEST;

  if (psramFound()) {
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.fb_count    = 2;
  } else {
    config.fb_location = CAMERA_FB_IN_DRAM;
    config.fb_count    = 1;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("  Camera init FAILED, error 0x%x (%s)\n", err, esp_err_to_name(err));
    Serial.println("  -> Reseat the ribbon cable (lift latch, push fully in, close latch).");
    Serial.println("  -> Check 5V supply is solid (brownouts often show up here).");
    return false;
  }

  sensor_t *s = esp_camera_sensor_get();
  camera_sensor_info_t *info = esp_camera_sensor_get_info(&s->id);
  Serial.printf("  Sensor PID     : 0x%04X (%s)\n", s->id.PID, info ? info->name : "unknown");
  if (s->id.PID != 0x2145)
    Serial.println("  Note: not a GC2145 - settings here should still work for most sensors.");
  return true;
}

// Average brightness + ASCII preview from an RGB565 frame
void analyseFrame(camera_fb_t *fb) {
  const char *shades = " .:-=+*#%@";              // dark -> bright
  const int cols = 40, rows = 15;
  int sx = fb->width / cols, sy = fb->height / rows;
  uint32_t sum = 0, count = 0;
  uint8_t mn = 255, mx = 0;

  Serial.println("  +----------------------------------------+");
  for (int r = 0; r < rows; r++) {
    Serial.print("  |");
    for (int c = 0; c < cols; c++) {
      size_t i = ((size_t)(r * sy + sy / 2) * fb->width + (c * sx + sx / 2)) * 2;
      uint16_t px = (fb->buf[i] << 8) | fb->buf[i + 1];   // RGB565, big-endian
      uint8_t R = ((px >> 11) & 0x1F) << 3;
      uint8_t G = ((px >> 5)  & 0x3F) << 2;
      uint8_t B = ( px        & 0x1F) << 3;
      uint8_t Y = (R * 77 + G * 150 + B * 29) >> 8;       // luminance 0-255
      sum += Y; count++;
      if (Y < mn) mn = Y;
      if (Y > mx) mx = Y;
      Serial.print(shades[Y * 9 / 255]);
    }
    Serial.println("|");
  }
  Serial.println("  +----------------------------------------+");
  Serial.printf("  Brightness avg %u, min %u, max %u (0-255)\n", sum / count, mn, mx);
  if (mx - mn < 8)
    Serial.println("  Warning: image is nearly uniform - lens covered, or frames are blank.");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n\n=== ESP32-CAM self-test ===");

  Serial.printf("  Chip           : %s rev %d, %d MHz\n",
                ESP.getChipModel(), ESP.getChipRevision(), ESP.getCpuFreqMHz());
  Serial.printf("  Flash          : %u MB\n", ESP.getFlashChipSize() / (1024 * 1024));
  if (psramFound())
    Serial.printf("  PSRAM          : OK, %u KB\n", ESP.getPsramSize() / 1024);
  else
    Serial.println("  PSRAM          : NOT FOUND (camera will be limited to small frames)");

  blinkLeds();
  Serial.println("  LEDs           : flash + red LED should have blinked");

  Serial.println("\n[Camera init]");
  camOK = initCamera();
  if (!camOK) return;

  // Discard a few frames so auto-exposure settles
  for (int i = 0; i < 5; i++) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb) esp_camera_fb_return(fb);
  }
  Serial.println("\nCamera OK. A new preview prints every 3 s.");
  Serial.println("Cover the lens or point it at a lamp and watch the picture change.");
}

void loop() {
  if (!camOK) { delay(1000); return; }

  // Measure frame rate over 10 frames
  unsigned long t0 = millis();
  camera_fb_t *fb = nullptr;
  int got = 0;
  for (int i = 0; i < 10; i++) {
    if (fb) esp_camera_fb_return(fb);
    fb = esp_camera_fb_get();
    if (fb) got++;
  }
  float fps = got * 1000.0f / (millis() - t0);

  if (!fb) {
    Serial.println("\n[Capture] FAILED - no frame returned");
    delay(3000);
    return;
  }

  Serial.printf("\n[Capture] %ux%u, %u bytes, format %s, %.1f fps (%d/10 frames)\n",
                fb->width, fb->height, fb->len,
                fb->format == PIXFORMAT_RGB565 ? "RGB565" : "other", fps, got);
  analyseFrame(fb);
  esp_camera_fb_return(fb);
  delay(3000);
}
