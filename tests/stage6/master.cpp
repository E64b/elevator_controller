#include "main.ino"
#include "interlock.cpp"
#include "radio.cpp"
#include "autoMode.cpp"
#include "protection.cpp"
#include "keys.cpp"
#include "leds.cpp"

#include "watchdog.cpp"
#include "hc12.cpp"
void digitalWrite(int pin, int value) { pins[pin] = value; }
using D = Direction;
using B = Button;
void press(B b, int dt = 0) {
  t += dt;
  processButton(updateKeyboard(b, t), b, t);
}
void reset(uint32_t ts = 0) {
  limit = 0;
  t = ts;
  data = {};
  key = {};
  radio = {};
  keyboard = {};
  HC12 = SoftwareSerial();
  initInterlock();
  data.radioReady = true;
  key.selectedStands = 0x48;
  keyboard.state = KeyboardState::IDLE;
}
void power() {
  toggleWork();
  assert(key.keyWork && !startAllowed(D::UP, t));
  sender();
  assert(locks.powerAt == t && locks.powered && HC12.frame[1] == PANEL_ID &&
         HC12.frame[3] == 0x64 && HC12.frame[2] == 0x48);
}
void ready() {
  reset();
  t = 3000;
  power();
  t += 500;
  assert(startAllowed(D::UP, t));
}
void burst(bool preempt = false) {
  t += 20;
  sender();
  assert(radio.remainingFrames == 2 && radioMotionBlocked() &&
         HC12.frame[2] == 0x48);
  if (preempt) {
    disableWork();
    t += 20;
    sender();
    assert(radio.remainingFrames == 2 && HC12.frame[3] == 0x44);
  }
  for (int i = 1; i >= 0; i--) {
    t += RADIO_RETRY_MS;
    sender();
    assert(radio.remainingFrames == i && HC12.frame[2] == 0x48);
  }
  assert(!radioMotionBlocked() && !locks.stopPending && locks.stoppedAt == t);
}
void samples(int v, int n) {
  adc = v;
  while (n--) {
    delay(2);
    loop();
  }
}
void prepare() {
  press(B::AUTO);
  press(B::AUTO, 25);
  assert(key.keyMode && !data.autoMode &&
         radio.priority == RadioPriority::AUTO_PREPARE);
  press(B::NONE, 1);
  press(B::NONE, 20);
}
void testPanelWatchdog() {
  auto boot = [](bool absent = false, bool slow = false) {
    reset();
    data = {};
    key = {};
    adcTimer = 0;
    sampleCount = 0;
    adc = 1023;
    HC12.absent = absent;
    HC12.slow = slow;
    setup();
    assert(limit == 250 && timer0Healthy() && !key.keyWork &&
           (data.selectionPending == (key.selectedStands != 0)) && HC12.frame.empty());
  };
  boot();
  assert(data.radioReady && !data.error);
  samples(483, 1400);
  assert(!key.keyWork && !data.keyIsPress);
  samples(1023, 30);
  boot(true);
  assert(data.error && !data.radioReady && HC12.commands == 3);
  for (int i = 0; i < 500; i++) {
    delay(10);
    loop();
  }
  boot(false, true);
  assert(data.radioReady && HC12.commands == 33 && t < 8000);
  printf("Panel %d: slow HC-12 startup (%d calls) %u ms model\n", PANEL_ID,
         HC12.commands, t);
  // UART stalls during setup must expire the startup timer.
  expectReset(3, [&] { boot(); });
  assert(limit == 8000);
  boot();
  expectReset(1, [] {
    t += 3;
    loop();
  });
  boot();
  key.selectedStands = 1;
  expectReset(2, [] { sender(); });
  boot();
  expectReset(0, [] {
    advanceTime(249);
    advanceTime(1);
  });
  boot();
  t = UINT32_MAX;
  serviceWatchdog();
  auto before = feeds;
  ++t;
  serviceWatchdog();
  assert(feeds == before + 1);
  expectReset(0, [] {
    for (int i = 0; i < 250; i++) {
      advanceTime(1);
      serviceWatchdog();
    }
  });
  for (int fault = 0; fault < 5; fault++) {
    ready();
    startRuntimeWatchdog();
    requestMotion(D::UP, t);
    checkShutdown(fault);
    assert(!key.keyWork && !data.radioReady && key.direction == D::STOP);
  }
  // Repeated manual commands and STOP/OFF bursts must keep feeding the WDT.
  boot();
  samples(1023, 1000);
  samples(231, 20);
  samples(1023, 100);
  samples(483, 20);
  samples(1023, 300);
  samples(451, 500);
  assert(key.direction == D::UP && !data.autoMode);
  samples(1023, 100);
  assert(key.direction == D::STOP);
  samples(483, 20);
  samples(1023, 100);
  assert(!key.keyWork);
  // Complete an automatic cycle with a running independent clock.
  boot();
  samples(1023, 1000);
  samples(231, 20);
  samples(1023, 100);
  samples(483, 20);
  samples(1023, 300);
  samples(536, 20);
  samples(1023, 100);
  samples(451, 20);
  assert(data.autoMode);
  while (t - data.autoTimer < 196010) {
    delay(2);
    loop();
  }
  assert(!data.autoMode && data.autoStopReason == AutoStopReason::TIMEOUT);
  printf("Panel %d: watchdog, Timer0, HC-12, full Auto PASS\n", PANEL_ID);
}

void testWorkPrepare() {
  auto edit = [](B b) {
    press(b);
    press(b, 25);
    press(B::NONE, 1);
    press(B::NONE, 20);
  };
  reset();
  key = {};
  edit(B::STAND_1);
  sender();
  assert(radio.priority == RadioPriority::WORK_PREPARE &&
         radio.remainingFrames == 2);
  edit(B::STAND_4);
  assert(radio.remainingFrames == 3 && radio.pendingStands == 9);
  edit(B::STAND_1);
  edit(B::STAND_4);
  assert(!key.selectedStands && !radioMotionBlocked() &&
         !radio.remainingFrames);
  edit(B::STAND_1);
  edit(B::STAND_4);
  auto start = t;
  for (int n = 0; n < 3; n++) {
    if (n) {
      t = start + n * RADIO_RETRY_MS - 1;
      sender();
      assert(radio.remainingFrames == 3 - n);
      ++t;
    }
    sender();
    auto b = HC12.frame;
    assert(radio.lastTransmission == start + n * (PANEL_ID == 1 ? 40 : 65) &&
           radio.remainingFrames == 2 - n);
    assert(b.size() == 5 && b[0] == 0x55 && b[1] == PANEL_ID && b[2] == 0x49 &&
           b[3] == 0x40 && b[4] == crc8(b.data(), 4));
    if (n == 1) press(B::WORK);
  }
  press(B::WORK, 200);
  assert(!key.keyWork && !radioMotionBlocked());
  press(B::NONE);
  press(B::NONE, 20);
  edit(B::WORK);
  assert(key.keyWork);
  sender();
  assert(HC12.frame[3] == 0x60);
  disableWork();
  sender();
  edit(B::STAND_2);
  assert(radio.priority == RadioPriority::POWER_OFF &&
         radio.pendingStands == 9);
  for (int i = 0; i < 3; i++) {
    t += RADIO_RETRY_MS;
    sender();
    assert(HC12.frame[2] == 0x49 && HC12.frame[3] == 0x40);
  }
  assert(radio.priority == RadioPriority::WORK_PREPARE &&
         radio.pendingStands == 11 && radio.remainingFrames == 3);
  t += 20;
  sender();
  assert(HC12.frame[2] == 0x4B);
  requestRadioPowerOff(9);
  assert(radio.priority == RadioPriority::POWER_OFF &&
         radio.pendingStands == 9);
  printf(
      "Panel %d: WORK_PREPARE timing, edits, OFF priority and held Work PASS\n",
      PANEL_ID);
}

void testRecall() {
  auto boot = [] {
    reset();
    key = {};
    data = {};
    adcTimer = sampleCount = 0;
    setup();
    assert(HC12.frame.empty() && !key.keyWork && !key.keyMode &&
           !data.autoMode && key.direction == D::STOP);
  };
  EEPROM.cells.fill(255);
  boot();
  assert(!data.selectionPending && !key.selectedStands);
  samples(1023, 60);
  samples(231, 25);
  samples(1023, 100);
  assert(key.selectedStands == 8 && !data.selectionChanged);
  assert(EEPROM.cells[GROUP_ADDRESS + 1] == 8);
  samples(readKeyValue(7), 25);
  samples(1023, 100);
  assert(key.selectedStands == 0x88);
  auto image = EEPROM.cells;
  boot();
  assert(key.selectedStands == 0x88 && data.selectionPending);
  samples(483, 100);
  assert(pins[ledPin(3)] && pins[ledPin(7)] && !pins[ledPin(0)]);
  samples(483, 650);
  assert(data.selectionPending && HC12.frame.empty());
  samples(1023, 30);
  samples(511, 30);
  samples(1023, 30);
  assert(HC12.frame.empty() && data.selectionPending);
  samples(483, 25);
  assert(!data.selectionPending && radio.priority == RadioPriority::WORK_PREPARE);
  samples(483, 250);
  assert(!key.keyWork && !radioMotionBlocked() && HC12.frame[2] == 0x48 &&
         HC12.frame[3] == 0x48);
  samples(1023, 30);
  samples(483, 25);
  assert(key.keyWork && HC12.frame[3] == 0x68 && EEPROM.cells == image);
  boot();
  samples(1023, 50);
  samples(231, 25);
  assert(key.selectedStands == 8 && !data.selectionPending && !key.keyWork);
  samples(1023, 100);
  assert(EEPROM.cells[GROUP_ADDRESS + 1] == 8);
  samples(231, 25);
  samples(1023, 100);
  boot();
  assert(!data.selectionPending && !key.selectedStands);
  for (int i = 0; i < 3; ++i) {
    EEPROM.cells = image;
    EEPROM.cells[GROUP_ADDRESS + i] ^= 1;
    boot();
    assert(!key.selectedStands && !data.selectionPending);
  }
  // A reset between the two data bytes must never restore a mixed group.
  for (int i = 0; i < 2; ++i) {
    EEPROM.cells = image;
    reset();
    key.selectedStands = 0x31;
    data.selectionChanged = true;
    writes = 0;
    cut = i;
    try {
      saveSelection();
      assert(false);
    } catch (Reset&) {}
    cut = -1;
    boot();
    assert(key.selectedStands == (i == 0 ? 0x88 : 0));
    assert(HC12.frame.empty() && !key.keyWork);
  }
  EEPROM.cells = image;
  EEPROM.cells[GROUP_ADDRESS] = 0xC0 | (3 - PANEL_ID);
  boot();
  assert(!key.selectedStands && !data.selectionPending);
  EEPROM.cells.fill(255);
  printf("Panel %d: recall, silent preview, held Work, replacement, empty and invalid groups PASS\n", PANEL_ID);
}

int main() {
  testRecall();
  testPanelWatchdog();
  EEPROM.cells.fill(255);  // Remaining startup tests use an unconfigured panel.
  testWorkPrepare();
  // 41-43: each panel must prepare at its own repeat cadence.
  assert(AUTO_TIMEOUT_MS == 196000 &&
         RADIO_RETRY_MS == (PANEL_ID == 1 ? 40 : 65));
  for (int early = 0; early < 2; early++) {
    ready();
    prepare();
    auto start = t;
    for (int n = 0; n < 3; n++) {
      if (n) {
        t = start + n * RADIO_RETRY_MS - 1;
        sender();
        assert(radio.remainingFrames == 3 - n);
        ++t;
      }
      sender();
      assert(radio.lastTransmission == start + n * RADIO_RETRY_MS);
      auto b = HC12.frame;
      assert(b.size() == 5 && b[0] == 0x55 && b[1] == PANEL_ID &&
             b[2] == 0x48 && b[3] == 0x74 && b[4] == crc8(b.data(), 4));
      assert(!data.autoMode && radio.remainingFrames == 2 - n &&
             radioMotionBlocked() == (n != 2));
      if (early) press(B::DOWN, 1);
    }
    assert(locks.stoppedAt == 0 && !locks.stopPending);
    // 46-47: an early press must not launch after the final preparation frame.
    if (early) {
      press(B::DOWN, 500);
      assert(!data.autoMode && key.keyMode && key.direction == D::STOP &&
             !data.autoTimer);
      press(B::NONE);
      press(B::NONE, 20);
    }
    press(B::DOWN);
    press(B::DOWN, 25);
    assert(data.autoMode && key.direction == D::DOWN);
    t += 60;
    sender();
    assert(HC12.frame[2] == 0x68 && HC12.frame[3] == 0x74);
    t = data.autoTimer + 196000;
    sender();
    assert(!data.autoMode && !key.keyMode && key.keyWork &&
           radio.priority == RadioPriority::STOP && HC12.frame[3] == 0x64);
  }
  // 44-45: preemption must replace the entire remaining burst.
  for (bool off : {false, true}) {
    ready();
    prepare();
    sender();
    assert(radio.remainingFrames == 2);
    if (off) {
      press(B::WORK);
      press(B::WORK, 25);
      assert(!key.keyWork);
    } else
      requestRadioStop();
    requestAutoPrepare();
    assert(radio.priority ==
           (off ? RadioPriority::POWER_OFF : RadioPriority::STOP));
    for (int i = 0; i < 3; i++) {
      t += RADIO_RETRY_MS;
      sender();
      assert(HC12.frame[2] == 0x48 && HC12.frame[3] == (off ? 0x44 : 0x64));
    }
    assert(!radioMotionBlocked() && !key.keyMode);
  }
  // A normal cancellation, including Work, preempts an active run.
  for (auto b : {B::STAND_1, B::WORK, B::AUTO, B::DOWN}) {
    ready();
    prepare();
    sender();
    t += 70;
    sender();
    t += 70;
    sender();
    press(B::UP);
    press(B::UP, 25);
    assert(data.autoMode);
    press(B::NONE);
    press(B::NONE, 20);
    press(b);
    assert(!data.autoMode && !key.keyMode && key.direction == D::STOP);
    if (b == B::WORK) {
      press(b, 25);
      assert(!key.keyWork && radio.priority == RadioPriority::POWER_OFF);
    } else
      assert(key.keyWork && radio.priority == RadioPriority::STOP);
  }
  // 33: a panel reboot must clear all active commands and the selected group.
  ready();
  prepare();
  sender();
  t += 70;
  sender();
  t += 70;
  sender();
  press(B::UP);
  press(B::UP, 25);
  assert(data.autoMode);
  reset();
  key = {};
  data = {};
  setup();
  assert(!key.keyWork && !key.selectedStands && !data.autoMode &&
         key.direction == D::STOP);
  // Verify an ADC fault cannot leave preparation rearmed.
  ready();
  prepare();
  sender();
  stopAndLock(AutoStopReason::ADC_TIMEOUT);
  t += 25;
  sender();
  assert(radio.priority == RadioPriority::STOP && HC12.frame[3] == 0x64);
  printf(
      "Panel %d: preparation, priorities, early presses, reboot and 196s "
      "PASS\n",
      PANEL_ID);

  for (int d : {-1, 0, 1}) {
    reset();
    t = 100;
    power();
    t = 2500 + d;
    assert(startAllowed(D::DOWN, t) == (d >= 0));
    reset();
    t = 3000;
    power();
    auto anchor = t;
    t += 100;
    sender();
    t = anchor + 500 + d;
    assert(startAllowed(D::UP, t) == (d >= 0) && locks.powerAt == anchor);
    for (bool rev : {false, true}) {
      ready();
      requestMotion(D::UP, t);
      sender();
      assert(HC12.frame[2] == 0x58);
      stopMotion();
      burst();
      auto at = t;
      stopMotion();
      t += rev ? 2500 : 500;
      t += d;
      assert(locks.stoppedAt == at &&
             startAllowed(rev ? D::DOWN : D::UP, t) == (d >= 0));
    }
  }
  ready();
  requestMotion(D::DOWN, t);
  sender();
  stopMotion();
  burst(true);
  auto base = t;
  t += 100;
  power();
  t = base + 2499;
  assert(!startAllowed(D::UP, t));
  assert(startAllowed(D::UP, ++t));
  ready();
  requestMotion(D::UP, t);
  sender();
  disableWork();
  burst();
  assert(!key.keyWork && !locks.powered);
  reset();
  t = 3000;
  power();
  base = t;
  press(B::AUTO);
  press(B::AUTO, 25);
  assert(key.keyMode && !data.autoMode);
  press(B::NONE, 1);
  press(B::NONE, 20);
  sender();
  for (int i = 0; i < 2; ++i) {
    t = radio.lastTransmission + RADIO_RETRY_MS;
    sender();
  }
  assert(!radioMotionBlocked());
  t = base + 499;
  press(B::UP);
  press(B::UP, 25);
  press(B::UP, 1000);
  assert(key.keyMode && !data.autoMode && !data.autoTimer &&
         key.direction == D::STOP);
  press(B::NONE);
  press(B::NONE, 20);
  press(B::UP);
  press(B::UP, 25);
  assert(data.autoMode && data.autoTimer == t && key.direction == D::UP);
  t += 195999;
  autoMode();
  assert(data.autoMode);
  t++;
  autoMode();
  assert(!data.autoMode && data.autoStopReason == AutoStopReason::TIMEOUT);
  burst();
  press(B::NONE);
  press(B::NONE, 20);
  press(B::DOWN, 1);
  press(B::DOWN, 3000);
  assert(key.direction == D::STOP);
  press(B::WORK);
  press(B::WORK, 25);
  assert(!key.keyWork);
  reset(UINT32_MAX - 2600);
  t += 2500;
  power();
  t += 499;
  assert(!startAllowed(D::UP, t));
  t++;
  assert(startAllowed(D::UP, t));
  ready();
  t = UINT32_MAX - 300;
  requestMotion(D::UP, t);
  sender();
  stopMotion();
  burst();
  t += 2499;
  assert(!startAllowed(D::DOWN, t));
  t++;
  assert(startAllowed(D::DOWN, t));
  reset();
  key = {};
  data = {};
  setup();
  samples(1023, 1000);
  samples(231, 20);
  samples(1023, 90);
  samples(483, 20);
  samples(1023, 20);
  samples(536, 20);
  samples(1023, 20);
  samples(511, 350);
  assert(key.keyWork && key.keyMode && !data.autoMode);
  samples(1023, 20);
  samples(511, 20);
  assert(data.autoMode && key.direction == D::DOWN);
  printf(
      "Panel %d: startup, settle, repeats, burst/preemption, wrap, debounce, "
      "ADC, Auto + timeout PASS\n",
      PANEL_ID);
}
