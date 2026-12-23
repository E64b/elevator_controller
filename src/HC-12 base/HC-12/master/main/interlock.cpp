#include "main.h"

namespace {
struct Interlock {
  uint32_t startupAt = 0, powerAt = 0, stoppedAt = 0;
  bool starting = true, powered = false, settling = false, stopPending = false;
  Direction lastDirection = Direction::STOP;
};
Interlock locks;
}

void initInterlock() {
  locks = Interlock{};
  locks.startupAt = millis();
}

// Retire expired timers even during long idle periods across millis() wrap.
void updateInterlock(uint32_t now) {
  if (now - locks.startupAt >= STARTUP_LOCK_MS) locks.starting = false;
  if (now - locks.powerAt >= POWER_SETTLE_MS) locks.settling = false;
  if (!locks.stopPending && now - locks.stoppedAt >= REVERSE_MS) {
    locks.lastDirection = Direction::STOP;
  }
}

// Start settling only after the first Work ON frame has left the UART.
void powerFrameSent(bool enabled) {
  locks.powered = enabled;
  locks.settling = enabled;
  if (enabled) locks.powerAt = millis();
}

void rememberStop(Direction direction) {
  if (direction == Direction::STOP) return;
  locks.lastDirection = direction;
  locks.stopPending = true;
}

void stopBurstSent() {
  // POWER OFF can replace an unfinished STOP. Preserve the original direction.
  if (!locks.stopPending) return;
  locks.stopPending = false;
  locks.stoppedAt = millis();
}

bool startAllowed(Direction direction, uint32_t now) {
  updateInterlock(now);
  if (!locks.powered || locks.starting || locks.settling || locks.stopPending ||
      radioMotionBlocked()) return false;
  if (locks.lastDirection == Direction::STOP) return true;
  return direction == locks.lastDirection && now - locks.stoppedAt >= SAME_DIRECTION_MS;
}
