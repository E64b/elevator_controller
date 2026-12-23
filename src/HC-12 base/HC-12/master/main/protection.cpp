#include "main.h"

MotionBlock getMotionBlock() {
  if (data.error) return MotionBlock::ERROR_ACTIVE;
  if (!data.radioReady) return MotionBlock::RADIO_NOT_READY;
  if (key.selectedStands == 0) return MotionBlock::NO_STANDS;
  if (!key.keyWork) return MotionBlock::WORK_DISABLED;
  if (key.selectedStands != data.lockedStands) return MotionBlock::GROUP_MISMATCH;
  return MotionBlock::NONE;
}

bool canMove() {
  return getMotionBlock() == MotionBlock::NONE;
}

void stopMotion(AutoStopReason reason) {
  // Only an active cycle owns the result. Subsequent manual releases must
  // neither erase it nor disarm a newly selected Auto mode.
  if (data.autoMode) {
    if (data.error) reason = AutoStopReason::CONTROLLER_ERROR;
    else if (!canMove()) reason = AutoStopReason::PERMISSION_LOST;
    data.autoStopReason = reason;
    key.keyMode = false;
  }
  rememberStop(key.direction);
  // Queue once on the moving-to-stopped edge, including manual release.
  if (key.direction != Direction::STOP || data.autoMode) requestRadioStop();
  key.direction = Direction::STOP;
  data.autoMode = false;
}

void disableWork() {
  // Check before clearing the lock, including a fault on the same loop as OFF.
  if (key.keyWork && (!data.lockedStands || key.selectedStands != data.lockedStands)) {
    data.error = true;
  }
  if (data.lockedStands && key.selectedStands != data.lockedStands) {
    key.selectedStands = data.lockedStands;
  }
  // A fast group edit must not remove the old recipients from the OFF frame.
  requestRadioPowerOff(data.lockedStands);
  stopMotion(AutoStopReason::WORK_OFF);
  key.keyWork = false;
  key.keyMode = false;
  data.lockedStands = 0;
}

void toggleWork() {
  if (key.keyWork) {
    disableWork();
    return;
  }

  // Power-up is a separate operator action and always starts in manual mode.
  if (!data.radioReady || radioMotionBlocked() || data.error || !key.selectedStands || key.direction != Direction::STOP ||
      data.autoMode || data.lockedStands) return;
  // Confirmation sends only neutral frames. A separate press enables Work.
  if (data.selectionPending) {
    data.selectionPending = false;
    requestWorkPrepare();
    return;
  }
  data.lockedStands = key.selectedStands;
  key.keyMode = false;
  key.keyWork = true;
}

void requestMotion(Direction requested, uint32_t now) {
  // A rejected press cannot become valid later merely by holding the button.
  if (radioMotionBlocked() || !canMove() || key.direction != Direction::STOP || data.autoMode ||
      (requested != Direction::UP && requested != Direction::DOWN)) {
    stopMotion();
    lockKeyboardUntilRelease();
    return;
  }
  if (!startAllowed(requested, now)) {
    lockKeyboardUntilRelease(true);
    return;
  }
  key.direction = requested;
  if (key.keyMode) startAutoMotion(now);
}

Direction getAuthorizedDirection() {
  // Recheck the live state at the radio boundary, including the Auto latch.
  if (radioMotionBlocked() || !canMove() || key.keyMode != data.autoMode) return Direction::STOP;
  // The deadline can pass between the main loop check and packet creation.
  if (data.autoMode) autoMode();
  return key.direction;
}

void motionProtection() {
  // Check the group even while stopped. Loss of Work must clear the old
  // request before permission can be restored.
  if (data.error || (key.keyWork && !canMove()) || (!key.keyWork && data.lockedStands)) {
    disableWork();
    lockKeyboardUntilRelease();
    return;
  }

  if (!key.keyWork) key.keyMode = false;
  if ((key.direction != Direction::STOP && (!canMove() || key.keyMode != data.autoMode)) ||
      (data.autoMode && key.direction == Direction::STOP)) {
    stopMotion(AutoStopReason::PERMISSION_LOST);
    lockKeyboardUntilRelease();
  }
}
