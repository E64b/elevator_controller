#include "main.h"

// Fixed on-disk layout, independent of compiler padding. Words are little-endian.
// Bytes 0..1: signature, 2: version, 3: stand, 4: relay fault flag, 5..6: sequence, 7: CRC.
namespace {
struct Record {
  uint8_t bytes[8];

  uint8_t value() const { return bytes[4]; }
  uint16_t sequence() const { return bytes[5] | (uint16_t(bytes[6]) << 8); }
};

static_assert(RELAY_SLOT_A + sizeof(Record) <= RELAY_SLOT_B &&
              RELAY_SLOT_B + sizeof(Record) <= E2END + 1UL, "Invalid relay slots");

// Keep both relay records compatible with earlier firmware.
struct Journal {
  uint16_t slotA, slotB, signature;
  uint8_t version;

  bool readSlot(uint16_t address, Record& r) const {
    for (uint8_t i = 0; i < sizeof(r.bytes); ++i) r.bytes[i] = EEPROM.read(address + i);
    return r.bytes[0] == uint8_t(signature) &&
           r.bytes[1] == uint8_t(signature >> 8) &&
           r.bytes[2] == version && r.bytes[3] == RECEIVER_ID &&
           r.value() <= 1 &&
           r.bytes[7] == crc8(r.bytes, 7);
  }

  bool writeSlot(uint16_t address, uint8_t value, uint16_t sequence) const {
    Record r = {{uint8_t(signature), uint8_t(signature >> 8),
                      version, RECEIVER_ID, value,
                      uint8_t(sequence), uint8_t(sequence >> 8), 0}};
    r.bytes[7] = crc8(r.bytes, 7);

    // The low signature byte commits the record. Check invalidation first.
    EEPROM.update(address, 0);
    if (EEPROM.read(address) != 0) return false;
    for (uint8_t i = 1; i < sizeof(r.bytes); ++i) EEPROM.update(address + i, r.bytes[i]);
    EEPROM.update(address, r.bytes[0]);

    Record check;
    return readSlot(address, check) && check.value() == value && check.sequence() == sequence;
  }

  // Both copies must agree. Never fall back to a stale healthy record after a torn write.
  bool readPair(uint8_t& value, uint16_t& sequence) const {
    Record a, b;
    if (!readSlot(slotA, a) || !readSlot(slotB, b)) return false;
    if (a.value() != b.value() || uint16_t(a.sequence() + 1) != b.sequence()) return false;
    value = b.value();
    sequence = b.sequence();
    return true;
  }

  bool writePair(uint8_t value, uint16_t previous) const {
    // Keep the previous B record intact until A is committed and verified.
    if (!writeSlot(slotA, value, previous + 1)) return false;
    if (!writeSlot(slotB, value, previous + 2)) return false;
    uint8_t check;
    uint16_t sequence;
    return readPair(check, sequence) && check == value;
  }
};
constexpr Journal faults{RELAY_SLOT_A, RELAY_SLOT_B, RELAY_SIGNATURE, RELAY_FORMAT_VERSION};
}  // namespace

bool readRelayFault(bool& latched) {
  uint16_t sequence;
  uint8_t value;
  if (!faults.readPair(value, sequence)) {
    // Provision only two fully erased slots. Never repair a partial write,
    // a foreign stand ID or a damaged fault record on normal startup.
    for (uint8_t i = 0; i < sizeof(Record); ++i) {
      if (EEPROM.read(RELAY_SLOT_A + i) != 0xFF ||
          EEPROM.read(RELAY_SLOT_B + i) != 0xFF) return false;
    }
    // writePair verifies both records before startup can continue.
    if (!faults.writePair(0, 0)) return false;
    value = 0;
  }
  latched = value != 0;
  return true;
}

bool saveRelayFault() {
  uint16_t sequence;
  uint8_t value;
  if (!faults.readPair(value, sequence)) return false;
  if (value == 1 || faults.writePair(1, sequence)) return true;

  // If slot A could not even be invalidated, a stale healthy pair could
  // survive reset. Invalidate B independently. Never retry in the main loop.
  EEPROM.update(RELAY_SLOT_B, 0);
  return false;
}

#ifdef RELAY_SERVICE_STAND
bool initializeRelayRecords() {
  uint16_t sequence = 0;
  uint8_t value;
  if (faults.readPair(value, sequence) && !value) return true;
  return faults.writePair(0, sequence);
}
#endif
