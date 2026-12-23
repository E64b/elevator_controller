// Radio settings
#define TRANSMITTER_ID 1  // Panel ID
#define SOF 85

#define RADIO_TIMING 100  // Transmission interval in milliseconds

#define HC_TX_PIN 9
#define HC_RX_PIN 10
#define HC_SET_PIN 11
#define SIZE 4

// Button settings
#define NUM_READ 5  // Moving average window size
#define KEY_PROTECTION 200  // Button debounce interval in milliseconds

#define KEY_1_VAL 0  // Stand 1
#define KEY_2_VAL 92  // Stand 2
#define KEY_3_VAL 167  // Stand 3
#define KEY_4_VAL 231  // Stand 4
#define KEY_5_VAL 287  // Stand 5
#define KEY_6_VAL 344  // Stand 6
#define KEY_7_VAL 384  // Stand 7
#define KEY_8_VAL 419  // Stand 8
#define KEY_9_VAL 451  // Up
#define KEY_10_VAL 483  // Work
#define KEY_11_VAL 511  // Down
#define KEY_12_VAL 536  // Auto
#define KEY_RELEASED 1023  // Nominal ADC reading with all buttons released
#define TOLERANCE 15  // ADC tolerance in counts

// LED settings
#define FLASH_TIME 500  // LED flash interval in milliseconds
#define NUM_FLASH 5  // Number of flashes

// Other settings
#define DELAY_TIME 100  // Startup step duration in milliseconds
#define SAVE_TIME 60000  // Delay before saving settings, in milliseconds

#define AUTO_MODE_TIMER 198000  // Automatic movement time limit in milliseconds (unused)
