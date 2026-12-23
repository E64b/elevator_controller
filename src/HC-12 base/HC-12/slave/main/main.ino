#include "main.h"

LEDS led;
RadioCommand command;
Ownership ownership;
DATA data;
SoftwareSerial HC12(HC_TX_PIN, HC_RX_PIN);

void setup() {
  initRelayOutputs();
  startStartupWatchdog();

  // Keep SET high until configuration starts, including in service builds.
  digitalWrite(HC_SET_PIN, HIGH);
  pinMode(HC_SET_PIN, OUTPUT);
  initLedOutputs();
#ifdef RELAY_SERVICE_STAND
  // Service firmware never starts the receiver or enables any relay.
  const bool verified = checkRelays() && initializeRelayRecords() && checkRelays();
  digitalWrite(BUSY_1_LED, HIGH);
  digitalWrite(BUSY_2_LED, verified ? HIGH : LOW);
#else
  bool latched;
  if (!readRelayFault(latched)) setFault(Fault::STORAGE_ERROR);
  else if (latched) setFault(Fault::RELAY_ERROR);
  ledSelfTest();

  HC12.begin(HC12_BAUD);
  // Verify the actual module settings on every boot, independent of EEPROM.
  if (!initHC12()) setFault(Fault::RADIO_INIT);

  // AVR SoftwareSerial resets its RX queue and overflow flag on listen()
  // after stopListening(). This discards AT replies without a drain loop.
  resetRadioInput();
#endif
  startRuntimeWatchdog();
}

void loop() {
  requireHealthyTimer();
#ifndef RELAY_SERVICE_STAND
  // Check for a gap before a new frame can refresh the timestamp.
  // Keep protection and watchdog supervision active even if startup failed.
  if (!protection(millis()) && data.radioReady && receiveRadio()) work();
  // Give queued owner frames a chance to cancel release before freeing the stand.
  if (!protection(millis()) && !HC12.available()) updateOwnerRelease();
  leds();
#else
  if (!checkRelays()) digitalWrite(BUSY_2_LED, LOW);
#endif
  serviceWatchdog();
}
