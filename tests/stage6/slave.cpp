#include "main.ino"
#include "relays.cpp"
#include "auto.cpp"
#include "radio.cpp"
#include "ownership.cpp"
#include "protection.cpp"
#include "leds.cpp"
#include "storage.cpp"
#include "watchdog.cpp"
#include "hc12.cpp"

// Construct the five-byte wire frame independently of the sender scheduler.
Bytes frame(int panel, int g, bool power = false, Direction d = Direction::STOP,
            bool mode = false) {
  Bytes b = {0x55, byte(panel), byte(0x40 | (g & 15)), byte(0x40 | (g >> 4)),
             0};
  if (power) b[3] |= 0x20;
  if (mode) b[3] |= 0x10;
  if (d == Direction::UP) b[2] |= 0x10;
  if (d == Direction::DOWN) b[2] |= 0x20;
  b[4] = crc8(b.data(), 4);
  return b;
}
void digitalWrite(int p, int v) {
  assert(p < 5 || p > 7);
  // Inject a late AT reply as SET returns high, before RX is cleared.
  if (p == HC_SET_PIN && v == HIGH && HC12.active) {
    HC12.q.push_back(0x55);
    HC12.over = true;
  }
  pins[p] = v;
}
void syncPins() {
  for (int i = 5; i <= 7; i++) pins[i] = bitRead(PORTD, i);
}
void off() {
  syncPins();
  assert(!pins[7] && !pins[5] && !pins[6]);
}
void reset(void (*configure)() = nullptr) {
  for (auto& x : pins) x = 0;
  t = 0;
  writes = 0;
  command = {};
  autoControl = {};
  data = {};
  ownership = {};
  led = {};
  HC12 = SoftwareSerial(9, 10);
  if (configure) configure();
  PORTD = 0x1B;
  DDRD = 3;
  TCCR0A = 3;
  setup();
  off();
  assert(data.startup == StartupState::WAIT_OFF);
  assert(pins[HC_SET_PIN] == HIGH && !HC12.available() && !HC12.over);
  assert(limit == 250);
}
void feed(Bytes b, uint32_t dt = 50) {
  t += dt;
  HC12.q.insert(HC12.q.end(), b.begin(), b.end());
  loop();
  syncPins();
  assert((PORTD & 31) == 27 && (DDRD & 31) == 3 && (TCCR0A & 15) == 3);
}
using S = OwnershipState;
using D = Direction;
#ifdef RELAY_SERVICE_STAND
int main() {
  EEPROM.cells.fill(255);
  reset();
  assert(limit == 250 && pins[2] && pins[3] && !HC12.active &&
         HC12.commands == 0);
  for (int i = 0; i < 1000; i++) {
    delay(10);
    loop();
    off();
  }
  reset();
  assert(!writes && pins[3]);
  checkShutdown(3);
  off();
  printf("Service %d: completion, idle watchdog and no output PASS\n",
         STAND_ID);
}
#else
// Test the real startup path with scripted HC-12 replies.
using Error = RadioError;
enum class Scenario {
  Normal,
  BadProbe,
  BadBaud,
  WrongMode,
  WrongChannel,
  WrongPower,
  AllWrong,
  LostAck,
  Stuck,
  Overflow,
  TooLong,
  Partial,
  Timeout,
  Lines
};
static Scenario scenario;
static int modeQueries, channelQueries, powerQueries;
const char* scriptedReply(const char* cmd, const char* normal) {
  assert(pins[HC_SET_PIN] == LOW && !(PORTD & 0xE0));
  bool all = scenario == Scenario::AllWrong;
  if (!strcmp(cmd, "AT")) {
    switch (scenario) {
      case Scenario::BadProbe:
        return "ERROR";
      case Scenario::Overflow:
        HC12.over = true;
        return "";
      case Scenario::TooLong:
        return "01234567890123456789012345";
      case Scenario::Partial:
        return "O";
      case Scenario::Timeout:
        HC12.advance = 150;
        return "O";
      case Scenario::Lines:
        return "OK\r\n";
      default:
        break;
    }
  }
  if (!strcmp(cmd, "AT+RB") && scenario == Scenario::BadBaud) return "OK+B4800";
  if (!strcmp(cmd, "AT+RF") && ++modeQueries == 1 &&
      (all || scenario == Scenario::WrongMode))
    return "OK+FU1";
  if (!strcmp(cmd, "AT+RC")) {
    ++channelQueries;
    if (scenario == Scenario::Stuck ||
        (channelQueries == 1 && (all || scenario == Scenario::LostAck ||
                                 scenario == Scenario::WrongChannel)))
      return "OK+RC005";
  }
  if (!strcmp(cmd, "AT+C001") && scenario == Scenario::LostAck) return "";
  if (!strcmp(cmd, "AT+RP") && ++powerQueries == 1 &&
      (all || scenario == Scenario::WrongPower))
    return "OK+RP:+14dBm";
  return normal;
}
void testRadio(const Image& saved, int id) {
  const auto offFrame = frame(id, STAND_MASK);
  const auto on = frame(id, STAND_MASK, true);
  const auto up = frame(id, STAND_MASK, true, D::UP);
  auto start = [&](Scenario s, Error expected, int commands) {
    EEPROM.cells = saved;
    // Legacy values, including firstInit=true, must never skip verification.
    EEPROM.cells[0] = 1;
    EEPROM.cells[1] = 1;
    auto image = EEPROM.cells;
    modeQueries = channelQueries = powerQueries = 0;
    scenario = s;
    reset([] { HC12.overrideReply = scriptedReply; });
    assert(HC12.commands == commands && data.radioError == expected &&
           ownership.ownerId == NO_OWNER);
    assert(data.radioReady == (expected == Error::NONE) &&
           hasFault(Fault::RADIO_INIT) == !data.radioReady);
    assert(!writes && EEPROM.cells == image);
    assert(!initHC12() && HC12.commands == commands);
    if (expected != Error::NONE) {
      feed(offFrame);
      feed(offFrame);
      feed(on);
      feed(up);
      assert(!data.linkActive && hasFault(Fault::RADIO_INIT));
      off();
    }
  };
  // 1-5, 15, 17-18, 22. Check exact query sequence, CR/LF and quiet
  // termination.
  start(Scenario::Normal, Error::NONE, 5);
  const std::vector<std::string> queries = {"AT", "AT+RB", "AT+RF", "AT+RC",
                                            "AT+RP"};
  assert(HC12.log == queries);
  start(Scenario::Lines, Error::NONE, 5);
  start(Scenario::BadProbe, Error::INVALID_RESPONSE, 3);
  start(Scenario::BadBaud, Error::BAUD_RATE_ERROR, 4);
  // 6-12, 16. Confirm the settings after every write, including a lost ACK.
  start(Scenario::WrongMode, Error::NONE, 7);
  assert(modeQueries == 2 && HC12.log[3] == "AT+FU3");
  start(Scenario::WrongChannel, Error::NONE, 7);
  assert(channelQueries == 2 && HC12.log[4] == "AT+C001");
  start(Scenario::WrongPower, Error::NONE, 7);
  assert(powerQueries == 2 && HC12.log[5] == "AT+P8");
  start(Scenario::AllWrong, Error::NONE, 11);
  const std::vector<std::string> corrections = {
      "AT",      "AT+RB", "AT+RF", "AT+FU3", "AT+RF", "AT+RC",
      "AT+C001", "AT+RC", "AT+RP", "AT+P8",  "AT+RP"};
  assert(HC12.log == corrections);
  start(Scenario::LostAck, Error::NONE, 7);
  assert(channelQueries == 2);
  start(Scenario::Stuck, Error::CHANNEL_ERROR, 12);
  assert(channelQueries == 6);
  // 13-14. Distinguish an invalid short reply, a deadline and an overflow.
  start(Scenario::Overflow, Error::BUFFER_OVERFLOW, 3);
  start(Scenario::TooLong, Error::BUFFER_OVERFLOW, 3);
  start(Scenario::Partial, Error::INVALID_RESPONSE, 3);
  start(Scenario::Timeout, Error::RESPONSE_TIMEOUT, 3);
  // 3 and 19-23. No response must block all frames but leave WDT supervision
  // running.
  EEPROM.cells = saved;
  reset([] { HC12.absent = true; });
  assert(HC12.commands == 3 && data.radioError == Error::NO_RESPONSE &&
         !data.radioReady);
  auto previousFeeds = feeds;
  for (int n = 0; n < 100; n++) {
    advanceTime(50);
    feed({}, 50);
  }
  assert(feeds > previousFeeds && HC12.commands == 3 &&
         hasFault(Fault::RADIO_INIT));
  feed(offFrame);
  feed(offFrame);
  feed(on);
  feed(up);
  off();
  assert(!data.linkActive && ownership.ownerId == NO_OWNER && !writes &&
         EEPROM.cells == saved);
  assert(saveRelayFault());
  auto latched = EEPROM.cells;
  reset([] { HC12.absent = true; });
  assert(hasFault(Fault::RELAY_ERROR) && hasFault(Fault::RADIO_INIT) &&
         EEPROM.cells == latched);
  reset();
  assert(data.radioReady && hasFault(Fault::RELAY_ERROR) &&
         !hasFault(Fault::RADIO_INIT));
  feed(offFrame);
  feed(offFrame);
  feed(on);
  off();
  // 24-28. Service firmware is tested separately. Verify recovery with both
  // panel IDs.
  EEPROM.cells = saved;
  reset([] { HC12.slow = true; });
  assert(HC12.commands == 33 && t < 8000 && data.radioReady && !hasAnyFault());
  printf(
      "Stand %d panel %d: HC-12 slow boot %u ms model, 33 transactions PASS\n",
      STAND_ID, id, t);
  reset([] { HC12.absent = true; });
  reset();
  assert(!hasAnyFault() && data.radioReady);
  feed(offFrame);
  feed(on);
  off();
  feed(offFrame);
  feed(offFrame);
  feed(on);
  assert(pins[7]);
  for (int n = 0; n < 6; n++) feed(on, 250);
  feed(up);
  assert(pins[5]);
  feed(offFrame);
  off();
  printf(
      "Stand %d panel %d: HC-12 queries, corrections, faults, WDT and recovery "
      "PASS\n",
      STAND_ID, id);
}

// Check the actual LED pin levels, including the inactive panel.
void checkLeds(int panel, bool green) {
  assert(pins[BUSY_1_LED] == (panel == PANEL_1_ID));
  assert(pins[BUSY_2_LED] == (panel == PANEL_2_ID));
  assert(pins[POWER_LED] == (green ? HIGH : LOW));
}

void testPendingPower(const Image& freeImage, int id) {
  const auto sel = frame(id, STAND_MASK), on = frame(id, STAND_MASK, true);
  const auto peerOff = frame(3 - id, STAND_MASK);
  const auto peerUp = frame(3 - id, STAND_MASK, true, D::UP);
  auto start = [&](Bytes bytes) {
    EEPROM.cells = freeImage;
    reset();
    feed(sel);
    feed(sel);
    // Queue bytes immediately after the receiver takes its snapshot.
    HC12.afterRead = bytes;
    PORTD.raised = 0;
    feed(on);
    assert(!writes && HC12.afterRead.empty() && data.powerPending);
    assert(ownership.ownerId == id && ownership.state == S::TEMPORARY);
    assert(!(PORTD.raised & 224));
    off();
  };
  auto canceled = [] {
    feed({}, 1);
    assert(!data.powerPending && !(PORTD.raised & 224));
    off();
  };
  auto badOff = sel;
  badOff.back() ^= 1;
  for (auto bytes : {peerOff, peerUp, badOff, Bytes{0x12, 0x34}}) {
    start(bytes);
    const auto received = data.msgTime;
    feed({}, 1);
    // A bad CRC can leave a partial header until the inter-byte timeout.
    if (data.powerPending) feed({}, RADIO_FRAME_GAP_MS);
    assert(data.msgTime == received && !data.powerPending && !hasAnyFault());
    assert(data.startup == StartupState::READY && (PORTD & 224) == 128);
    assert((PORTD.raised & 224) == 128);
  }
  // An OFF header already behind ON must prevent any early POWER pulse.
  EEPROM.cells = freeImage;
  reset();
  feed(sel);
  feed(sel);
  auto partial = on;
  partial.insert(partial.end(), sel.begin(), sel.begin() + 2);
  PORTD.raised = 0;
  feed(partial);
  assert(data.powerPending && !writes);
  feed(Bytes(sel.begin() + 2, sel.end()), 5);
  canceled();
  start(peerOff);
  feed(Bytes(sel.begin(), sel.begin() + 2), 1);
  assert(data.powerPending && !(PORTD.raised & 224));
  feed(Bytes(sel.begin() + 2, sel.end()), 5);
  canceled();
  start(sel);
  feed(on, 1);  // OFF wins even if a repeated ON follows in the same batch.
  canceled();
  start(peerUp);
  feed(sel, 1);
  canceled();
  start(frame(id, 255 ^ STAND_MASK));
  canceled();
  assert(!data.linkActive);
  start(frame(id, STAND_MASK, true, D::DOWN));
  canceled();
  assert(data.startup == StartupState::WAIT_OFF);
  start(peerOff);
  HC12.over = true;
  canceled();
  assert(hasFault(Fault::RADIO_OVERFLOW));
  start(peerOff);
  feed({}, RADIO_ACTIVE_TIMEOUT_MS - (millis() - data.msgTime));
  canceled();
  assert(hasFault(Fault::RADIO_TIMEOUT));
  start(peerOff);
  reset();
  canceled();
  assert(data.startup == StartupState::WAIT_OFF);
  printf("Stand %d panel %d: POWER during RX, peer traffic, OFF priority and cancellation PASS\n",
         STAND_ID, id);
}

void testRadioPriority(const Image& saved, int id) {
  const auto offFrame = frame(id, STAND_MASK), stop = frame(id, STAND_MASK, true);
  const auto peerStop = frame(3 - id, STAND_MASK, true), peerOff = frame(3 - id, STAND_MASK);
  const auto peerMove = frame(3 - id, STAND_MASK, true, D::UP);
  auto badStop = stop, badOff = offFrame;
  badStop.back() ^= 1;
  badOff.back() ^= 1;
  auto batch = [](std::initializer_list<Bytes> frames) {
    Bytes queued;
    for (const auto& f : frames) queued.insert(queued.end(), f.begin(), f.end());
    PORTD.raised = 0;
    feed(queued);
    assert(!HC12.available());
  };
  auto ready = [&]() {
    EEPROM.cells = saved;
    reset();
    t = 2500;
    batch({offFrame, peerMove, offFrame});
    assert(data.startup == StartupState::WAIT_ON);
    feed(stop);
    feed(stop, 300);
    assert((PORTD & 224) == 128);
  };
  for (auto direction : {D::UP, D::DOWN}) {
    for (bool automatic : {false, true}) {
      auto move = frame(id, STAND_MASK, true, direction, automatic);
      ready();
      batch({move, stop});
      assert(!(PORTD.raised & 224) && (PORTD & 224) == 128);
      batch({stop, move});
      assert(!(PORTD.raised & 224) && (PORTD & 224) == 128);
      feed({});
      assert((PORTD & 224) == 128 && !hasAnyFault());
      // STOP beyond the old three-frame limit must still prevent a pulse.
      batch({move, peerOff, move, peerMove, stop, move});
      assert(!(PORTD.raised & 224) && (PORTD & 224) == 128);
      batch({peerStop, move, badStop, peerOff, badOff});
      assert(getAppliedDirection() == direction && ownership.ownerId == id);
      batch({move, peerMove, stop, move});
      assert((PORTD & 224) == 128 && autoControl.state != AutoState::RUNNING);
      ready();
      batch({move, stop, peerMove, offFrame});
      off();
      assert(!(PORTD.raised & 224));
      ready();
      feed(move);
      assert(getAppliedDirection() == direction);
      batch({move, peerStop, offFrame, stop, move});
      off();
      assert(!(PORTD.raised & 224));
      feed({});
      off();
    }
  }
  reset();
  batch({offFrame, stop, offFrame});
  assert(data.recoveryOffSeen && data.startup == StartupState::WAIT_OFF);
  feed(offFrame);
  batch({stop, offFrame, stop});
  assert(!(PORTD.raised & 224));
  off();
  ready();
  auto up = frame(id, STAND_MASK, true, D::UP);
  auto down = frame(id, STAND_MASK, true, D::DOWN);
  // Complete a split motion frame immediately ahead of a full STOP.
  feed(Bytes(up.begin(), up.begin() + 2));
  auto tail = Bytes(up.begin() + 2, up.end());
  tail.insert(tail.end(), stop.begin(), stop.end());
  PORTD.raised = 0;
  feed(tail, 5);
  assert(!(PORTD.raised & 224) && (PORTD & 224) == 128);
  // A full queue of repeated starts must not conceal a final OFF.
  batch({up, up, up, up, up, up, up, up, up, up, up, offFrame});
  assert(!(PORTD.raised & 224));
  off();
  ready();
  batch({up, frame(id, 255 ^ STAND_MASK)});
  assert(!(PORTD.raised & 224));
  off();
  ready();
  batch({up, down});
  assert(data.sequenceFault && !(PORTD.raised & 224));
  off();
  ready();
  feed(up);
  batch({down, stop});
  assert(data.sequenceFault);
  off();
  printf("Stand %d panel %d: STOP/OFF priority, output edges, peers and interlocks PASS\n",
         STAND_ID, id);
}

void testOwnerRelease(const Image& freeImage, int id) {
  const auto sel = frame(id, STAND_MASK), on = frame(id, STAND_MASK, true);
  const auto missing = frame(id, 255 ^ STAND_MASK), peer = frame(3 - id, STAND_MASK);
  auto start = [&]() {
    EEPROM.cells = freeImage;
    reset();
    feed(sel);
    assert(ownership.state == S::TEMPORARY && data.recoveryOffSeen);
    off();
  };
  // Keep the receiver and watchdog running while the panel is silent.
  auto waitUntil = [](uint32_t elapsed) {
    while (millis() - data.msgTime < elapsed) {
      uint32_t step = elapsed - (millis() - data.msgTime);
      if (step > 100) step = 100;
      advanceTime(step);
      feed({}, step);
      off();
    }
  };
  for (bool powered : {false, true}) {
    for (bool deselect : {true, false}) {
      start();
      if (powered) {
        feed(sel);
        feed(on);
        assert(pins[7] && ownership.state == S::CONFIRMED);
        feed(sel);  // Actual owner POWER OFF before removing the stand.
        off();
      }
      const auto lastOff = data.msgTime;
      if (deselect) feed(missing);
      waitUntil(powered ? 700 : 350);
      assert(ownership.releasePending && !hasAnyFault() && !data.linkActive);
      assert(data.msgTime == lastOff && !data.recoveryOffSeen);
      waitUntil(59998);
      feed(peer, 1);
      assert(ownership.ownerId == id && millis() - lastOff == 59999);
      checkLeds(id, false);
      feed({}, 1);
      assert(ownership.state == S::FREE && ownership.ownerId == NO_OWNER);
      checkLeds(NO_OWNER, false);
      assert(!writes && EEPROM.cells == freeImage);
      feed(peer);
      assert(ownership.ownerId == 3 - id);
      checkLeds(3 - id, false);
    }
  }
  start();
  feed(missing);
  waitUntil(29999);
  feed(sel, 1);
  assert(!ownership.releasePending && data.linkActive);
  waitUntil(30000);
  assert(ownership.ownerId == id && ownership.releasePending);

  start();
  feed(on);
  off();
  assert(!data.recoveryOffSeen && data.startup == StartupState::WAIT_OFF);
  for (int gap : {349, 350, 351}) {
    start();
    feed(sel, gap);
    assert(!hasAnyFault());
    feed(on);
    assert(bool(pins[7]) == (gap < 350));
  }

  start();
  for (int i = 1; i < 100; ++i) feed(sel, 100);
  feed(sel, 99);
  assert(!writes && ownership.state == S::TEMPORARY);
  feed(sel, 1);
  assert(!writes && ownership.state == S::CONFIRMED);
  reset();
  assert(ownership.ownerId == NO_OWNER && ownership.state == S::FREE);
  feed(peer);
  assert(ownership.ownerId == 3 - id);
  feed(sel);
  assert(ownership.ownerId == 3 - id);
  reset();
  feed(sel);
  feed(on);
  off();
  feed(sel);
  feed(sel);
  feed(on);
  assert(pins[7]);
  feed({}, 350);
  off();
  waitUntil(60001);
  feed(peer);
  assert(hasFault(Fault::RADIO_TIMEOUT) && ownership.ownerId == id &&
         !ownership.releasePending);
  printf("Stand %d panel %d: temporary and confirmed release, OFF timing, reset and active loss PASS\n",
         STAND_ID, id);
}

void testFaultLeds(int id) {
  reset();
  auto sel = frame(id, STAND_MASK);
  auto on = frame(id, STAND_MASK, true);
  auto armed = frame(id, STAND_MASK, true, D::STOP, true);
  feed(sel);
  feed(sel);
  checkLeds(id, false);
  feed(on);
  checkLeds(id, true);
  // Lose the link during each of the two Auto blink phases.
  for (int phase : {0, 1}) {
    for (int i = 0; i < 12; ++i) feed(on, 100);
    feed(armed);
    checkLeds(NO_OWNER, true);
    if (phase) {
      for (int i = 0; i < 10; ++i) feed(armed, 100);
      checkLeds(id, true);
    }
    for (int i = 0; i < 3; ++i) feed({}, 100);
    feed({}, 50);
    assert(hasFault(Fault::RADIO_TIMEOUT));
    checkLeds(id, false);
    for (int second = 1; second <= 5; ++second) {
      // Rejected ON frames must not restart or suppress either phase.
      for (int i = 0; i < 9; ++i) feed(on, 100);
      feed(on, 99);
      checkLeds(second % 2 ? id : NO_OWNER, !(second % 2));
      feed({}, 1);
      checkLeds(second % 2 ? NO_OWNER : id, second % 2);
      off();
    }
    feed(sel);
    checkLeds(NO_OWNER, true);
    feed(sel);
    assert(!hasAnyFault());
    checkLeds(id, false);
    feed(on);
    checkLeds(id, true);
  }
  printf("Stand %d panel %d: alternating fault LEDs and recovery PASS\n", STAND_ID, id);
}

int main() {
  EEPROM.cells.fill(255);
  reset();
  assert(!hasAnyFault() && writes > 0 && ownership.ownerId == NO_OWNER);
  const int initialWrites = writes;
  const Image initialized = EEPROM.cells;
  feed(frame(1, STAND_MASK));
  feed(frame(1, STAND_MASK));
  off();
  feed(frame(1, STAND_MASK, true));
  assert(pins[7] && ownership.ownerId == 1);
  reset();
  assert(!hasAnyFault() && !writes && EEPROM.cells == initialized);
  // Power loss after any changed byte must leave the partial journal locked.
  for (int i = 1; i < initialWrites; ++i) {
    EEPROM.cells.fill(255);
    cut = i;
    try { reset(); assert(false); } catch (Reset&) {}
    cut = -1;
    reset();
    assert(hasFault(Fault::STORAGE_ERROR) && !writes);
  }
  printf("Stand %d: first boot, selection, POWER, reboot and interrupted setup PASS\n", STAND_ID);
  // A single non-erased byte in either slot must prevent provisioning.
  for (int i = RELAY_SLOT_A; i < RELAY_SLOT_B + 8; ++i) {
    EEPROM.cells.fill(255);
    EEPROM.cells[i] = 0;
    reset();
    assert(hasFault(Fault::STORAGE_ERROR) && !writes);
  }
  assert(hasFault(Fault::STORAGE_ERROR) && ownership.ownerId == NO_OWNER);
  // An unassigned stand flashes only green, even across millis() wrap.
  t = UINT32_MAX - 500;
  feed({}, 0);
  checkLeds(NO_OWNER, true);
  for (int i = 1; i <= 20; ++i) {
    feed({}, 100);
    checkLeds(NO_OWNER, i < 10 || i == 20);
    off();
  }
  printf("Stand %d: unassigned fault LEDs and timer wrap PASS\n", STAND_ID);
  feed(frame(1, 255));
  feed(frame(1, 255, true));
  off();
  // Legacy owner bytes may contain anything and must never be accessed.
  for (int i = 16; i < 32; ++i) EEPROM.cells[i] = byte(i * 7);
  assert(faults.writePair(0, 0));
  Image freeImage = EEPROM.cells;

  for (int id : {1, 2}) {
    testOwnerRelease(freeImage, id);
    testPendingPower(freeImage, id);
    int peer = 3 - id;
    auto sel = frame(id, STAND_MASK), on = frame(id, STAND_MASK, true);
    auto up = frame(id, STAND_MASK, true, D::UP),
         down = frame(id, STAND_MASK, true, D::DOWN);
    auto autoUp = frame(id, STAND_MASK, true, D::UP, true),
         autoDown = frame(id, STAND_MASK, true, D::DOWN, true);
    auto other = frame(peer, STAND_MASK, true, D::DOWN),
         missing = frame(id, 255 ^ STAND_MASK);
    auto otherOff = frame(peer, STAND_MASK);
    auto bad = sel;
    bad.back() ^= 1;
    EEPROM.cells = freeImage;
    reset();
    feed(sel);
    off();
    feed(sel);
    feed(on);
    assert(pins[7] && ownership.state == S::CONFIRMED);
    Image saved = EEPROM.cells;
    testRadioPriority(saved, id);
    testFaultLeds(id);
    testRadio(saved, id);
    auto ready = [&]() {
      EEPROM.cells = saved;
      reset();
      t = 2000;
      feed(sel);
      feed(sel);
      feed(on);
      feed(on, 300);
      assert(pins[7] && !pins[5] && !pins[6]);
    };
    auto trip = [&]() {
      off();
      assert(hasFault(Fault::RADIO_TIMEOUT) &&
             data.startup == StartupState::WAIT_OFF &&
             !ownership.releasePending && ownership.ownerId == id);
    };
    auto recover = [&]() {
      feed(sel);
      off();
      assert(hasAnyFault() && data.recoveryOffSeen);
      feed(otherOff);
      feed(sel);
      assert(!hasAnyFault());
      feed(on);
      for (int i = 0; i < 8; i++) feed(on, 300);
      assert(pins[7]);
    };
    auto waitStop = [&](uint32_t gap) {
      while (gap > 300) {
        feed(on, 300);
        gap -= 300;
      }
      feed(on, gap);
    };
    auto power = [&]() { assert((PORTD & 224) == 128); };
    // 1-10. Always drive the actual decoder and loop with panel frames.
    using A = AutoState;
    using R = AutoStopReason;
    auto prep = frame(id, STAND_MASK, true, D::STOP, true);
    const int interval = id == 1 ? 50 : 55;
    auto stream = [&](const Bytes& f, uint32_t duration) {
      while (duration >= interval) {
        feed(f, interval);
        duration -= interval;
      }
      if (duration) feed(f, duration);
    };
    auto running = [&](D d) {
      assert(autoControl.state == A::RUNNING && autoControl.direction == d &&
             getAppliedDirection() == d && !hasAnyFault());
    };
    auto timeout = [&]() {
      off();
      assert(hasFault(Fault::AUTO_TIMEOUT) && autoControl.state == A::LOCKED &&
             ownership.ownerId == id && !ownership.releasePending);
    };
    // Every subset of the three OFF packets, with normal receive spacing.
    for (int mask = 0; mask < 8; mask++) {
      EEPROM.cells = saved;
      reset();
      assert(limit == 250 && timer0Healthy());
      int seen = 0;
      for (int n = 0; n < 3; n++) {
        const bool received = mask & (1 << n);
        if (received) ++seen;
        feed(received ? sel : Bytes{}, id == 1 ? 40 : 65);
        off();
      }
      feed(on);
      assert(bool(pins[7]) == (seen >= 2));
    }
    for (int gap : {349, 350, 351}) {
      reset();
      feed(sel);
      feed(sel, gap);
      feed(on);
      assert(bool(pins[7]) == (gap < 350));
    }
    reset();
    feed(sel);
    feed(otherOff);
    feed(bad);
    feed(sel);
    feed(sel);
    feed(on);
    power();
    reset();
    feed(sel);
    feed(on);
    feed(sel);
    feed(on);
    off();
    reset();
    feed(sel);
    feed(missing);
    feed(sel);
    feed(on);
    off();
    // Reset even during a valid ongoing stream from the owner.
    for (auto held : {up, down, autoUp, autoDown, on}) {
      ready();
      feed(held);
      assert(pins[7]);
      expectReset(4, [&] { feed(held); });
      for (int n = 0; n < 4; n++) {
        reset();
        off();
        assert(ownership.ownerId == NO_OWNER);
        feed(held);
        assert(ownership.ownerId == id);
        feed(otherOff);
        feed(otherOff);
        feed(other);
        off();
        stream(held, 2500);
        off();
      }
      feed(sel);
      off();
      feed(sel);
      off();
      feed(on);
      power();
      waitStop(350);
      feed(up);
      assert(pins[5]);
    }
    // Timer0 failure must remove all active outputs before waiting for reset.
    for (int fault = 0; fault < 5; fault++) {
      ready();
      feed(autoDown);
      assert(pins[6]);
      checkShutdown(fault);
      off();
    }
    ready();
    feed(up);
    auto count = feeds;
    expectReset(0, [] {
      for (int i = 0; i < 250; i++) {
        advanceTime(1);
        loop();
      }
    });
    assert(feeds == count);
    reset();
    off();
    // A receiver fault must not prevent servicing the watchdog at rest.
    reset();
    feed(sel);
    feed(sel);
    feed(on);
    feed({}, 350);
    trip();
    for (int n = 0; n < 100; n++) {
      advanceTime(50);
      feed({}, 50);
    }
    trip();
    // During startup, a fresh ON cannot bypass the motion inhibit.
    reset();
    feed(sel);
    feed(sel);
    feed(on);
    waitStop(300);
    feed(down);
    power();
    stream(down, 2000);
    power();
    feed(on);
    feed(down);
    assert(pins[6]);
    // Loss of selection while motion is active still forces shutdown.
    feed(missing);
    off();
    assert(!ownership.releasePending);
    // With no radio, the loop must continue servicing the watchdog.
    reset();
    for (int i = 0; i < 2000; i++) {
      advanceTime(100);
      feed({}, 100);
    }
    assert(!hasAnyFault() && !writes);
    ready();
    feed(autoUp);
    for (int n = 0; n < 3960; n++) {
      advanceTime(50);
      feed(autoUp, 50);
    }
    timeout();
    // Repeat across rollover and verify normal frames keep the WDT alive.
    ready();
    t = UINT32_MAX - 200;
    data.msgTime = t;
    for (int n = 0; n < 100; n++) {
      advanceTime(50);
      feed(up, 50);
    }
    assert(pins[5]);
    feed(on);
    waitStop(2100);
    feed(down);
    assert(pins[6]);
    ready();
    feed(up);
    DDRD ^= 32;
    feed({});
    off();
    assert(hasFault(Fault::RELAY_ERROR));
    reset();
    assert(hasFault(Fault::RELAY_ERROR));
    feed(sel);
    feed(sel);
    feed(on);
    off();
    for (int n = 0; n < 30; n++) {
      advanceTime(50);
      feed({}, 50);
    }
    // Every interrupted relay fault write after invalidation must block operation.
    EEPROM.cells = freeImage;
    reset();
    assert(saveRelayFault());
    const int changes = writes;
    assert(changes > 1);
    for (int i = 0; i < changes; i++) {
      EEPROM.cells = freeImage;
      reset();
      cut = i;
      try {
        saveRelayFault();
        assert(false);
      } catch (Reset&) {
      }
      cut = -1;
      reset();
      off();
      if (i) assert(hasFault(Fault::STORAGE_ERROR));
    }
    EEPROM.cells = saved;
    expectReset(3, [] { reset(); });
    assert(limit == 8000);
    reset();
    off();
    printf(
        "Stand %d panel %d: WDT, service, EEPROM, Timer0, two OFF and reset "
        "recovery PASS\n",
        STAND_ID, id);
    assert(AUTO_TIMEOUT_MS == 198000);
    ready();
    feed(prep);
    power();
    assert(autoControl.state == A::ARMED && !autoControl.startedAt);
    stream(prep, 199000);
    power();
    assert(autoControl.state == A::ARMED && !hasAnyFault());
    // Arming and disarming without motion must not invent a stop reason.
    feed(sel);
    off();
    assert(autoControl.stopReason == R::NONE);
    for (auto b : {autoUp, autoDown}) {
      ready();
      feed(prep);
      feed(b);
      auto initial = t;
      running(b == autoUp ? D::UP : D::DOWN);
      stream(b, 195999);
      assert(autoControl.startedAt == initial);
      feed(on, 1);
      power();
      assert(autoControl.stopReason == R::MASTER_STOP &&
             autoControl.state == A::IDLE);
      ready();
      feed(b);
      feed(sel);
      off();
      assert(autoControl.stopReason == R::WORK_OFF &&
             autoControl.state == A::IDLE);
      ready();
      feed(b);
      feed(prep);
      power();
      assert(autoControl.state == A::ARMED &&
             autoControl.stopReason == R::MASTER_STOP);
      // Repeated STOP and subsequent Work OFF must preserve the actual stop.
      feed(prep);
      feed(sel);
      feed(sel);
      off();
      assert(autoControl.state == A::IDLE && autoControl.stopReason == R::MASTER_STOP);

      // A new fault while armed is still reported, but did not stop the run.
      ready();
      feed(b);
      feed(prep);
      feed({}, 350);
      trip();
      assert(autoControl.state == A::LOCKED && autoControl.stopReason == R::MASTER_STOP);
      recover();
      feed(prep);
      assert(autoControl.state == A::ARMED && autoControl.stopReason == R::MASTER_STOP);
      feed(b);
      running(b == autoUp ? D::UP : D::DOWN);
      assert(autoControl.stopReason == R::NONE);
      feed(sel);
      off();
      assert(autoControl.stopReason == R::WORK_OFF && !writes);
    }
    printf("Stand %d panel %d: Auto stop reason retention and new run PASS\n", STAND_ID, id);
    ready();
    feed(up);
    stream(up, 199000);
    assert(pins[5] && !autoControl.startedAt && autoControl.state == A::IDLE);
    ready();
    feed(sel);
    feed(on);
    feed(prep);
    power();
    assert(autoControl.state == A::ARMED);
    // 11-16. No traffic required to detect expiration, including wrap.
    for (bool wrap : {false, true})
      for (int delta : {0, 1}) {
        ready();
        if (wrap) {
          t = UINT32_MAX - 100000;
          data.msgTime = t;
        }
        feed(autoUp);
        stream(autoUp, 197999);
        running(D::UP);
        feed({}, 1 + delta);
        timeout();
        assert(autoControl.stopReason == R::LOCAL_TIMEOUT && !writes);
        stream(autoUp, 600000);
        timeout();
        feed(on);
        feed(down);
        timeout();
        assert(!writes && !ownership.releasePending);
      }
    // 17-18: simulate relative clock errors and a STOP exactly at the local
    // deadline.
    for (int elapsed : {194040, 196000, 197960, 198000, 198001, 199920}) {
      ready();
      feed(autoDown);
      stream(autoDown, (elapsed < 198000 ? elapsed : 198000) - 1);
      if (elapsed > 198000) feed({}, 1);
      feed(on, elapsed > 198000 ? elapsed - 198000 : 1);
      if (elapsed >= 198000)
        timeout();
      else {
        power();
        assert(autoControl.state == A::IDLE);
      }
    }
    // A STOP that crosses the local deadline during decoding must not mask it.
    ready();
    feed(autoUp);
    stream(autoUp, 197999);
    HC12.advance = 1;
    feed(on, 0);
    timeout();
    // 19-22. No direct reversal or mode change, in either direction.
    for (bool reverse : {false, true}) {
      auto first = reverse ? autoDown : autoUp;
      auto manual = reverse ? down : up;
      for (int n = 0; n < 3; n++) {
        ready();
        feed(n == 2 ? manual : first);
        feed(n == 0 ? (reverse ? autoUp : autoDown)
                    : (n == 1 ? manual : first));
        off();
        assert(data.sequenceFault && autoControl.state == A::LOCKED &&
               !ownership.releasePending);
        assert(autoControl.stopReason == (n == 2 ? R::NONE : R::SEQUENCE_ERROR));
        feed(on);
        off();
        recover();
        assert(autoControl.state == A::IDLE);
      }
      ready();
      feed(manual);
      feed(prep);
      power();
      assert(!hasAnyFault() && autoControl.state == A::ARMED);
    }
    // 23-26. Early commands do not start a timer, even if held beyond the
    // inhibit.
    ready();
    feed(sel);
    feed(on);
    feed(prep);
    feed(autoUp);
    stream(autoUp, 2500);
    power();
    assert(!autoControl.startedAt);
    feed(prep);
    feed(autoUp);
    running(D::UP);
    feed(on);
    feed(autoDown);
    stream(autoDown, 3000);
    power();
    assert(!autoControl.startedAt);
    feed(prep);
    feed(autoDown);
    running(D::DOWN);
    stream(autoDown, 198000);
    timeout();
    feed(sel);
    feed(on);
    off();
    assert(!data.recoveryOffSeen);
    feed(sel);
    feed(sel, 350);
    timeout();
    feed(sel);
    feed(otherOff);
    feed(sel, 299);
    off();
    assert(!hasAnyFault() && autoControl.state == A::IDLE);
    feed(on);
    power();
    waitStop(2000);
    feed(autoUp);
    running(D::UP);
    // 27-33. Stale frames, communications loss, foreign commands and resets.
    ready();
    feed(autoUp);
    feed({}, 350);
    trip();
    assert(autoControl.stopReason == R::RADIO_TIMEOUT);
    ready();
    feed(autoUp);
    stream(autoUp, 197649);
    feed({}, 350);
    trip();
    assert(!hasFault(Fault::AUTO_TIMEOUT));
    ready();
    feed(autoUp);
    stream(autoUp, 198000);
    stream(autoUp, 400);
    timeout();
    for (auto f : {bad, other}) {
      ready();
      feed(autoUp);
      for (int i = 0; i < 7; ++i) feed(f, 50);
      trip();
    }
    ready();
    feed(autoUp);
    reset();
    feed(autoUp);
    stream(autoUp, 3000);
    off();
    assert(autoControl.state == A::IDLE && ownership.ownerId == id);
    feed(sel);
    feed(sel);
    feed(on);
    power();
    ready();
    feed(autoUp);
    feed({}, 350);
    trip();
    feed(on);
    off();
    // 34-37. Snapshot simultaneous failures and recover only the permitted
    // bits.
    ready();
    feed(autoDown);
    DDRD ^= 32;
    feed({});
    off();
    assert(autoControl.stopReason == R::RELAY_FAULT);
    ready();
    feed(autoUp);
    stream(autoUp, 197650);
    HC12.over = true;
    PORTD ^= 32;
    feed({}, 350);
    timeout();
    assert(hasFault(Fault::RADIO_TIMEOUT) && hasFault(Fault::RADIO_OVERFLOW) &&
           hasFault(Fault::RELAY_ERROR));
    feed(sel);
    feed(sel);
    feed(on);
    off();
    assert(data.faultMask == uint8_t(Fault::RELAY_ERROR));
    ready();
    feed(autoDown);
    stream(autoDown, 198000);
    feed({}, 61000);
    timeout();
    assert(!writes);
    feed(otherOff);
    feed(otherOff);
    timeout();
    ready();
    feed(autoUp);
    feed(missing);
    off();
    assert(autoControl.stopReason == R::PERMISSION_LOST);
    ready();
    feed(autoDown);
    HC12.over = true;
    feed({});
    off();
    assert(autoControl.stopReason == R::RADIO_OVERFLOW);
    // 38-40. Miss a burst, then either receive the periodic STOP or trip on
    // silence.
    ready();
    feed(autoUp);
    stream(autoUp, 195950);
    feed({}, 350);
    trip();
    for (int missed : {0, 1, 2, 3}) {
      ready();
      feed(autoUp);
      stream(autoUp, 195950);
      int retry = id == 1 ? 40 : 65;
      feed(on, 50 + (missed < 3 ? missed * retry : 2 * retry + interval));
      power();
      assert(!hasAnyFault() && autoControl.state == A::IDLE);
      feed(down);
      power();
      waitStop(2500);
      feed(down);
      assert(pins[6]);
    }
    // 48-50. Replay every subset of the three preparations for a shared group.
    for (int mask = 0; mask < 8; ++mask) {
      ready();
      for (int i = 0; i < 3; i++)
        feed((mask & (1 << i)) ? frame(id, 0x42, true, D::STOP, true) : Bytes{},
             id == 1 ? 40 : 65);
      assert(autoControl.state == (mask ? A::ARMED : A::IDLE));
      power();
      feed(frame(id, 0x42, true, D::UP, true), interval);
      running(D::UP);
    }
    printf(
        "Stand %d panel %d: Auto, faults, time, group and all preparation "
        "subsets PASS\n",
        STAND_ID, id);
  }
}

#endif
