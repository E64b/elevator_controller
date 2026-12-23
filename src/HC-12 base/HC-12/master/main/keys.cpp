#include "main.h"

// Keep the input state machine private to the keyboard module.
enum class KeyboardState : uint8_t {
  WAIT_RELEASE, IDLE, DEBOUNCE_PRESS, PRESSED, DEBOUNCE_RELEASE, CONFIRM_WORK_OFF
};

enum class ButtonEvent : uint8_t { NONE, PRESSED, HELD, RELEASED, INVALID };

struct KeyboardData {
  // A button held during startup or recovery must not generate a command.
  KeyboardState state = KeyboardState::WAIT_RELEASE;
  Button candidate = Button::NONE;
  Button active = Button::NONE;
  uint32_t stateTimer = 0;
};

static KeyboardData keyboard;
static uint32_t adcTimer = 0;
static uint8_t sampleCount = 0;

// Return false until the window contains only real ADC readings.
static bool medianFilter(uint16_t newValue, uint16_t& filteredValue) {
  static uint16_t samples[ADC_SAMPLES];
  static uint8_t index = 0;

  // Replace the oldest reading and wrap around the circular buffer.
  samples[index] = newValue;
  if (++index >= ADC_SAMPLES) {
    index = 0;
  }

  if (sampleCount < ADC_SAMPLES) {
    ++sampleCount;
    if (sampleCount < ADC_SAMPLES) return false;
  }

  // Insertion-sort a copy so the next update still replaces the oldest sample.
  uint16_t sorted[ADC_SAMPLES];
  for (uint8_t i = 0; i < ADC_SAMPLES; ++i) {
    const uint16_t value = samples[i];
    uint8_t j = i;
    while (j > 0 && sorted[j - 1] > value) {
      sorted[j] = sorted[j - 1];
      --j;
    }
    sorted[j] = value;
  }

  // The median is an actual reading, avoiding synthetic levels between keys.
  filteredValue = sorted[ADC_SAMPLES / 2];
  return true;
}

// AVR Flash tables require a program-memory read at runtime.
static uint16_t readKeyValue(uint8_t index) {
  return pgm_read_word(&KEY_VALUES[index]);
}

// Decode a filtered sample without changing the state of the panel.
static Button detectButton(uint16_t adcValue) {
  if (adcValue > ADC_MAX_VALUE) return Button::INVALID;
  if (adcValue >= KEY_RELEASED_MIN) return Button::NONE;

  for (uint8_t i = 0; i < KEY_COUNT; ++i) {
    const uint16_t nominal = readKeyValue(i);
    // Subtract the smaller value first, including for stand 1 at zero.
    const uint16_t difference = adcValue >= nominal
        ? adcValue - nominal
        : nominal - adcValue;

    if (difference <= ADC_TOLERANCE) {
      // Array indices start at zero, physical button IDs start at one.
      return static_cast<Button>(i + 1);
    }
  }

  // Never guess the nearest button in a gap between valid ranges.
  return Button::INVALID;
}

// Discard any held button or pending press when permission is lost.
void lockKeyboardUntilRelease(bool allowWorkOff) {
  keyboard = KeyboardData{};
  // Work may reach the median just after timeout. Keep OFF available
  // while blocking all other actions until a full stable release.
  if (allowWorkOff) {
    keyboard.state = KeyboardState::CONFIRM_WORK_OFF;
    keyboard.candidate = Button::INVALID;
  }
}

// A press that started during a burst must not finish debouncing afterwards.
// Preserve an OFF confirmation and any permitted stand edit already in progress.
void finishRadioBurst() {
  if (keyboard.state == KeyboardState::CONFIRM_WORK_OFF) return;
  if (!key.keyWork && keyboard.state == KeyboardState::DEBOUNCE_PRESS &&
      keyboard.candidate >= Button::STAND_1 && keyboard.candidate <= Button::STAND_8) return;
  lockKeyboardUntilRelease(key.keyWork);
}

static void stopAndLock(AutoStopReason reason) {
  stopMotion(reason);
  // Discard an armed but idle Auto selection on unreliable input too.
  key.keyMode = false;
  lockKeyboardUntilRelease();
}

static ButtonEvent updateKeyboard(Button button, uint32_t now) {
  // Work is the only cancellation button with a second action. Stop Auto
  // on the first filtered sample, then confirm Work before removing power.
  if (button == Button::WORK && keyboard.state != KeyboardState::CONFIRM_WORK_OFF &&
      (data.autoMode || (key.keyWork && radioMotionBlocked()))) {
    stopMotion(AutoStopReason::WORK_OFF);
    keyboard.candidate = Button::WORK;
    keyboard.state = KeyboardState::CONFIRM_WORK_OFF;
    keyboard.stateTimer = now;
    return ButtonEvent::NONE;
  }

  // Reject a Work press that begins during preparation, even if debounce
  // would finish after the final OFF. Never delay disabling active Work.
  if (!key.keyWork && button == Button::WORK && radioMotionBlocked() &&
      (keyboard.state == KeyboardState::IDLE || keyboard.state == KeyboardState::DEBOUNCE_PRESS)) {
    lockKeyboardUntilRelease();
    return ButtonEvent::NONE;
  }

  // Test the first filtered sample, including a change of debounce candidate.
  // Expiry during debounce must never authorize an early direction press.
  if (!data.autoMode && key.keyWork &&
      (keyboard.state == KeyboardState::IDLE || keyboard.state == KeyboardState::DEBOUNCE_PRESS) &&
      (button == Button::UP || button == Button::DOWN) &&
      !startAllowed(button == Button::UP ? Direction::UP : Direction::DOWN, now)) {
    lockKeyboardUntilRelease(true);
    return ButtonEvent::NONE;
  }

  switch (keyboard.state) {
    case KeyboardState::CONFIRM_WORK_OFF:
      // A bounce restarts confirmation. Only stable Work can disable power,
      // and no other action is accepted until the keyboard is released.
      if (button != keyboard.candidate) {
        keyboard.candidate = button;
        keyboard.stateTimer = now;
      } else if (button == Button::WORK && now - keyboard.stateTimer >= KEY_PRESS_MS) {
        disableWork();
        lockKeyboardUntilRelease();
      } else if (button == Button::NONE && now - keyboard.stateTimer >= KEY_RELEASE_MS) {
        keyboard = KeyboardData{};
        keyboard.state = KeyboardState::IDLE;
      }
      break;

    case KeyboardState::WAIT_RELEASE:
      if (button == Button::NONE) {
        keyboard.stateTimer = now;
        keyboard.state = KeyboardState::DEBOUNCE_RELEASE;
      }
      break;

    case KeyboardState::IDLE:
      if (button == Button::NONE) break;
      // Once the launch button has been released, any new input stops
      // Auto immediately, without executing the new button's action.
      if (data.autoMode || button == Button::INVALID) return ButtonEvent::INVALID;
      keyboard.candidate = button;
      keyboard.stateTimer = now;
      keyboard.state = KeyboardState::DEBOUNCE_PRESS;
      break;

    case KeyboardState::DEBOUNCE_PRESS:
      if (button == Button::NONE || button == Button::INVALID) {
        keyboard.state = KeyboardState::IDLE;
        if (button == Button::INVALID) return ButtonEvent::INVALID;
      } else if (button != keyboard.candidate) {
        // A different candidate needs its own full confirmation period.
        keyboard.candidate = button;
        keyboard.stateTimer = now;
      } else if (now - keyboard.stateTimer >= KEY_PRESS_MS) {
        keyboard.active = button;
        keyboard.state = KeyboardState::PRESSED;
        return ButtonEvent::PRESSED;
      }
      break;

    case KeyboardState::PRESSED:
      if (button == keyboard.active) return ButtonEvent::HELD;
      if (button != Button::NONE) return ButtonEvent::INVALID;

      // Stop manual motion on the first filtered release. The debounce
      // interval only delays rearming, never the stop command.
      if (!data.autoMode) stopMotion();
      keyboard.stateTimer = now;
      keyboard.state = KeyboardState::DEBOUNCE_RELEASE;
      break;

    case KeyboardState::DEBOUNCE_RELEASE:
      if (button != Button::NONE) {
        // A bounce cannot restart motion or turn into another press.
        keyboard.state = KeyboardState::WAIT_RELEASE;
        return ButtonEvent::INVALID;
      }
      if (now - keyboard.stateTimer >= KEY_RELEASE_MS) {
        keyboard.state = KeyboardState::IDLE;
        if (keyboard.active != Button::NONE) return ButtonEvent::RELEASED;
      }
      break;
  }
  return ButtonEvent::NONE;
}

static void processButton(ButtonEvent event, Button button, uint32_t now) {
  if (event == ButtonEvent::INVALID) {
    // At rest an undefined reading only cancels pending confirmation.
    if (data.autoMode || (key.keyMode && button == Button::INVALID)) {
      // Consume a valid cancellation key without performing its usual action.
      stopAndLock(button == Button::INVALID ? AutoStopReason::INVALID_INPUT
                                            : AutoStopReason::USER_CANCEL);
    } else if (keyboard.active != Button::NONE) {
      stopMotion();
      lockKeyboardUntilRelease();
    }
    return;
  }
  if (event == ButtonEvent::RELEASED) {
    keyboard.active = Button::NONE;
    return;
  }
  // HELD and NONE must never toggle a switch or reissue a direction.
  if (event != ButtonEvent::PRESSED) return;

  data.keyIsPress = true;
  switch (keyboard.active) {
    case Button::STAND_1:
    case Button::STAND_2:
    case Button::STAND_3:
    case Button::STAND_4:
    case Button::STAND_5:
    case Button::STAND_6:
    case Button::STAND_7:
    case Button::STAND_8:
      // Work locks both additions and removals until power is disabled.
      if (key.keyWork || data.error) break;
      // A stand key replaces the recalled group with a fresh selection.
      if (data.selectionPending) {
        key.selectedStands = 0;
        data.selectionPending = false;
      }
      data.selectionChanged = true;
      // Physical stand numbers start at one, mask bits start at zero.
      key.selectedStands ^= 1U << (static_cast<uint8_t>(keyboard.active) - 1);
      requestWorkPrepare();
      break;
    case Button::UP:
    case Button::DOWN:
      requestMotion(keyboard.active == Button::UP ? Direction::UP : Direction::DOWN, now);
      break;
    case Button::WORK:
      toggleWork();
      break;
    case Button::AUTO:
      if (!radioMotionBlocked() && canMove()) {
        key.keyMode = !key.keyMode;
        if (key.keyMode) requestAutoPrepare();
      }
      break;
    case Button::NONE:
    case Button::INVALID:
      break;
  }
}

void keys() {
  // Keep the press pulse valid for exactly one loop.
  data.keyIsPress = false;
  const uint32_t now = millis();
  const uint32_t elapsed = now - adcTimer;
  if (elapsed < ADC_INTERVAL_MS) return;
  adcTimer = now;

  if (elapsed > ADC_MAX_GAP_MS) {
    // Missing samples cannot prove stability. Refill the entire ring before
    // accepting input, regardless of the previous circular buffer index.
    sampleCount = 0;
    stopAndLock(AutoStopReason::ADC_TIMEOUT);
  }

  uint16_t filtered;
  if (!medianFilter(analogRead(KEY_PIN), filtered)) return;
  const Button button = detectButton(filtered);
  processButton(updateKeyboard(button, now), button, now);
}
