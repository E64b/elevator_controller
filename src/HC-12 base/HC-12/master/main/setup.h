#pragma once

#include <Arduino.h>
#include <avr/wdt.h>
#include <avr/pgmspace.h>

// Hardware pins
constexpr uint8_t KEY_PIN = A0;
// Physical pins in stand order. Stand 1 uses bit 0 of the LED mask.
constexpr uint8_t LED_PINS[] PROGMEM = {1, 0, 3, 4, 5, 6, 7, 8};
constexpr uint8_t LED_COUNT = sizeof(LED_PINS) / sizeof(LED_PINS[0]);
static_assert(LED_COUNT == 8, "Expected one LED per stand");

// TX and RX are named from the HC-12 side.
constexpr uint8_t HC_TX_PIN = 9;
constexpr uint8_t HC_RX_PIN = 10;
constexpr uint8_t HC_SET_PIN = 11;

// Local HC-12 startup only. Do not probe other UART speeds.
constexpr uint32_t HC12_BAUD = 9600UL;
constexpr uint16_t HC12_ENTER_AT_MS = 50;
constexpr uint16_t HC12_EXIT_AT_MS = 100;
constexpr uint16_t HC12_REENTER_AT_MS = 200;
constexpr uint16_t HC12_RESPONSE_TIMEOUT_MS = 150;
constexpr uint8_t HC12_REPLY_GAP_MS = 10;
constexpr uint8_t HC12_MAX_ATTEMPTS = 3;
constexpr uint8_t HC12_RESPONSE_SIZE = 24;

// Radio protocol
// Override with -DPANEL_ID=2 for the second physical panel.
#ifndef PANEL_ID
#define PANEL_ID 1
#endif
static_assert(PANEL_ID == 1 || PANEL_ID == 2, "Invalid panel ID");
constexpr uint8_t TRANSMITTER_ID = PANEL_ID;

// Keep all devices on the discovery channel until group handover is supported.
constexpr uint8_t RADIO_COMMON_CHANNEL = 1;
constexpr bool RADIO_MULTICHANNEL_ENABLED = false;
static_assert(!RADIO_MULTICHANNEL_ENABLED && RADIO_COMMON_CHANNEL == 1,
              "Channel handover requires coordinated Slave support");
constexpr uint8_t PACKET_SOF = 0x55;
constexpr uint8_t PACKET_SIZE = 4;  // Excludes CRC

// Different periods let the two panels drift apart after a collision.
// All intervals are measured between frame starts, including the UART write.
constexpr uint8_t RADIO_ACTIVE_MS = TRANSMITTER_ID == 1 ? 50 : 55;
constexpr uint8_t RADIO_IDLE_MS = TRANSMITTER_ID == 1 ? 100 : 110;
// Only the repeats of STOP and POWER OFF use the retry interval.
constexpr uint8_t RADIO_RETRY_MS = TRANSMITTER_ID == 1 ? 40 : 65;
constexpr uint8_t RADIO_MIN_INTERVAL_MS = 20;
constexpr uint8_t RADIO_WORK_PREPARE_COUNT = 3;
constexpr uint8_t RADIO_AUTO_PREPARE_COUNT = 3;
constexpr uint8_t RADIO_STOP_COUNT = 3;
constexpr uint8_t RADIO_POWER_OFF_COUNT = 3;
static_assert(RADIO_ACTIVE_MS >= RADIO_MIN_INTERVAL_MS &&
              RADIO_RETRY_MS >= RADIO_MIN_INTERVAL_MS && RADIO_IDLE_MS >= RADIO_ACTIVE_MS,
              "Invalid radio timing");
static_assert(RADIO_WORK_PREPARE_COUNT >= 2, "Startup needs two neutral frames");
static_assert(RADIO_AUTO_PREPARE_COUNT && RADIO_STOP_COUNT && RADIO_POWER_OFF_COUNT, "Missing critical frames");

// Keyboard
// An odd window selects one actual reading as the median.
constexpr uint8_t ADC_SAMPLES = 5;
constexpr uint32_t ADC_INTERVAL_MS = 2UL;
// Confirm a press once, then require a stable release before rearming.
constexpr uint32_t KEY_PRESS_MS = 25UL;
constexpr uint32_t KEY_RELEASE_MS = 20UL;
// A longer sampling gap invalidates both the median and pending events.
constexpr uint32_t ADC_MAX_GAP_MS = 20UL;
static_assert(ADC_MAX_GAP_MS >= ADC_INTERVAL_MS, "ADC gap shorter than sample period");
constexpr uint16_t ADC_TOLERANCE = 10;  // Maximum deviation from a button's nominal ADC reading.

constexpr uint16_t ADC_MAX_VALUE = 1023;
constexpr uint16_t KEY_RELEASE_OFFSET = 50;

// Calibrated ADC readings in physical button order. Keep the table in Flash.
constexpr uint16_t KEY_VALUES[] PROGMEM = {
    0,   // Stand 1
   92,   // Stand 2
  167,   // Stand 3
  231,   // Stand 4
  287,   // Stand 5
  344,   // Stand 6
  384,   // Stand 7
  419,   // Stand 8
  451,   // Up
  483,   // Work
  511,   // Down
  536    // Auto
};

constexpr uint8_t KEY_COUNT = sizeof(KEY_VALUES) / sizeof(KEY_VALUES[0]);
static_assert(KEY_COUNT == 12, "Expected 12 physical buttons");

// Both endpoints are inclusive, so even one shared ADC count is an overlap.
constexpr bool validateKeyRanges(uint8_t index = 1) {
  return index >= KEY_COUNT ||
         (KEY_VALUES[index] > KEY_VALUES[index - 1] + 2UL * ADC_TOLERANCE &&
          validateKeyRanges(index + 1));
}

static_assert(validateKeyRanges(), "ADC button ranges overlap or are not sorted");
static_assert(KEY_RELEASE_OFFSET > ADC_TOLERANCE, "Release overlaps Auto");
static_assert(KEY_VALUES[KEY_COUNT - 1] + 1UL * KEY_RELEASE_OFFSET <= ADC_MAX_VALUE,
              "Release threshold exceeds the ADC range");

// Readings from 586 through 1023 currently indicate a released keyboard.
constexpr uint16_t KEY_RELEASED_MIN = KEY_VALUES[KEY_COUNT - 1] + KEY_RELEASE_OFFSET;

// LED indicators
constexpr uint32_t LED_INIT_DELAY_MS = 100UL;
constexpr uint32_t LED_WORK_OFF_MS = 200UL;
constexpr uint32_t LED_WORK_ON_MS = 1800UL;
constexpr uint32_t LED_SLOW_PHASE_MS = 500UL;  // Auto ready or error
constexpr uint32_t LED_FAST_PHASE_MS = 250UL;  // Auto running

// Local timing starts at boot or after UART transmission completes.
constexpr uint32_t POWER_SETTLE_MS = 500UL;
constexpr uint32_t SAME_DIRECTION_MS = 500UL;
constexpr uint32_t REVERSE_MS = 2500UL;
constexpr uint32_t STARTUP_LOCK_MS = REVERSE_MS;
// Send normal STOP before the independent 198-second stand limit.
constexpr uint32_t AUTO_TIMEOUT_MS = 196000UL;

static_assert(ADC_SAMPLES >= 3 && ADC_SAMPLES % 2 == 1,
              "Median filter requires an odd window of at least 3 samples");
static_assert(PACKET_SIZE == 4, "Expected four bytes before CRC");

// Startup includes the LED test and bounded HC-12 configuration.
constexpr uint8_t WATCHDOG_STARTUP = WDTO_8S;
constexpr uint8_t WATCHDOG_RUNTIME = WDTO_250MS;
