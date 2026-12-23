#include "main.h"

#ifdef __AVR__
// Run before C++ initialization. Clear WDRF before disabling an inherited WDT.
// This section falls through to the next startup section without a return.
extern "C" void earlyWatchdogOff() __attribute__((used, naked, section(".init3")));
void earlyWatchdogOff() {
  MCUSR = 0;
  wdt_disable();
}
#endif

static uint32_t lastRefresh;

void startStartupWatchdog() {
  wdt_reset();
  wdt_enable(WATCHDOG_STARTUP);
}

bool timer0Healthy() {
  // Arduino Uno uses fast PWM, a /64 prescaler and overflow interrupts.
  // Leave the OC0A/B output mode bits to the relay driver.
  constexpr uint8_t mode = _BV(WGM01) | _BV(WGM00);
  constexpr uint8_t clockBits = _BV(CS02) | _BV(CS01) | _BV(CS00);
  return (SREG & _BV(SREG_I)) && (TCCR0A & mode) == mode &&
         (TCCR0B & (_BV(WGM02) | clockBits)) == (_BV(CS01) | _BV(CS00)) &&
         (TIMSK0 & _BV(TOIE0));
}

void requireHealthyTimer() {
  if (timer0Healthy()) return;
  // Do not resume commands even if the damaged configuration changes again.
  inhibitForReset();
  noInterrupts();
  for (;;) {}  // The independent watchdog resets the MCU.
}

void startRuntimeWatchdog() {
  wdt_reset();
  wdt_enable(WATCHDOG_RUNTIME);
  requireHealthyTimer();
  lastRefresh = millis();
}

void serviceWatchdog() {
  // Call only at the end of a full loop, never from an ISR or a wait loop.
  requireHealthyTimer();
  const uint32_t now = millis();
  if (now == lastRefresh) return;
  lastRefresh = now;
  wdt_reset();
}
