#include "main.h"

enum class LedMode : uint8_t { SELECTION, RECALL, WORK, AUTO_READY, AUTO_RUNNING, ERROR_ACTIVE };

static uint8_t ledPin(uint8_t index) {
  return pgm_read_byte(&LED_PINS[index]);
}

// Keep physical output separate from the panel's display patterns.
static void writeLedMask(uint8_t mask) {
  static uint8_t previousMask = 0;
  const uint8_t changed = mask ^ previousMask;
  if (!changed) return;

  // Each set bit in changed needs exactly one pin update.
  for (uint8_t i = 0; i < LED_COUNT; ++i) {
    if (bitRead(changed, i)) digitalWrite(ledPin(i), bitRead(mask, i));
  }
  previousMask = mask;
}

void ledInit() {
  for (uint8_t i = 0; i < LED_COUNT; ++i) {
    pinMode(ledPin(i), OUTPUT);
    digitalWrite(ledPin(i), LOW);
  }

  // Only the startup self-test blocks. Finish with all LEDs off.
  uint8_t mask = 0;
  for (uint8_t i = 0; i < LED_COUNT; ++i) {
    mask |= 1U << i;
    writeLedMask(mask);
    delay(LED_INIT_DELAY_MS);
  }
  writeLedMask(0);
}

// Display Master commands only. There is no feedback from the stands.
static LedMode getLedMode() {
  if (data.error) return LedMode::ERROR_ACTIVE;
  if (data.selectionPending) return LedMode::RECALL;
  if (data.autoMode) return LedMode::AUTO_RUNNING;
  if (key.keyMode) return LedMode::AUTO_READY;
  if (key.keyWork) return LedMode::WORK;
  return LedMode::SELECTION;
}

void leds() {
  static LedMode previousMode = LedMode::SELECTION;
  static uint32_t phaseStart = 0;
  static bool lit = false;
  const LedMode mode = getLedMode();
  const uint32_t now = millis();

  if (mode != previousMode) {
    // Work starts with a short dark pulse. Auto starts with the group lit.
    lit = mode != LedMode::WORK;
    phaseStart = now;
    previousMode = mode;
  }

  if (mode == LedMode::SELECTION) {
    writeLedMask(key.selectedStands);
    return;
  }

  uint32_t duration = LED_SLOW_PHASE_MS;
  // A slow pulse distinguishes a recalled group from active selection.
  if (mode == LedMode::RECALL) duration = lit ? 1000UL : 500UL;
  if (mode == LedMode::AUTO_RUNNING) duration = LED_FAST_PHASE_MS;
  if (mode == LedMode::WORK) duration = lit ? LED_WORK_ON_MS : LED_WORK_OFF_MS;

  // Unsigned elapsed time handles rollover. Keep the original phase
  // schedule if a loop iteration crosses a boundary by a few milliseconds.
  if (now - phaseStart >= duration) {
    phaseStart += duration;
    lit = !lit;
  }

  if (mode == LedMode::ERROR_ACTIVE) {
    // Alternate odd and even stands regardless of the selected group.
    writeLedMask(lit ? 0x55 : 0xAA);
  } else {
    writeLedMask(lit ? key.selectedStands : 0);
  }
}
