#include "main.h"

// Called once for an accepted direction press. Arming and holding do not
// consume or extend the run time.
void startAutoMotion(uint32_t now) {
  data.autoTimer = now;
  data.autoStopReason = AutoStopReason::NONE;
  data.autoMode = true;
}

bool autoTimeoutExpired(uint32_t now) {
  // Unsigned elapsed time also works when millis() wraps during a run.
  return data.autoMode && now - data.autoTimer >= AUTO_TIMEOUT_MS;
}

void autoMode() {
  if (!data.autoMode) return;

  // A fault takes precedence over a simultaneous timeout. The protection
  // module also removes Work when the group or controller is unhealthy.
  if (!canMove() || !key.keyMode || key.direction == Direction::STOP) {
    stopMotion(AutoStopReason::PERMISSION_LOST);
  } else if (autoTimeoutExpired(millis())) {
    stopMotion(AutoStopReason::TIMEOUT);
  } else {
    return;
  }
  lockKeyboardUntilRelease(data.autoStopReason == AutoStopReason::TIMEOUT);
}
