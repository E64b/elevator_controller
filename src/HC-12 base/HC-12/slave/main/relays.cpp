#include "main.h"
#include <util/atomic.h>

namespace {
static_assert(UP_OUTPUT == 5 && DOWN_OUTPUT == 6 && POWER_RELAY == 7 &&
              RELAY_ON == HIGH && RELAY_OFF == LOW, "Expected active-high Uno D5..D7");
constexpr uint8_t MASK = 0xE0;
constexpr uint8_t PWM_MASK = _BV(COM0A1) | _BV(COM0A0) | _BV(COM0B1) | _BV(COM0B0);
enum class RelayState : uint8_t { OFF = 0, POWER = 0x80, UP = 0xA0, DOWN = 0xC0 };

struct RelayControl {
  RelayState applied = RelayState::OFF;
  Direction lastDirection = Direction::STOP;
  uint32_t startupAt = 0, powerOnAt = 0, stoppedAt = 0;
  bool starting = true, settling = false, restartBlocked = false;
};
RelayControl relays;

bool validState(RelayState state) {
  return state == RelayState::OFF || state == RelayState::POWER ||
         state == RelayState::UP || state == RelayState::DOWN;
}

// This checks the MCU configuration only. There is no contactor feedback.
bool matches(RelayState state) {
  return validState(state) && (DDRD & MASK) == MASK &&
         !(TCCR0A & PWM_MASK) && (PORTD & MASK) == uint8_t(state);
}

void forceOff() {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    PORTD &= ~MASK;
    TCCR0A &= ~PWM_MASK;  // Disconnect OC0A/B without stopping millis().
    DDRD |= MASK;
  }
}

void recordState(RelayState next) {
  const uint32_t now = millis();
  const RelayState old = relays.applied;
  if (old == RelayState::UP || old == RelayState::DOWN) {
    relays.lastDirection = old == RelayState::UP ? Direction::UP : Direction::DOWN;
    relays.stoppedAt = now;
  }
  if (next == RelayState::OFF) relays.settling = false;
  else if (old == RelayState::OFF) {
    relays.powerOnAt = now;
    relays.settling = true;
  }
  relays.applied = next;
}

bool relayFailure() {
  forceOff();
  recordState(RelayState::OFF);
  // Never call setFault() here: cancellation would re-enter the relay driver.
  if (!hasFault(Fault::RELAY_ERROR)) {
    data.faultMask |= uint8_t(Fault::RELAY_ERROR);
    cancelAuto();  // Clear the running timer before the blocking EEPROM write.
    data.startup = StartupState::WAIT_OFF;
    data.linkActive = false;
    ownership.releasePending = false;
    led.powerLed = false;
    led.ledStateChange = true;
    if (!saveRelayFault()) data.faultMask |= uint8_t(Fault::STORAGE_ERROR);
  }
  return false;
}

// Only the three relay bits may change. Check even an unchanged command.
bool commitState(RelayState next) {
  bool ok;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    ok = matches(relays.applied) && validState(next);
    if (ok && next != relays.applied) {
      PORTD = (PORTD & ~MASK) | uint8_t(next);
      ok = matches(next);
    }
  }
  if (!ok) return relayFailure();
  if (next != relays.applied) recordState(next);
  return true;
}

void expireLocks(uint32_t now) {
  if (now - relays.startupAt >= STARTUP_LOCK_MS) relays.starting = false;
  if (now - relays.powerOnAt >= POWER_SETTLE_MS) relays.settling = false;
  if (now - relays.stoppedAt >= REVERSE_MS) relays.lastDirection = Direction::STOP;
}
}  // namespace

void inhibitForReset() {
  // Drop all outputs immediately without waiting for EEPROM or radio traffic.
  forceOff();
}

void initRelayOutputs() {
  forceOff();
  relays = RelayControl{};
  relays.startupAt = millis();
  checkRelays();
}

bool checkRelays() {
  expireLocks(millis());
  if (!matches(relays.applied)) return relayFailure();
  return !hasFault(Fault::RELAY_ERROR);
}

void disableRelays() {
  commitState(RelayState::OFF);
}

// Read the applied output command, not the incoming radio request.
Direction getAppliedDirection() {
  if (relays.applied == RelayState::UP) return Direction::UP;
  if (relays.applied == RelayState::DOWN) return Direction::DOWN;
  return Direction::STOP;
}

// Called only for a fresh Work ON from a confirmed, rearmed owner.
bool applyDirection(Direction requested) {
  requireHealthyTimer();
  if (!checkRelays() || hasAnyFault()) {
    disableRelays();
    return false;
  }
  if (requested == Direction::STOP) {
    relays.restartBlocked = false;
    return commitState(RelayState::POWER);
  }
  if (requested != Direction::UP && requested != Direction::DOWN) return relayFailure();
  const RelayState target = requested == Direction::UP ? RelayState::UP : RelayState::DOWN;
  if (relays.applied == target) return true;  // Continuous motion, no new start.
  if (relays.applied != RelayState::POWER) {
    // Missing STOP or missing power preparation. Require two owner OFF frames.
    data.sequenceFault = true;
    cancelSelection();
    return false;
  }
  const bool recentStop = relays.lastDirection != Direction::STOP;
  const bool tooSoon = recentStop && (requested != relays.lastDirection ||
                                      millis() - relays.stoppedAt < SAME_DIRECTION_MS);
  if (relays.starting || relays.settling || tooSoon) relays.restartBlocked = true;
  // A held request cannot turn into a delayed launch. Wait for neutral.
  return relays.restartBlocked || commitState(target);
}
