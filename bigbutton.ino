/*
 * Big Christmas Button
 *
 * Arduino Nesso N1 (ESP32-C6) acting as a Zigbee coordinator that switches
 * one or more Innr SP/OSP 240 Zigbee plugs on and off with a big push button.
 * No hub needed: the Nesso N1 creates its own Zigbee network and the plugs
 * join it directly.
 *
 * Wiring (Grove port, shared by the button and a 12-LED NeoPixel ring):
 *   Button contact 1 -> GPIO4 (Grove IO1)
 *   Button contact 2 -> Grove GND
 *   Ring DIN         -> GPIO5 (Grove IO0)
 *   Ring 5V / GND    -> Grove power / GND
 *   (internal pull-up for the button, no resistor needed)
 * The Nesso's own KEY1 button does the same thing (handy for testing).
 *
 * Ring:
 *   off          -> slow red "press me" breathing
 *   on           -> red / green / gold twinkling garland
 *   pairing open -> yellow spinner
 *   holding      -> ring fills up: yellow to 5 s (pair), red to 15 s (forget)
 *
 * Button actions:
 *   short press           -> all plugs ON (with a jingle) / all plugs OFF
 *   hold 5 s  (2 beeps)   -> open the network 3 minutes to pair new plugs
 *   hold 15 s (long beep) -> forget every plug (Zigbee factory reset)
 *
 * Build: board "Arduino Nesso N1" from the Espressif esp32 core, with
 *   Tools > Zigbee mode     = Zigbee ZCZR (coordinator/router)
 *   Tools > Partition Scheme = Zigbee ZCZR 4MB with spiffs
 * (already set in sketch.yaml for arduino-cli).
 * Libraries: Arduino_Nesso_N1 (pulls in M5GFX), Adafruit NeoPixel.
 */

#ifndef ZIGBEE_MODE_ZCZR
#error "Select Tools > Zigbee mode > Zigbee ZCZR (coordinator/router)"
#endif

#include <Arduino_Nesso_N1.h>
#include <Adafruit_NeoPixel.h>
#include "Zigbee.h"

// ---------------------------------------------------------------- settings
const uint8_t BUTTON_PIN = GROVE_IO_1;  // GPIO4 on the Grove connector
const uint8_t RING_PIN = GROVE_IO_0;    // GPIO5 on the Grove connector
const uint8_t BUZZER_PIN = BEEP_PIN;    // onboard buzzer (GPIO11)

const uint8_t RING_LEDS = 12;
// RGBW ring (SK6812, 4 bytes per LED). For a plain RGB ring use NEO_GRB:
// the wrong type shows as the last 3 LEDs staying dark and odd colours.
const neoPixelType RING_TYPE = NEO_GRBW + NEO_KHZ800;
const uint8_t RING_BRIGHTNESS = 60;  // 0-255; keeps current low on battery

const uint32_t DEBOUNCE_MS = 40;
const uint32_t PAIRING_HOLD_MS = 5000;
const uint32_t RESET_HOLD_MS = 15000;
const uint8_t PAIRING_WINDOW_S = 180;  // how long the network stays open
const uint32_t STATE_POLL_MS = 10000;
const uint32_t FRAME_MS = 250;         // screen refresh / twinkle speed
const uint32_t BATTERY_READ_MS = 5000;

const uint8_t SWITCH_ENDPOINT = 1;

// ------------------------------------------------------------------ state
ZigbeeSwitch zbSwitch(SWITCH_ENDPOINT);
NessoDisplay display;
LGFX_Sprite screen(&display);
NessoBattery battery;

int batteryPct = -1;  // -1 = unknown
bool batteryCharging = false;

Adafruit_NeoPixel ring(RING_LEDS, RING_PIN, RING_TYPE);

// "volatile": also read by the ring animation task
volatile bool lightsOn = false;
volatile uint32_t lightsOnSince = 0;
volatile uint32_t pairingUntil = 0;  // millis() when the pairing window closes
volatile uint32_t flashColor = 0;    // short blink on the ring (error / new plug)
volatile uint32_t flashUntil = 0;

volatile bool buttonDown = false;  // debounced state
bool lastRaw = false;
uint32_t lastRawChange = 0;
volatile uint32_t pressedAt = 0;
volatile uint8_t holdLevel = 0;  // 0 = short press, 1 = pairing, 2 = reset

// ------------------------------------------------------------------ sound
void beep(uint16_t freq, uint16_t ms) {
  tone(BUZZER_PIN, freq);
  delay(ms);
  noTone(BUZZER_PIN);
}

void jingle() {
  // E E E-, E E E-, E G C D E--
  const uint16_t E = 659, G = 784, C = 523, D = 587;
  const uint16_t notes[] = {E, E, E, E, E, E, E, G, C, D, E};
  const uint16_t beats[] = {1, 1, 2, 1, 1, 2, 1, 1, 1, 1, 4};
  for (size_t i = 0; i < sizeof(notes) / sizeof(notes[0]); i++) {
    beep(notes[i], beats[i] * 120);
    delay(30);
  }
}

void offSound() {
  beep(784, 80);
  beep(523, 80);
  beep(392, 160);
}

void errorSound() {
  beep(200, 400);
}

// ----------------------------------------------------------------- screen
const uint16_t BG = 0x0006;           // night blue
const uint16_t WIRE = 0x2965;         // dark green-grey
const uint16_t BULB_OFF = 0x2104;     // unlit bulb
const uint16_t TXT_DIM = 0x7BEF;      // grey
const uint16_t BULB_COLORS[] = {TFT_RED, TFT_GREEN, TFT_GOLD, TFT_CYAN, TFT_MAGENTA};
const int NUM_BULBS = 11;

uint8_t twinkle = 0;

void drawBulbs() {
  // a garland across the top, sagging down to each bulb (bulbs every 22 px from x=12)
  for (int x = 0; x < 240; x++) {
    float t = ((x + 21) % 22) / 22.0f;
    int y = 8 + (int)(10 * 4 * t * (1 - t));
    screen.drawPixel(x, y, WIRE);
  }
  for (int i = 0; i < NUM_BULBS; i++) {
    int x = 12 + i * 22;
    int y = 22;
    uint16_t c = BULB_OFF;
    if (lightsOn) {
      c = BULB_COLORS[(i + twinkle) % 5];
    }
    screen.fillRect(x - 2, y - 7, 5, 4, WIRE);  // socket
    screen.fillCircle(x, y, 6, c);
    if (lightsOn) {
      screen.fillCircle(x - 2, y - 2, 1, TFT_WHITE);  // shine
    }
  }
}

void drawBigState() {
  screen.setTextDatum(middle_center);
  screen.setFont(&fonts::FreeSansBold24pt7b);
  screen.setTextColor(lightsOn ? TFT_GREEN : TXT_DIM);
  screen.drawString(lightsOn ? "ON" : "OFF", 120, 70);
}

void drawStatusLine() {
  char line[40];
  uint16_t color = TFT_WHITE;
  uint32_t now = millis();
  size_t plugs = zbSwitch.bound() ? zbSwitch.getBoundDevices().size() : 0;

  if (buttonDown && holdLevel == 2) {
    snprintf(line, sizeof(line), "Release: FORGET ALL");
    color = TFT_RED;
  } else if (buttonDown && holdLevel == 1) {
    snprintf(line, sizeof(line), "Release: pair plugs");
    color = TFT_YELLOW;
  } else if (pairingUntil && (int32_t)(pairingUntil - now) > 0) {
    uint32_t s = (pairingUntil - now) / 1000;
    snprintf(line, sizeof(line), "Pairing %u:%02u  %u plug%s", (unsigned)(s / 60), (unsigned)(s % 60), (unsigned)plugs,
             plugs == 1 ? "" : "s");
    color = TFT_YELLOW;
  } else if (plugs == 0) {
    snprintf(line, sizeof(line), "No plug - hold 5 s");
    color = TFT_ORANGE;
  } else {
    snprintf(line, sizeof(line), "%u plug%s", (unsigned)plugs, plugs == 1 ? "" : "s");
    color = TXT_DIM;
  }

  screen.setTextDatum(bottom_left);
  screen.setFont(&fonts::Font2);
  screen.setTextColor(color);
  screen.drawString(line, 6, 132);
}

void readBattery() {
  uint16_t level = battery.getChargeLevel();
  // the gauge can return garbage (e.g. 65535) before it has learned the capacity
  batteryPct = level <= 110 ? min<int>(level, 100) : -1;
  NessoBattery::ChargeStatus st = battery.getChargeStatus();
  batteryCharging = st == NessoBattery::CHARGING || st == NessoBattery::PRE_CHARGE;
}

void drawBattery() {
  // battery icon in the bottom-right corner, percentage to its left
  const int w = 22, h = 11, x = 240 - 6 - 3 - w, y = 132 - h - 2;
  uint16_t color = TXT_DIM;
  if (batteryPct >= 0) {
    color = batteryPct > 50 ? TFT_GREEN : batteryPct > 20 ? TFT_ORANGE : TFT_RED;
  }

  screen.drawRect(x, y, w, h, TXT_DIM);
  screen.fillRect(x + w, y + 3, 3, h - 6, TXT_DIM);  // terminal nub
  if (batteryPct > 0) {
    screen.fillRect(x + 2, y + 2, (w - 4) * batteryPct / 100, h - 4, color);
  }
  if (batteryCharging) {  // little lightning bolt over the icon
    int cx = x + w / 2, cy = y + h / 2;
    screen.fillTriangle(cx + 2, y - 1, cx - 4, cy + 1, cx, cy + 1, TFT_YELLOW);
    screen.fillTriangle(cx - 2, y + h, cx + 4, cy - 1, cx, cy - 1, TFT_YELLOW);
  }

  char pct[8];
  if (batteryPct >= 0) {
    snprintf(pct, sizeof(pct), "%d%%", batteryPct);
  } else {
    snprintf(pct, sizeof(pct), "--%%");
  }
  screen.setTextDatum(bottom_right);
  screen.setFont(&fonts::Font2);
  screen.setTextColor(color);
  screen.drawString(pct, x - 4, 132);
}

void render() {
  screen.fillSprite(BG);
  drawBulbs();
  drawBigState();
  drawStatusLine();
  drawBattery();
  screen.pushSprite(0, 0);
}

// ------------------------------------------------------------------- ring
// Runs in its own task so it keeps animating while the jingle plays.

uint32_t scaled(uint32_t color, uint8_t level) {
  uint8_t r = (color >> 16) & 0xFF, g = (color >> 8) & 0xFF, b = color & 0xFF;
  return Adafruit_NeoPixel::Color(r * level / 255, g * level / 255, b * level / 255);
}

void flash(uint32_t color, uint32_t ms) {
  flashColor = color;
  flashUntil = millis() + ms;
}

void ringTask(void *) {
  const uint32_t RED = Adafruit_NeoPixel::Color(255, 0, 0);
  const uint32_t WARM_RED = Adafruit_NeoPixel::Color(255, 20, 0);
  const uint32_t GREEN = Adafruit_NeoPixel::Color(0, 255, 0);
  const uint32_t GOLD = Adafruit_NeoPixel::Color(255, 140, 0);
  const uint32_t YELLOW = Adafruit_NeoPixel::Color(255, 200, 0);
  const uint32_t PALETTE[] = {RED, GREEN, GOLD};
  uint8_t sparkle[RING_LEDS] = {0};

  for (;;) {
    uint32_t now = millis();
    uint32_t held = buttonDown ? now - pressedAt : 0;
    ring.clear();

    if ((int32_t)(flashUntil - now) > 0) {
      // blink 4 times a second
      if ((now / 125) % 2 == 0) {
        ring.fill(flashColor);
      }

    } else if (held > 500) {
      // hold progress: yellow fills up to 5 s, then red fills up to 15 s
      if (holdLevel == 2) {
        if ((now / 150) % 2 == 0) ring.fill(RED);
      } else if (holdLevel == 1) {
        ring.fill(YELLOW);
        int n = (held - PAIRING_HOLD_MS) * RING_LEDS / (RESET_HOLD_MS - PAIRING_HOLD_MS);
        for (int i = 0; i < n && i < RING_LEDS; i++) ring.setPixelColor(i, RED);
      } else {
        int n = held * RING_LEDS / PAIRING_HOLD_MS;
        for (int i = 0; i < n && i < RING_LEDS; i++) ring.setPixelColor(i, YELLOW);
      }

    } else if (lightsOn && now - lightsOnSince < 600) {
      // switch-on burst: gold wipe around the ring
      int n = (now - lightsOnSince) * RING_LEDS / 600 + 1;
      for (int i = 0; i < n && i < RING_LEDS; i++) ring.setPixelColor(i, GOLD);

    } else if (lightsOn) {
      // twinkling garland, colours shift one step every second
      if (random(4) == 0) sparkle[random(RING_LEDS)] = 255;
      uint32_t shift = now / 1000;
      for (int i = 0; i < RING_LEDS; i++) {
        uint32_t base = PALETTE[(i + shift) % 3];
        uint8_t level = 90 + sparkle[i] * 165 / 255;
        ring.setPixelColor(i, scaled(base, level));
        sparkle[i] = sparkle[i] > 12 ? sparkle[i] - 12 : 0;
      }

    } else if (pairingUntil && (int32_t)(pairingUntil - now) > 0) {
      // pairing: yellow comet spinning around
      int head = (now / 80) % RING_LEDS;
      for (int t = 0; t < 4; t++) {
        ring.setPixelColor((head - t + RING_LEDS) % RING_LEDS, scaled(YELLOW, 255 >> (t * 2)));
      }

    } else {
      // off: slow red breathing, "press me"
      float phase = (now % 3000) / 3000.0f;
      uint8_t level = 15 + (uint8_t)(70 * (0.5f - 0.5f * cosf(phase * 2 * PI)));
      ring.fill(scaled(WARM_RED, level));
    }

    ring.show();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

// ---------------------------------------------------------------- actions
void setLights(bool on) {
  if (!zbSwitch.bound()) {
    Serial.println("No plug paired yet. Hold the button 5 s to pair.");
    flash(Adafruit_NeoPixel::Color(255, 0, 0), 1000);
    errorSound();
    return;
  }
  lightsOn = on;
  if (on) lightsOnSince = millis();
  render();  // update the screen before the jingle
  Serial.printf("Lights %s\n", on ? "ON" : "OFF");
  // lightOn/lightOff (rather than toggle) keeps every plug in sync
  if (on) {
    zbSwitch.lightOn();
    jingle();
  } else {
    zbSwitch.lightOff();
    offSound();
  }
}

void openPairing() {
  Serial.printf("Network open for %u s: put the plug in pairing mode now\n", PAIRING_WINDOW_S);
  Zigbee.openNetwork(PAIRING_WINDOW_S);
  pairingUntil = millis() + PAIRING_WINDOW_S * 1000UL;
}

void forgetAllPlugs() {
  Serial.println("Factory reset: forgetting all plugs and rebooting");
  Zigbee.factoryReset();  // reboots
}

// Called when a plug answers a state request or reports its state
void onLightStateChange(bool on) {
  lightsOn = on;
  Serial.printf("Plug reports %s\n", on ? "ON" : "OFF");
}

// ----------------------------------------------------------------- button
void pollButton() {
  bool raw = digitalRead(BUTTON_PIN) == LOW || digitalRead(KEY1) == LOW;
  uint32_t now = millis();

  if (raw != lastRaw) {
    lastRaw = raw;
    lastRawChange = now;
  }
  if (now - lastRawChange < DEBOUNCE_MS) {
    return;
  }

  if (raw && !buttonDown) {  // pressed
    pressedAt = now;  // set before buttonDown: the ring task reads both
    holdLevel = 0;
    buttonDown = true;
  } else if (raw && buttonDown) {  // held: give feedback when thresholds pass
    uint32_t held = now - pressedAt;
    if (holdLevel == 0 && held >= PAIRING_HOLD_MS) {
      holdLevel = 1;
      render();
      beep(1000, 100);
      delay(80);
      beep(1000, 100);
    } else if (holdLevel == 1 && held >= RESET_HOLD_MS) {
      holdLevel = 2;
      render();
      beep(300, 1000);
    }
  } else if (!raw && buttonDown) {  // released: act
    buttonDown = false;
    switch (holdLevel) {
      case 0: setLights(!lightsOn); break;
      case 1: openPairing(); break;
      case 2: forgetAllPlugs(); break;
    }
  }
}

// ------------------------------------------------------------------ setup
void setup() {
  Serial.begin(115200);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);

  display.begin();  // also sets up KEY1/KEY2 and the backlight
  display.setRotation(1);
  screen.setColorDepth(16);
  screen.createSprite(240, 135);

  battery.begin();  // charger + fuel gauge setup (same defaults as Arduino's example)
  battery.enableCharge();
  readBattery();
  render();

  // The Grove power pin is switched by the IO expander: turn it on for the ring
  pinMode(GROVE_POWER_EN, OUTPUT);
  digitalWrite(GROVE_POWER_EN, HIGH);
  delay(10);
  ring.begin();
  ring.setBrightness(RING_BRIGHTNESS);
  ring.show();
  xTaskCreate(ringTask, "ring", 4096, NULL, 2, NULL);

  if (!Zigbee.role(ZIGBEE_COORDINATOR)) {
    Serial.println("Zigbee init failed, rebooting");
    delay(1000);
    ESP.restart();
  }

  zbSwitch.setManufacturerAndModel("Kermesse", "BigChristmasButton");
  zbSwitch.allowMultipleBinding(true);  // several plugs on one button
  zbSwitch.onLightStateChange(onLightStateChange);
  Zigbee.addEndpoint(&zbSwitch);

  // Network is open for pairing for 3 minutes after every boot
  Zigbee.setRebootOpenNetwork(PAIRING_WINDOW_S);

  if (!Zigbee.begin()) {
    Serial.println("Zigbee start failed, rebooting");
    delay(1000);
    ESP.restart();
  }
  pairingUntil = millis() + PAIRING_WINDOW_S * 1000UL;
  Serial.println("Zigbee coordinator started. Network open 3 min for pairing.");

  beep(1319, 60);  // ready
}

// ------------------------------------------------------------------- loop
void loop() {
  pollButton();

  // Chime each time a new plug joins
  static size_t knownPlugs = 0;
  static uint32_t lastPlugCheck = 0;
  if (millis() - lastPlugCheck > 1000) {
    lastPlugCheck = millis();
    size_t plugs = zbSwitch.bound() ? zbSwitch.getBoundDevices().size() : 0;
    if (plugs > knownPlugs) {
      Serial.println("New plug paired:");
      zbSwitch.printBoundDevices(Serial);
      flash(Adafruit_NeoPixel::Color(0, 255, 0), 1000);
      beep(1319, 60);
      beep(1568, 120);
    }
    knownPlugs = plugs;
  }

  // Ask the plugs for their state now and then, so a plug switched by hand
  // doesn't make the next press do nothing. Answers arrive in onLightStateChange.
  static uint32_t lastPoll = 0;
  if (zbSwitch.bound() && !buttonDown && millis() - lastPoll > STATE_POLL_MS) {
    lastPoll = millis();
    zbSwitch.getLightState();
  }

  static uint32_t lastBatteryRead = 0;
  if (millis() - lastBatteryRead > BATTERY_READ_MS) {
    lastBatteryRead = millis();
    readBattery();
  }

  // Redraw (and twinkle the garland)
  static uint32_t lastFrame = 0;
  if (millis() - lastFrame > FRAME_MS) {
    lastFrame = millis();
    twinkle++;
    render();
  }

  delay(5);
}
