#pragma once

#include <Arduino.h>
#include <EEPROM.h>
#include <SoftwareSerial.h>
#include "setup.h"

// Watchdog supervision and board-specific shutdown.
void startStartupWatchdog();
void startRuntimeWatchdog();
bool timer0Healthy();
void requireHealthyTimer();
void inhibitForReset();
void serviceWatchdog();

enum class RadioError : uint8_t {
  NONE, NO_RESPONSE, INVALID_RESPONSE, RESPONSE_TIMEOUT, BUFFER_OVERFLOW,
  BAUD_RATE_ERROR, CHANNEL_ERROR, MODE_ERROR, POWER_ERROR, CONFIG_ERROR
};

enum class Direction : uint8_t { STOP, UP, DOWN };

struct RadioCommand {
  uint8_t panelId = NO_OWNER;
  uint8_t selectedStands = 0;
  Direction direction = Direction::STOP;
  bool work = false;
  bool mode = false;
};

enum class OwnershipState : uint8_t { FREE, TEMPORARY, CONFIRMED };

struct Ownership {
  // Ownership lasts only until release or MCU reset.
  OwnershipState state = OwnershipState::FREE;
  uint8_t ownerId = NO_OWNER;
  uint32_t confirmationStart = 0;
  bool confirmationActive = false;
  bool releasePending = false;
};

// Match the inactive physical outputs at the end of the LED test.
struct LEDS {
  bool busy1Led = false;
  bool busy2Led = false;
  bool powerLed = false;
  bool faultBlink = false;
  bool greenPhase = false;
  uint32_t phaseStartedAt = 0;
  bool ledStateChange = false;  // Update outputs on the next leds() call
};

// Only fresh, addressed frames may advance the startup interlock.
enum class StartupState : uint8_t { WAIT_OFF, WAIT_ON, READY };

enum class AutoState : uint8_t { IDLE, ARMED, RUNNING, LOCKED };
enum class AutoStopReason : uint8_t {
  NONE, MASTER_STOP, WORK_OFF, LOCAL_TIMEOUT, RADIO_TIMEOUT,
  RADIO_OVERFLOW, SEQUENCE_ERROR, RELAY_FAULT, PERMISSION_LOST
};

struct AutoControl {
  AutoState state = AutoState::IDLE;
  Direction direction = Direction::STOP;
  uint32_t startedAt = 0;
  AutoStopReason stopReason = AutoStopReason::NONE;
};

// Only radio faults and AUTO_TIMEOUT can be acknowledged by two owner OFFs.
enum class Fault : uint8_t {
  RADIO_TIMEOUT  = 1U << 0,
  RADIO_OVERFLOW = 1U << 1,
  STORAGE_ERROR  = 1U << 2,
  RADIO_INIT     = 1U << 3,
  AUTO_TIMEOUT   = 1U << 4,
  SENSOR_ERROR   = 1U << 6,
  RELAY_ERROR    = 1U << 7
};

struct DATA {
  // Local configuration only. Owner frames establish the radio session.
  bool radioReady = false;
  RadioError radioError = RadioError::NONE;
  StartupState startup = StartupState::WAIT_OFF;
  bool linkActive = false;  // Restoring an owner does not restore a radio session.
  bool powerPending = false;  // Retry only an owner's Work ON + STOP after RX drains.
  uint8_t faultMask = 0;
  bool sequenceFault = false;  // Mode or direction changed without STOP
  bool recoveryOffSeen = false;  // First of two consecutive owner OFF frames
  uint32_t msgTime = 0;  // Last addressed frame from this panel
};

// Ownership and persistent storage
uint8_t crc8(const uint8_t* bytes, size_t length);
bool acceptOwner(const RadioCommand& incoming);
void updateConfirmation(uint32_t now);
void cancelSelection();
void updateOwnerRelease();

// Startup and relay control
bool initHC12();
void initLedOutputs();
void ledSelfTest();
void initRelayOutputs();
void disableRelays();
Direction getAppliedDirection();
bool applyDirection(Direction requested);
bool checkRelays();
bool readRelayFault(bool& latched);
bool saveRelayFault();
#ifdef RELAY_SERVICE_STAND
bool initializeRelayRecords();
#endif

// Main loop tasks
bool receiveRadio();
bool radioInputPending();
void work();
bool autoTimeoutExpired(uint32_t now);
void cancelAuto();
void resetAuto(AutoStopReason reason);
void resetRadioInput();

// Returns true if the current receive attempt must be abandoned.
bool protection(uint32_t now);
bool hasFault(Fault fault);
bool hasAnyFault();
void setFault(Fault fault);
bool idleCommandAccepted();
void processWorkOff();
void leds();

// Shared objects defined in main.ino
extern AutoControl autoControl;
extern RadioCommand command;
extern Ownership ownership;
extern LEDS led;
extern DATA data;
extern SoftwareSerial HC12;
