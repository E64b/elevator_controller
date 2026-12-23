#include "main.h"

AutoControl autoControl;

bool autoTimeoutExpired(uint32_t now) {
  // Unsigned elapsed time also covers a millis() rollover during motion.
  return autoControl.state == AutoState::RUNNING &&
         now - autoControl.startedAt >= AUTO_TIMEOUT_MS;
}

void resetAuto(AutoStopReason reason) {
  // Only stopping an active Auto run can change the last stop reason.
  if (autoControl.state == AutoState::RUNNING) {
    autoControl.stopReason = reason;
  }
  autoControl.direction = Direction::STOP;
  autoControl.startedAt = 0;
  autoControl.state = hasAnyFault() ? AutoState::LOCKED : AutoState::IDLE;
}

void cancelAuto() {
  // The fault mask retains concurrent causes even when only one reason is shown.
  AutoStopReason reason = AutoStopReason::PERMISSION_LOST;
  if (hasFault(Fault::RELAY_ERROR)) reason = AutoStopReason::RELAY_FAULT;
  else if (hasFault(Fault::RADIO_OVERFLOW)) reason = AutoStopReason::RADIO_OVERFLOW;
  else if (hasFault(Fault::RADIO_TIMEOUT)) reason = AutoStopReason::RADIO_TIMEOUT;
  else if (hasFault(Fault::AUTO_TIMEOUT)) reason = AutoStopReason::LOCAL_TIMEOUT;
  else if (data.sequenceFault) reason = AutoStopReason::SEQUENCE_ERROR;
  resetAuto(reason);
}

// A timeout or reset must never count as a received Work OFF.
static bool allowPower() {
  if (ownership.ownerId == NO_OWNER || !data.linkActive ||
      command.panelId != ownership.ownerId) return false;

  if (!command.work) {
    processWorkOff();
    return false;
  }

  // Any addressed ON interrupts the two-frame recovery sequence.
  data.recoveryOffSeen = false;
  if (hasAnyFault()) return false;
  const bool stopped = command.direction == Direction::STOP;

  if (data.startup == StartupState::WAIT_ON) {
    if (!stopped) {
      data.startup = StartupState::WAIT_OFF;
      return false;
    }
    // A partial frame may be POWER OFF. Resolve it before energizing.
    data.powerPending = radioInputPending();
    if (data.powerPending) return false;
    ownership.state = OwnershipState::CONFIRMED;
    ownership.confirmationActive = false;
    data.startup = StartupState::READY;
  }
  // Recheck the deadline immediately before applying an active output.
  if (protection(millis())) return false;
  return data.startup == StartupState::READY &&
         ownership.state == OwnershipState::CONFIRMED && !hasAnyFault();
}

static bool applyMotion() {
  const Direction previous = getAppliedDirection();
  const bool running = autoControl.state == AutoState::RUNNING;

  // STOP always wins, including a STOP that changes the Auto bit.
  if (command.direction == Direction::STOP) {
    if (!applyDirection(Direction::STOP)) return false;
    if (running || !command.mode) resetAuto(AutoStopReason::MASTER_STOP);
    if (command.mode) autoControl.state = AutoState::ARMED;
    return true;
  }

  // A moving stand must see STOP before changing mode or reversing.
  if (previous != Direction::STOP && (running != command.mode ||
      (running && command.direction != autoControl.direction))) {
    data.sequenceFault = true;
    cancelSelection();
    return false;
  }

  if (!applyDirection(command.direction)) return false;
  const Direction applied = getAppliedDirection();
  // A blocked request can leave POWER on without enabling a direction.
  if (applied == Direction::STOP) return true;
  if (!command.mode) {
    if (autoControl.state == AutoState::ARMED) resetAuto(AutoStopReason::MASTER_STOP);
  } else if (!running) {
    // All preparation frames may have been lost. Only the output edge starts time.
    autoControl.state = AutoState::RUNNING;
    autoControl.direction = applied;
    autoControl.startedAt = millis();
    autoControl.stopReason = AutoStopReason::NONE;
  }
  return true;
}

void work() {
  if (!allowPower()) {
    disableRelays();
    if (!command.work) resetAuto(AutoStopReason::WORK_OFF);
    led.powerLed = false;
  } else {
    led.powerLed = applyMotion();
  }
  led.ledStateChange = true;
}
