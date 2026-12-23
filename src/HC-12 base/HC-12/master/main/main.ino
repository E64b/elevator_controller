#include "main.h"

#include <EEPROM.h>

// Only the group is persistent. No power, direction or Auto command is restored.
KEY key;
DATA data;
SoftwareSerial HC12(HC_TX_PIN, HC_RX_PIN);

void inhibitForReset() {
  // No more frames may leave the panel while the time base is unreliable.
  data.radioReady = false;
  data.autoMode = false;
  key = KEY{};
}

// Keep the panel preset outside the legacy and stand EEPROM ranges.
constexpr uint16_t GROUP_ADDRESS = 48;
constexpr uint8_t GROUP_TAG = 0xC0 | TRANSMITTER_ID;

static void restoreSelection() {
  const uint8_t mask = EEPROM.read(GROUP_ADDRESS + 1);
  if (EEPROM.read(GROUP_ADDRESS) != GROUP_TAG ||
      EEPROM.read(GROUP_ADDRESS + 2) != uint8_t(~mask)) return;
  key.selectedStands = mask;
  data.selectionPending = mask != 0;
}

static void saveSelection() {
  if (!data.selectionChanged || key.keyWork || radioMotionBlocked()) return;
  data.selectionChanged = false;
  const uint8_t mask = key.selectedStands;
  // An incomplete mask/inverse pair is ignored on the next boot.
  EEPROM.update(GROUP_ADDRESS + 1, mask);
  EEPROM.update(GROUP_ADDRESS + 2, uint8_t(~mask));
  EEPROM.update(GROUP_ADDRESS, GROUP_TAG);
}

void setup() {
  startStartupWatchdog();
  initInterlock();
  // Preload HIGH before enabling the output to avoid a low pulse on SET.
  digitalWrite(HC_SET_PIN, HIGH);
  pinMode(HC_SET_PIN, OUTPUT);
  pinMode(KEY_PIN, INPUT);
  ledInit();
  restoreSelection();

  // Verify the actual module settings on every boot.
  HC12.begin(HC12_BAUD);
  if (!initHC12()) data.error = true;

  // Ignore buttons held during startup until a stable release.
  lockKeyboardUntilRelease();
  startRuntimeWatchdog();
}

void loop() {
  requireHealthyTimer();
  updateInterlock(millis());
  keys();
  autoMode();
  // Recheck permissions even when no new keyboard event was generated.
  motionProtection();
  leds();
  sender();
  saveSelection();
  serviceWatchdog();
}
