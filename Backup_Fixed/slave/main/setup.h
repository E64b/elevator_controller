#define RECEIVER_ID 1 // Device ID

#define SENDER1_ID 1
#define SENDER2_ID 2

#define SOF 85

// HC-12 connections
#define HC_TX_PIN 9
#define HC_RX_PIN 10
#define HC_SET_PIN 11
#define SIZE 4

// Reserve D8 through D13. D9 through D11 are used by the HC-12.

/*Outputs*/
#define BUSY_1_LED 2 // Orange LED
#define BUSY_2_LED 3 // Blue LED
#define POWER_LED 4 // Green LED

#define UP_OUTPUT 5 // Up relay output
#define DOWN_OUTPUT 6 // Down relay output
#define POWER_RELAY 7 // 380 V power relay output

/*rotation angle sensor*/
/*
#define SENSOR_PIN_1 X //0-1023
#define SENSOR_PIN_1 X //0-1023
#define SENSOR_PIN_1 X //0-1023

#define SENSOR_MAX_POS X //0-1023
#define SENSOR_MIN_POS X //0-1023

#define SENSOR_PIN_1 X //0-1023
#define SENSOR_PIN_1 X //0-1023
#define SENSOR_PIN_1 X //0-1023
*/

#define DELAY_TIME 1000 // Startup step duration in milliseconds

#define LOSS_MSG_TIME 1000 // Radio timeout in milliseconds

#define LED_DURATION 1000 // LED blink interval in milliseconds

#define RADIO_TIMING 10 // Receiver polling interval in milliseconds
