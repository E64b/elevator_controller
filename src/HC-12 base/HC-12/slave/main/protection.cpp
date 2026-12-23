#include "main.h"

bool hasFault(Fault fault) {
  return (data.faultMask & static_cast<uint8_t>(fault)) != 0;
}

bool hasAnyFault() {
  return data.faultMask != 0 || data.sequenceFault;
}

void setFault(Fault fault) {
  // Latch the cause before cancellation so a fault cannot arm auto-release.
  data.faultMask |= static_cast<uint8_t>(fault);
  cancelSelection();
}

bool idleCommandAccepted() {
  // One neutral OFF can release a temporary claim, but cannot authorize POWER.
  const bool temporaryIdle = ownership.state == OwnershipState::TEMPORARY &&
                             data.startup == StartupState::WAIT_OFF && data.recoveryOffSeen;
  return data.linkActive && !hasAnyFault() &&
         (data.startup == StartupState::WAIT_ON || temporaryIdle) &&
         ownership.ownerId != NO_OWNER && command.panelId == ownership.ownerId &&
         !command.work && !command.mode && command.direction == Direction::STOP;
}

void processWorkOff() {
  // Called only for a newly validated OFF from the assigned panel.
  // WAIT_OFF after reset or cancellation needs two fresh neutral frames.
  // Repeated OFFs in WAIT_ON must not restart this handshake.
  const bool needsPair = data.startup == StartupState::WAIT_OFF;
  data.startup = StartupState::WAIT_OFF;
  if (command.mode || command.direction != Direction::STOP) {
    data.recoveryOffSeen = false;
    return;
  }
  constexpr uint8_t recoverable = uint8_t(Fault::RADIO_TIMEOUT) |
                                  uint8_t(Fault::RADIO_OVERFLOW) |
                                  uint8_t(Fault::AUTO_TIMEOUT);
  if (needsPair || data.sequenceFault || (data.faultMask & recoverable)) {
    if (!data.recoveryOffSeen) {
      data.recoveryOffSeen = true;
      return;
    }
    data.sequenceFault = false;
    // Never clear a storage or hardware fault through the radio.
    data.faultMask &= ~recoverable;
  }
  data.recoveryOffSeen = false;
  if (!hasAnyFault()) data.startup = StartupState::WAIT_ON;
}

bool protection(uint32_t now) {
  // Snapshot all deadlines before a relay failure or cancellation resets them.
  const bool timedOut = autoTimeoutExpired(now);
  const bool overflow = HC12.overflow();
  const bool idle = idleCommandAccepted();
  // Keep the 350 ms deadline for the second OFF even on a temporary claim.
  const uint32_t limit = idle && data.startup == StartupState::WAIT_ON
                             ? RADIO_IDLE_TIMEOUT_MS : RADIO_ACTIVE_TIMEOUT_MS;
  const bool expired = data.linkActive && now - data.msgTime >= limit;
  const bool relayWasLatched = hasFault(Fault::RELAY_ERROR);
  const bool newRelayFault = !checkRelays() && !relayWasLatched;
  if (!overflow && !expired && !timedOut && !newRelayFault) return false;

  // Preserve concurrent causes and drop stale input before accepting recovery.
  if (overflow && ownership.ownerId != NO_OWNER) data.faultMask |= uint8_t(Fault::RADIO_OVERFLOW);
  if (expired && !idle) data.faultMask |= uint8_t(Fault::RADIO_TIMEOUT);
  if (timedOut) data.faultMask |= uint8_t(Fault::AUTO_TIMEOUT);
  if (expired || timedOut || newRelayFault || (overflow && ownership.ownerId != NO_OWNER)) {
    cancelSelection();
  }
  resetRadioInput();
  return true;
}
