#pragma once

#include <Arduino.h>
#include <SoftwareSerial.h>
#include "setup.h"

// Watchdog supervision and board-specific shutdown.
void startStartupWatchdog();
void startRuntimeWatchdog();
bool timer0Healthy();
void requireHealthyTimer();
void inhibitForReset();
void serviceWatchdog();

// Button IDs 1-12 match the one-based positions in KEY_VALUES.
// A reading between buttons must never count as a keyboard release.
enum class Button : uint8_t {
  NONE = 0,
  STAND_1 = 1,
  STAND_2,
  STAND_3,
  STAND_4,
  STAND_5,
  STAND_6,
  STAND_7,
  STAND_8,
  UP,
  WORK,
  DOWN,
  AUTO,
  INVALID = 255
};

// Only one direction can be transmitted at a time.
enum class Direction : uint8_t { STOP, UP, DOWN };

// These are local permissions, not confirmation from the stands.
enum class MotionBlock : uint8_t {
  NONE, NO_STANDS, WORK_DISABLED, GROUP_MISMATCH, ERROR_ACTIVE, RADIO_NOT_READY
};

// Retain the last Auto result until a new automatic run starts.
enum class AutoStopReason : uint8_t {
  NONE, USER_CANCEL, WORK_OFF, TIMEOUT, INVALID_INPUT, ADC_TIMEOUT,
  PERMISSION_LOST, CONTROLLER_ERROR
};

struct KEY {
  uint8_t selectedStands = 0;  // Bit 0 selects stand 1, bit 7 selects stand 8.
  Direction direction = Direction::STOP;
  bool keyWork = false;
  bool keyMode = false;  // Auto enabled on the panel
};

// Keep independent runtime flags separate from the stand selection mask.
enum class RadioError : uint8_t {
  NONE, NO_RESPONSE, INVALID_RESPONSE, RESPONSE_TIMEOUT, BUFFER_OVERFLOW,
  BAUD_RATE_ERROR, CHANNEL_ERROR, MODE_ERROR, POWER_ERROR, CONFIG_ERROR
};

struct DATA {
  bool selectionPending = false;  // A restored group needs an explicit Work press.
  bool selectionChanged = false;  // Save edits only after priority frames are sent.
  bool radioReady = false;  // Local configuration only, no stand acknowledgement
  RadioError radioError = RadioError::NONE;
  bool error = false;  // Latched until the controller restarts
  uint8_t lockedStands = 0;  // Group captured when Work was enabled
  bool autoMode = false;  // Automatic movement currently active
  uint32_t autoTimer = 0;  // Start time of the current automatic run
  AutoStopReason autoStopReason = AutoStopReason::NONE;
  bool keyIsPress = false;  // True only in the loop that confirms a new press
};

void initInterlock();
void updateInterlock(uint32_t now);
void powerFrameSent(bool enabled);
void rememberStop(Direction direction);
void stopBurstSent();
bool startAllowed(Direction direction, uint32_t now);

bool initHC12();
void requestWorkPrepare();
void requestAutoPrepare();
void requestRadioStop();
void requestRadioPowerOff(uint8_t stands);
bool radioMotionBlocked();
void finishRadioBurst();

void lockKeyboardUntilRelease(bool allowWorkOff = false);
MotionBlock getMotionBlock();
bool canMove();
void toggleWork();
void disableWork();
void requestMotion(Direction requested, uint32_t now);
void stopMotion(AutoStopReason reason = AutoStopReason::USER_CANCEL);
void startAutoMotion(uint32_t now);
bool autoTimeoutExpired(uint32_t now);
void motionProtection();
Direction getAuthorizedDirection();

void ledInit();
void leds();
void keys();
void sender();
void autoMode();

extern KEY key;
extern DATA data;
extern SoftwareSerial HC12;
