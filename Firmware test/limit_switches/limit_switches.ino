// Glyph-C3 (ESP32-C3) - 3 limit switches with internal pull-ups
// Wiring: switch C pin -> GPIO, switch NO pin -> GND
// Released = HIGH (pulled up), Pressed = LOW (shorted to GND)

const uint8_t NUM_SWITCHES = 3;
const uint8_t SWITCH_PINS[NUM_SWITCHES] = {5, 4, 20};
const char*   SWITCH_NAMES[NUM_SWITCHES] = {"LIMIT_1 (GPIO5)", "LIMIT_2 (GPIO4)", "LIMIT_3 (GPIO20)"};

const unsigned long DEBOUNCE_MS = 20;

bool stableState[NUM_SWITCHES];        // debounced state: true = pressed
bool lastRawState[NUM_SWITCHES];       // last raw reading
unsigned long lastChangeTime[NUM_SWITCHES];

// Returns true if the switch is currently pressed (debounced)
bool isPressed(uint8_t i) {
  return stableState[i];
}

void onSwitchChanged(uint8_t i, bool pressed) {
  Serial.print(SWITCH_NAMES[i]);
  Serial.println(pressed ? " PRESSED" : " released");

  // --- Put your action here, e.g. stop a motor when a limit is hit ---
  // if (pressed && i == 0) { stopMotorX(); }
}

void setup() {
  Serial.begin(115200);
  delay(1000);  // give USB CDC time to enumerate

  for (uint8_t i = 0; i < NUM_SWITCHES; i++) {
    pinMode(SWITCH_PINS[i], INPUT_PULLUP);
    bool raw = (digitalRead(SWITCH_PINS[i]) == LOW);
    stableState[i] = raw;
    lastRawState[i] = raw;
    lastChangeTime[i] = millis();
  }

  Serial.println("Limit switch monitor started");
  for (uint8_t i = 0; i < NUM_SWITCHES; i++) {
    Serial.print(SWITCH_NAMES[i]);
    Serial.println(stableState[i] ? " initially PRESSED" : " initially released");
  }
}

void loop() {
  unsigned long now = millis();

  for (uint8_t i = 0; i < NUM_SWITCHES; i++) {
    bool raw = (digitalRead(SWITCH_PINS[i]) == LOW);

    if (raw != lastRawState[i]) {        // reading changed -> restart debounce timer
      lastRawState[i] = raw;
      lastChangeTime[i] = now;
    }

    if ((now - lastChangeTime[i]) >= DEBOUNCE_MS && raw != stableState[i]) {
      stableState[i] = raw;              // reading held steady long enough -> accept it
      onSwitchChanged(i, raw);
    }
  }

  // Example: use isPressed(i) anywhere else in your code
  // if (isPressed(2)) { ... }
}
