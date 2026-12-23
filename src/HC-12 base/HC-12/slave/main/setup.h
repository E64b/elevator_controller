#pragma once

#include <Arduino.h>
#include <avr/wdt.h>

// Build with -DSTAND_ID=2 for the second physical stand.
#ifndef STAND_ID
#define STAND_ID 1
#endif

constexpr uint8_t STAND_COUNT = 8;
static_assert(STAND_ID >= 1 && STAND_ID <= STAND_COUNT && STAND_ID == int(STAND_ID),
              "Stand ID must be an integer between 1 and 8");
constexpr uint8_t RECEIVER_ID = STAND_ID;

// The radio frame contains one selection bit per physical stand.
constexpr uint8_t STAND_MASK = 1U << (RECEIVER_ID - 1);
constexpr uint8_t NO_OWNER = 0;
constexpr uint32_t OWNER_CONFIRM_MS = 10000UL;
// Count from the last addressed, neutral Work OFF frame.
constexpr uint32_t OWNER_RELEASE_MS = 60000UL;

// Leave legacy owner records untouched. Only relay faults persist.
constexpr uint16_t RELAY_SLOT_A = 32;
constexpr uint16_t RELAY_SLOT_B = 40;
constexpr uint16_t RELAY_SIGNATURE = 0xB64D;
constexpr uint8_t RELAY_FORMAT_VERSION = 1;
// Do not silently build operational firmware with an obsolete service flag.
#ifdef OWNER_SERVICE_STAND
#error "Owner service removed. Remove OWNER_SERVICE_STAND from the build."
#endif

#ifdef RELAY_SERVICE_STAND
static_assert(RELAY_SERVICE_STAND == RECEIVER_ID, "Service ID must match STAND_ID");
#endif

// Limit one continuous automatic direction command independently of the panel.
constexpr uint32_t AUTO_TIMEOUT_MS = 198000UL;

// Independent motion inhibits, all measured from local output changes.
constexpr uint32_t POWER_SETTLE_MS = 300UL;
constexpr uint32_t SAME_DIRECTION_MS = 200UL;
constexpr uint32_t REVERSE_MS = 2000UL;
constexpr uint32_t STARTUP_LOCK_MS = REVERSE_MS;

// Zero is reserved for an unassigned stand.
constexpr uint8_t PANEL_1_ID = 1;
constexpr uint8_t PANEL_2_ID = 2;
static_assert(PANEL_1_ID && PANEL_2_ID && PANEL_1_ID != PANEL_2_ID,
              "Panel IDs must be different and nonzero");

// Status LEDs
constexpr uint8_t BUSY_1_LED = 2;  // Orange, panel 1
constexpr uint8_t BUSY_2_LED = 3;  // Blue, panel 2
constexpr uint8_t POWER_LED = 4;   // Green, power command only

// Levels at the MCU pins for the current active-high relay board.
constexpr uint8_t RELAY_ON = HIGH;
constexpr uint8_t RELAY_OFF = LOW;
static_assert(RELAY_ON != RELAY_OFF, "Relay levels must be different");

constexpr uint8_t UP_OUTPUT = 5;
constexpr uint8_t DOWN_OUTPUT = 6;
constexpr uint8_t POWER_RELAY = 7;  // Main contactor command

// TX and RX are named from the HC-12 side. Keep D8, D12 and D13 reserved.
constexpr uint8_t HC_TX_PIN = 9;
constexpr uint8_t HC_RX_PIN = 10;
constexpr uint8_t HC_SET_PIN = 11;

// Local HC-12 startup only. Do not probe other UART speeds.
constexpr uint32_t HC12_BAUD = 9600UL;
constexpr uint16_t HC12_ENTER_AT_MS = 50;
constexpr uint16_t HC12_EXIT_AT_MS = 100;
constexpr uint16_t HC12_RESPONSE_TIMEOUT_MS = 150;
constexpr uint8_t HC12_REPLY_GAP_MS = 10;
constexpr uint8_t HC12_MAX_ATTEMPTS = 3;
constexpr uint8_t HC12_RESPONSE_SIZE = 24;

// Compare each pin with all previous pins at compile time only.
constexpr uint8_t USED_PINS[] = {
    BUSY_1_LED, BUSY_2_LED, POWER_LED, UP_OUTPUT, DOWN_OUTPUT,
    POWER_RELAY, HC_TX_PIN, HC_RX_PIN, HC_SET_PIN
};
constexpr bool uniquePins(uint8_t i, uint8_t j) {
  return i == sizeof(USED_PINS) / sizeof(USED_PINS[0]) ? true
       : j == i ? uniquePins(i + 1, 0)
       : USED_PINS[i] != USED_PINS[j] && uniquePins(i, j + 1);
}
static_assert(uniquePins(1, 0), "Duplicate hardware pin");

// Verify the common channel at boot. Channel handover is disabled.
constexpr uint8_t RADIO_COMMON_CHANNEL = 1;
constexpr bool RADIO_MULTICHANNEL_ENABLED = false;
static_assert(!RADIO_MULTICHANNEL_ENABLED && RADIO_COMMON_CHANNEL == 1,
              "Only single-channel operation on channel 1 is supported");

// Wire format: SOF, panel ID, data 1, data 2, CRC-8.
constexpr uint8_t PACKET_SOF = 0x55;
constexpr uint8_t PACKET_SIZE = 4;  // Bytes covered by CRC
constexpr uint8_t FRAME_SIZE = PACKET_SIZE + 1;
static_assert(FRAME_SIZE == 5, "Unexpected radio frame size");

// Three consecutive LED steps, with the radio receiver still disabled.
constexpr uint16_t LED_INIT_STEP_MS = 200;
constexpr uint32_t LED_BLINK_INTERVAL_MS = 1000UL;
// Only a confirmed neutral OFF may use the longer idle interval.
constexpr uint32_t RADIO_ACTIVE_TIMEOUT_MS = 350UL;
constexpr uint32_t RADIO_IDLE_TIMEOUT_MS = 700UL;
constexpr uint32_t RADIO_FRAME_GAP_MS = 20UL;  // Discard incomplete frames
static_assert(OWNER_RELEASE_MS > RADIO_IDLE_TIMEOUT_MS, "Release must follow link timeout");
static_assert(RADIO_FRAME_GAP_MS < RADIO_ACTIVE_TIMEOUT_MS,
              "Frame gap must be shorter than radio timeout");

static_assert(RADIO_ACTIVE_TIMEOUT_MS <= RADIO_IDLE_TIMEOUT_MS,
              "Active timeout must not exceed idle timeout");

// Version 2: assign the optical shaft sensor pin after hardware selection.

// Startup includes the LED test and bounded HC-12 configuration.
constexpr uint8_t WATCHDOG_STARTUP = WDTO_8S;
constexpr uint8_t WATCHDOG_RUNTIME = WDTO_250MS;
