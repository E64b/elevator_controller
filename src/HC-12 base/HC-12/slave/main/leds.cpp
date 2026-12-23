#include "main.h"

void initLedOutputs() {
  digitalWrite(POWER_LED, LOW);
  digitalWrite(BUSY_1_LED, LOW);
  digitalWrite(BUSY_2_LED, LOW);
  pinMode(POWER_LED, OUTPUT);
  pinMode(BUSY_1_LED, OUTPUT);
  pinMode(BUSY_2_LED, OUTPUT);
}

void ledSelfTest() {
  // No relay commands are accepted during this visual check.
  digitalWrite(POWER_LED, HIGH);
  delay(LED_INIT_STEP_MS);
  digitalWrite(BUSY_1_LED, HIGH);
  delay(LED_INIT_STEP_MS);
  digitalWrite(BUSY_2_LED, HIGH);
  delay(LED_INIT_STEP_MS);
  digitalWrite(POWER_LED, LOW);
  digitalWrite(BUSY_1_LED, LOW);
  digitalWrite(BUSY_2_LED, LOW);
}

void leds() {
  // Keep the Auto indication running between radio frames.
  static uint32_t autoBlinkTimer = 0;
  if (hasAnyFault()) {
    // Start with the owner's color, or green if the stand has no owner.
    // Blocked radio commands can clear powerLed, so keep the phase separate.
    const uint32_t now = millis();
    if (!led.faultBlink) {
      led.faultBlink = true;
      led.greenPhase = ownership.ownerId == NO_OWNER;
      led.phaseStartedAt = now;
      led.ledStateChange = true;
    } else if (now - led.phaseStartedAt >= LED_BLINK_INTERVAL_MS) {
      led.phaseStartedAt += LED_BLINK_INTERVAL_MS;
      led.greenPhase = !led.greenPhase;
      led.ledStateChange = true;
    }
    led.busy1Led = !led.greenPhase && ownership.ownerId == PANEL_1_ID;
    led.busy2Led = !led.greenPhase && ownership.ownerId == PANEL_2_ID;
    led.powerLed = led.greenPhase;
  } else if (ownership.ownerId) {
    led.faultBlink = false;
    if (data.startup != StartupState::READY || !command.mode) {
      led.busy1Led = ownership.ownerId == PANEL_1_ID;
      led.busy2Led = ownership.ownerId == PANEL_2_ID;
    } else if (millis() - autoBlinkTimer >= LED_BLINK_INTERVAL_MS) {
      autoBlinkTimer = millis();
      led.busy1Led = ownership.ownerId == PANEL_1_ID && !led.busy1Led;
      led.busy2Led = ownership.ownerId == PANEL_2_ID && !led.busy2Led;
      led.ledStateChange = true;
    }
  }
  if (!led.ledStateChange) return;
  led.ledStateChange = false;
  // Turn green off before switching back to the owner's color.
  if (!led.powerLed) digitalWrite(POWER_LED, LOW);
  digitalWrite(BUSY_1_LED, led.busy1Led);
  digitalWrite(BUSY_2_LED, led.busy2Led);
  if (led.powerLed) digitalWrite(POWER_LED, HIGH);
}
