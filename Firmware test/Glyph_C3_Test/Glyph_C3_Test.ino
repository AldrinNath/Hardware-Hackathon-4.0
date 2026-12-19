/*
  Glyph C3 board test
  -------------------
  Checks: USB serial, on-board LED (GPIO1), BOOT button (GPIO9),
          chip info, flash size, Wi-Fi radio (network scan), battery voltage.

  Arduino IDE settings:
    Board:           ESP32C3 Dev Module
    USB CDC On Boot: Enabled      <-- needed to see output in Serial Monitor
    Serial Monitor:  115200 baud

  If the board isn't detected: hold BOOT, plug in USB-C, release BOOT, upload,
  then press RESET.
*/

#include <WiFi.h>

#define LED_PIN   1    // on-board LED
#define BOOT_PIN  9    // BOOT button (LOW when pressed)
#define BATT_PIN  0    // A0 - battery measure (only valid if the MSR pads are shorted)

void printChipInfo() {
  Serial.println("\n=== Glyph C3 self-test ===");
  Serial.printf("Chip model     : %s rev %d\n", ESP.getChipModel(), ESP.getChipRevision());
  Serial.printf("CPU cores/freq : %d core @ %d MHz\n", ESP.getChipCores(), ESP.getCpuFreqMHz());
  Serial.printf("Flash size     : %u MB\n", ESP.getFlashChipSize() / (1024 * 1024));
  Serial.printf("Free heap      : %u bytes\n", ESP.getFreeHeap());
  Serial.printf("MAC address    : %s\n", WiFi.macAddress().c_str());
}

void wifiScan() {
  Serial.println("\nScanning Wi-Fi networks...");
  int n = WiFi.scanNetworks();
  if (n <= 0) {
    Serial.println("  No networks found (radio may still be fine if none are nearby).");
  } else {
    Serial.printf("  Found %d network(s):\n", n);
    for (int i = 0; i < n && i < 10; i++) {
      Serial.printf("  %2d. %-28s  %4d dBm  ch %d\n", i + 1,
                    WiFi.SSID(i).c_str(), WiFi.RSSI(i), WiFi.channel(i));
    }
  }
  WiFi.scanDelete();
}

void batteryCheck() {
  // Divider on the board is 200k/200k, so the pin sees half the battery voltage.
  uint32_t mv = analogReadMilliVolts(BATT_PIN) * 2;
  Serial.printf("\nBattery (A0 x2): %.2f V", mv / 1000.0);
  Serial.println("  (meaningful only with a battery connected AND the MSR pads shorted)");
}

void setup() {
  pinMode(LED_PIN, OUTPUT);
  pinMode(BOOT_PIN, INPUT_PULLUP);
  Serial.begin(115200);

  // Wait up to 3 s for the Serial Monitor to open so we don't miss the report
  unsigned long t0 = millis();
  while (!Serial && millis() - t0 < 3000) delay(10);

  printChipInfo();
  WiFi.mode(WIFI_STA);
  wifiScan();
  batteryCheck();

  Serial.println("\nLED should now blink once per second.");
  Serial.println("Press the BOOT button: LED goes solid and a message prints.");
  Serial.println("Type 's' + Enter to re-scan Wi-Fi.\n");
}

void loop() {
  static unsigned long lastBlink = 0;
  static bool ledState = false;
  static bool lastBtn = HIGH;

  bool btn = digitalRead(BOOT_PIN);
  if (btn == LOW) {
    digitalWrite(LED_PIN, HIGH);              // solid while pressed
  } else if (millis() - lastBlink >= 500) {   // otherwise blink at 1 Hz
    lastBlink = millis();
    ledState = !ledState;
    digitalWrite(LED_PIN, ledState);
  }
  if (btn != lastBtn) {
    Serial.println(btn == LOW ? "BOOT button: PRESSED" : "BOOT button: released");
    lastBtn = btn;
  }

  if (Serial.available()) {
    char c = Serial.read();
    if (c == 's' || c == 'S') wifiScan();
  }
  delay(10);
}
