#include "main.h"

enum class RadioPriority : uint8_t { NORMAL, WORK_PREPARE, AUTO_PREPARE, STOP, POWER_OFF };

struct RadioData {
  uint32_t lastTransmission = 0;
  uint8_t nextInterval = 0;
  uint8_t lastGroup = 0;
  bool lastPower = false;
  Direction lastDirection = Direction::STOP;
  RadioPriority priority = RadioPriority::NORMAL;
  uint8_t pendingStands = 0;
  uint8_t remainingFrames = 0;
  bool prepareAfterOff = false;  // Finish sending OFF to the original group first.
};

static RadioData radio;

bool radioMotionBlocked() {
  return radio.priority != RadioPriority::NORMAL;
}

void requestWorkPrepare() {
  if (key.keyWork || data.error) return;
  if (radio.priority == RadioPriority::POWER_OFF) {
    radio.prepareAfterOff = key.selectedStands != 0;
    return;
  }
  if (radioMotionBlocked() && radio.priority != RadioPriority::WORK_PREPARE) return;

  // Restart on every edit so every new group gets the full neutral burst.
  radio.pendingStands = key.selectedStands;
  radio.priority = key.selectedStands ? RadioPriority::WORK_PREPARE : RadioPriority::NORMAL;
  radio.remainingFrames = key.selectedStands ? RADIO_WORK_PREPARE_COUNT : 0;
  radio.nextInterval = RADIO_MIN_INTERVAL_MS;
}

void requestAutoPrepare() {
  // Preparation may never replace a pending STOP or POWER OFF.
  if (radioMotionBlocked() || !canMove() || !key.keyMode ||
      key.direction != Direction::STOP || data.autoMode) return;
  radio.priority = RadioPriority::AUTO_PREPARE;
  radio.pendingStands = data.lockedStands;
  radio.remainingFrames = RADIO_AUTO_PREPARE_COUNT;
  radio.nextInterval = RADIO_MIN_INTERVAL_MS;
}

void requestRadioStop() {
  // A repeated stop must neither restart the burst nor downgrade OFF.
  if (radio.priority == RadioPriority::STOP ||
      radio.priority == RadioPriority::POWER_OFF || !data.lockedStands) return;
  if (radio.priority == RadioPriority::AUTO_PREPARE) key.keyMode = false;
  radio.priority = RadioPriority::STOP;
  radio.pendingStands = data.lockedStands;
  radio.remainingFrames = RADIO_STOP_COUNT;
  radio.nextInterval = RADIO_MIN_INTERVAL_MS;
}

void requestRadioPowerOff(uint8_t stands) {
  // Capture the original recipients before Work releases the group lock.
  if (!stands || radio.priority == RadioPriority::POWER_OFF) return;
  radio.priority = RadioPriority::POWER_OFF;
  radio.pendingStands = stands;
  radio.remainingFrames = RADIO_POWER_OFF_COUNT;
  radio.nextInterval = RADIO_MIN_INTERVAL_MS;
}

static uint8_t crc8(const uint8_t* bytes, uint8_t length) {
  uint8_t crc = 0;
  while (length--) {
    crc ^= *bytes++;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x80) ? (crc << 1) ^ 0x07 : crc << 1;
    }
  }
  return crc;
}

static void writeFrame(uint8_t group, Direction direction, bool power, bool mode) {
  // Legacy wire format: SOF, panel ID, two tagged data bytes and CRC-8.
  uint8_t packet[PACKET_SIZE + 1];
  packet[0] = PACKET_SOF;
  packet[1] = TRANSMITTER_ID;
  packet[2] = 0x40 | (group & 0x0F);
  packet[3] = 0x40 | (group >> 4);
  if (power) {
    packet[3] |= 0x20;
    if (mode) packet[3] |= 0x10;
    if (direction == Direction::UP) packet[2] |= 0x10;
    if (direction == Direction::DOWN) packet[2] |= 0x20;
  }
  packet[PACKET_SIZE] = crc8(packet, PACKET_SIZE);
  HC12.write(packet, sizeof(packet));
}

void sender() {
  // Never send binary frames while configuring a local or unverified module.
  if (!data.radioReady || data.selectionPending) return;

  // Recheck the deadline before choosing the priority. A timeout can queue STOP.
  Direction direction = getAuthorizedDirection();
  if (radio.lastDirection != Direction::STOP && direction != Direction::STOP &&
      direction != radio.lastDirection) {
    // Defensive interlock if a future caller bypasses the keyboard release.
    stopMotion();
    lockKeyboardUntilRelease(true);
    direction = Direction::STOP;
  }

  // An input fault can disarm Auto while its preparation is still pending.
  if (radio.priority == RadioPriority::AUTO_PREPARE && !key.keyMode) requestRadioStop();
  const bool preparingAuto = radio.priority == RadioPriority::AUTO_PREPARE;
  const bool preparingWork = radio.priority == RadioPriority::WORK_PREPARE;
  const bool critical = radioMotionBlocked();
  const uint8_t group = critical ? radio.pendingStands : key.selectedStands;
  if (!group) {
    radio.lastGroup = 0;
    return;
  }

  const bool power = !preparingWork && radio.priority != RadioPriority::POWER_OFF && canMove();
  // Expedite new selections and Work changes, but never shorten a repeat.
  const bool changed = !critical && (group != radio.lastGroup || power != radio.lastPower);
  const uint8_t wait = changed ? RADIO_MIN_INTERVAL_MS : radio.nextInterval;
  const uint32_t now = millis();
  if (now - radio.lastTransmission < wait) return;

  if (critical || !power) direction = Direction::STOP;
  requireHealthyTimer();
  radio.lastTransmission = now;
  writeFrame(group, direction, power, (!critical || preparingAuto) && key.keyMode);
  radio.lastGroup = group;
  if (power != radio.lastPower) powerFrameSent(power);
  radio.lastPower = power;
  radio.lastDirection = direction;

  // A completed UART write does not acknowledge delivery to the stands.
  if (critical && --radio.remainingFrames == 0) {
    radio.priority = RadioPriority::NORMAL;
    radio.pendingStands = 0;
    // Preparation has no stop edge. Early presses are already locked by keys().
    if (!preparingAuto && !preparingWork) {
      stopBurstSent();
      finishRadioBurst();
      if (radio.prepareAfterOff) {
        radio.prepareAfterOff = false;
        requestWorkPrepare();
        return;  // Keep the minimum gap before preparing the edited group.
      }
    }
  }
  // Resume the normal Work-dependent period immediately after the final repeat.
  radio.nextInterval = radioMotionBlocked() ? RADIO_RETRY_MS
                                           : (power ? RADIO_ACTIVE_MS : RADIO_IDLE_MS);
}
