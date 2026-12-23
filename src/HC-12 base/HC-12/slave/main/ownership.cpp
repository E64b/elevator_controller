#include "main.h"

void cancelSelection() {
  // Check the last real command BEFORE clearing it. A local shutdown,
  // reset or link loss during Work must never simulate a received OFF.
  ownership.releasePending = idleCommandAccepted();
  data.recoveryOffSeen = false;
  disableRelays();
  cancelAuto();
  ownership.confirmationActive = false;
  data.linkActive = false;
  data.powerPending = false;
  data.startup = StartupState::WAIT_OFF;
  command = RadioCommand{};
  led.powerLed = false;
  led.ledStateChange = true;
}

bool acceptOwner(const RadioCommand& incoming) {
  // A persistent relay or storage fault prevents a new claim.
  if (hasFault(Fault::STORAGE_ERROR)) return false;
  if (hasFault(Fault::RELAY_ERROR) && ownership.state != OwnershipState::CONFIRMED) return false;
  if (ownership.ownerId && ownership.ownerId != incoming.panelId) return false;
  if (!(incoming.selectedStands & STAND_MASK)) {
    // Frames for other groups do not extend an existing release deadline.
    if (data.linkActive) cancelSelection();
    return false;
  }

  // Only an addressed frame from this owner can cancel the countdown.
  ownership.releasePending = false;
  if (ownership.state == OwnershipState::FREE) {
    ownership.ownerId = incoming.panelId;
    ownership.state = OwnershipState::TEMPORARY;
  }

  return true;
}

void updateConfirmation(uint32_t now) {
  if (ownership.state == OwnershipState::TEMPORARY) {
    // Only an addressed frame can complete the interval. Silence cannot.
    if (!ownership.confirmationActive) {
      ownership.confirmationStart = now;
      ownership.confirmationActive = true;
    } else if (now - ownership.confirmationStart >= OWNER_CONFIRM_MS) {
      // Keep the existing distinction for release after a single OFF.
      ownership.state = OwnershipState::CONFIRMED;
      ownership.confirmationActive = false;
    }
  }
}

void updateOwnerRelease() {
  // Process incoming frames first so a returning owner can cancel release.
  if (!ownership.releasePending || data.linkActive || hasAnyFault() ||
      millis() - data.msgTime < OWNER_RELEASE_MS) return;

  disableRelays();
  if (hasAnyFault()) return;
  ownership = Ownership{};
  led = LEDS{};
  led.ledStateChange = true;
}
