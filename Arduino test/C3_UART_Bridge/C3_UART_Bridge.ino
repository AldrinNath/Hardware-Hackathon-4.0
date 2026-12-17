/*
  ESP32-C3 -> ESP32-CAM USB-to-UART bridge
  ----------------------------------------
  Turns an ESP32-C3 board (e.g. Glyph C3) into a USB-serial adapter so you can
  flash an ESP32-CAM and read its serial output.

  Arduino IDE settings for THIS sketch (uploading to the C3):
    Board:            ESP32C3 Dev Module (or your C3 board)
    USB CDC On Boot:  Enabled   <-- required, so "Serial" is the USB port

  Wiring (C3 -> ESP32-CAM), crossed:
    GPIO21 (TX)  -> U0R
    GPIO20 (RX)  <- U0T
    USB pin (5V) -> 5V
    GND          -> GND
  On the CAM: jumper IO0 -> GND while flashing, remove it to run.

  Upload to the CAM at 115200 baud with "--before no_reset" (see notes in chat).
*/

#define CAM_RX_PIN 20   // C3 receives from CAM U0T
#define CAM_TX_PIN 21   // C3 transmits to CAM U0R
#define BAUD       115200
#define LED_PIN    1    // Glyph C3 on-board LED; blinks on traffic

uint8_t buf[256];
unsigned long lastActivity = 0;

void setup() {
  pinMode(LED_PIN, OUTPUT);
  Serial.setRxBufferSize(4096);
  Serial.begin(BAUD);                    // USB CDC (baud is ignored on native USB)
  Serial1.setRxBufferSize(4096);
  Serial1.begin(BAUD, SERIAL_8N1, CAM_RX_PIN, CAM_TX_PIN);
}

void loop() {
  // PC -> CAM
  int n = Serial.available();
  if (n > 0) {
    n = Serial.readBytes(buf, min(n, (int)sizeof(buf)));
    Serial1.write(buf, n);
    lastActivity = millis();
  }
  // CAM -> PC
  n = Serial1.available();
  if (n > 0) {
    n = Serial1.readBytes(buf, min(n, (int)sizeof(buf)));
    Serial.write(buf, n);
    lastActivity = millis();
  }
  digitalWrite(LED_PIN, (millis() - lastActivity) < 50);
}
