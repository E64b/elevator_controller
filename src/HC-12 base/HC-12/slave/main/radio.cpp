#include "main.h"

uint8_t crc8(const uint8_t *data, size_t length) {
  uint8_t crc = 0x00;
  uint8_t polynomial = 0x07;

  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (byte j = 0; j < 8; j++) {
      if (crc & 0x80) {
        crc = (crc << 1) ^ polynomial;
      } else {
        crc <<= 1;
      }
    }
  }
  return crc;
}

// Decode only after validating both direction bits and the Work flag.
static RadioCommand decodeCommand(const uint8_t* frame) {
  RadioCommand incoming;
  incoming.panelId = frame[1];
  incoming.selectedStands = (frame[2] & 0x0F) | ((frame[3] & 0x0F) << 4);
  if (frame[2] & 0x10) incoming.direction = Direction::UP;
  if (frame[2] & 0x20) incoming.direction = Direction::DOWN;
  incoming.mode = frame[3] & 0x10;
  incoming.work = frame[3] & 0x20;
  return incoming;
}

// The header is SOF followed by a valid panel ID. A single 0x55 can
// also appear inside the payload and must not restart reception.
static bool validFrame(const uint8_t* frame) {
  if (frame[0] != PACKET_SOF || (frame[1] != PANEL_1_ID && frame[1] != PANEL_2_ID)) return false;
  if ((frame[2] & 0xC0) != 0x40 || (frame[3] & 0xC0) != 0x40) return false;
  const uint8_t direction = frame[2] & 0x30;
  if (direction == 0x30) return false;
  if (!(frame[3] & 0x20) && (direction || (frame[3] & 0x10))) return false;
  return crc8(frame, PACKET_SIZE) == frame[PACKET_SIZE];
}

static uint8_t used = 0;

bool radioInputPending() {
  // A partial frame may still turn out to be the owner's POWER OFF.
  return used != 0 || HC12.available() > 0;
}

void resetRadioInput() {
  data.powerPending = false;
  used = 0;  // Drop any partial frame along with the AVR SoftwareSerial queue.
  HC12.stopListening();
  HC12.listen();
}

bool receiveRadio() {
  // The fifth byte terminates a fixed-length frame. Slide by one byte
  // on failure so a truncated frame cannot consume the next valid header.
  static uint8_t frame[FRAME_SIZE];
  static uint32_t lastByte = 0;
  if (used && millis() - lastByte >= RADIO_FRAME_GAP_MS) used = 0;

  // Inspect the entire queued batch before allowing a new output to turn on.
  // A fixed snapshot bounds the loop even if more bytes keep arriving.
  bool pending = false;
  bool powerOff = false;
  for (int remaining = HC12.available(); remaining > 0; --remaining) {
    const int value = HC12.read();
    if (value < 0) break;
    if (!used && value != PACKET_SOF) continue;
    lastByte = millis();
    frame[used++] = uint8_t(value);
    if (used < sizeof(frame)) continue;

    if (!validFrame(frame)) {
      for (uint8_t i = 1; i < sizeof(frame); ++i) frame[i - 1] = frame[i];
      --used;
      continue;
    }

    used = 0;
    const RadioCommand incoming = decodeCommand(frame);
    // Do not let a late frame hide a gap crossed while parsing.
    const uint32_t receivedAt = millis();
    if (protection(receivedAt)) return false;
    if (!acceptOwner(incoming)) {
      // Deselecting the stand cancels any queued start. A peer cannot do this.
      if (!data.linkActive) pending = false;
      continue;
    }

    // A newer addressed command supersedes any deferred start. Peer frames
    // and invalid frames never refresh the original owner's deadline.
    data.powerPending = false;
    data.linkActive = true;
    data.msgTime = receivedAt;
    updateConfirmation(receivedAt);
    if (protection(millis())) return false;
    if (!incoming.work) {
      // Apply every OFF immediately so two real OFFs can still rearm the stand.
      command = incoming;
      work();
      powerOff = true;
      pending = false;
      continue;
    }

    // Even a suppressed ON breaks a pair of consecutive OFF frames.
    data.recoveryOffSeen = false;
    if (powerOff) {
      command = incoming;  // Keep the last actual Work flag for link supervision.
      if (incoming.direction != Direction::STOP) data.startup = StartupState::WAIT_OFF;
      continue;
    }
    if (incoming.direction != Direction::STOP) {
      // A queued STOP wins in either order. Never replay a suppressed start.
      if (pending && command.direction == Direction::STOP) continue;
      // These frames cannot start a direction. Run the existing startup,
      // reversal and mode checks before a later STOP can hide a violation.
      if (data.startup != StartupState::READY || getAppliedDirection() != Direction::STOP) {
        command = incoming;
        work();
        continue;
      }
      // Do not collapse conflicting motion commands into a valid start.
      if (pending && (command.direction != incoming.direction || command.mode != incoming.mode)) {
        data.sequenceFault = true;
        cancelSelection();
        pending = false;
        continue;
      }
    }
    command = incoming;
    pending = true;
  }
  // Reuse the original neutral command only after checking the whole queue.
  // work() will recheck ownership, faults and the startup interlock.
  return (pending || (data.powerPending && !radioInputPending())) && !protection(millis());
}
