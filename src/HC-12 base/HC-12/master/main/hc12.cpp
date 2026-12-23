#include "main.h"
#include <string.h>

namespace {
enum class Parameter : uint8_t { PROBE, BAUD, MODE, CHANNEL, POWER };

// Discard at most the bytes already queued. A noisy input cannot extend the loop.
void discardInput() {
  int pending = HC12.available();
  while (pending-- > 0) HC12.read();
  HC12.overflow();  // Clear the previous transaction's overflow indicator.
}

RadioError readReply(char* reply) {
  const uint32_t start = millis();
  uint32_t last = start;
  uint8_t used = 0;
  bool ended = false;
  while (millis() - start < HC12_RESPONSE_TIMEOUT_MS) {
    if (HC12.overflow()) return RadioError::BUFFER_OVERFLOW;
    const int c = HC12.read();
    if (c < 0) {
      // Some firmware revisions omit CR/LF. Accept a quiet end of line.
      if (used && millis() - last >= HC12_REPLY_GAP_MS) {
        reply[used] = '\0';
        return RadioError::NONE;
      }
      delay(1);
      continue;
    }
    last = millis();
    if (c == '\r' || c == '\n') {
      if (used) ended = true;
      continue;
    }
    if (ended || c < 32 || c > 126) return RadioError::INVALID_RESPONSE;
    if (used >= HC12_RESPONSE_SIZE - 1) return RadioError::BUFFER_OVERFLOW;
    reply[used++] = char(c);
  }
  return used ? RadioError::RESPONSE_TIMEOUT : RadioError::NO_RESPONSE;
}

// Commands always have three digits. Only the common channel is allowed at boot.
bool formatChannel(uint8_t channel, char* command) {
  if (!channel || channel > 127) return false;
  strcpy_P(command, PSTR("AT+C000"));
  command[4] += channel / 100;
  command[5] += (channel / 10) % 10;
  command[6] += channel % 10;
  return true;
}

bool getRadioChannel(const char* reply, uint8_t& channel) {
  if (strncmp_P(reply, PSTR("OK+RC"), 5) == 0) reply += 5;
  else if (strncmp_P(reply, PSTR("OK+C"), 4) == 0) reply += 4;
  else return false;
  uint16_t number = 0;
  for (uint8_t i = 0; i < 3; ++i) {
    if (reply[i] < '0' || reply[i] > '9') return false;
    number = number * 10 + (reply[i] - '0');
  }
  if (reply[3] || !number || number > 127) return false;
  channel = uint8_t(number);
  return true;
}

bool validPower(const char* reply, bool& matches) {
  // AT+RP returns dBm, while AT+P8 acknowledges a level.
  if (strncmp_P(reply, PSTR("OK+RP:"), 6)) return false;
  reply += 6;
  while (*reply == ' ') ++reply;
  const bool negative = *reply == '-';
  if (negative || *reply == '+') ++reply;
  if (*reply < '0' || *reply > '9') return false;
  int8_t dbm = *reply++ - '0';
  if (*reply >= '0' && *reply <= '9') dbm = dbm * 10 + (*reply++ - '0');
  if (negative) dbm = -dbm;
  while (*reply == ' ') ++reply;
  if (strcmp_P(reply, PSTR("dBm"))) return false;
  matches = dbm == 20;
  return dbm >= -1 && dbm <= 20 && (dbm + 1) % 3 == 0;
}

RadioError query(Parameter param, bool& matches) {
  discardInput();
  switch (param) {
    case Parameter::PROBE:   HC12.print(F("AT")); break;
    case Parameter::BAUD:    HC12.print(F("AT+RB")); break;
    case Parameter::MODE:    HC12.print(F("AT+RF")); break;
    case Parameter::CHANNEL: HC12.print(F("AT+RC")); break;
    case Parameter::POWER:   HC12.print(F("AT+RP")); break;
  }
  char reply[HC12_RESPONSE_SIZE];
  RadioError error = readReply(reply);
  if (error != RadioError::NONE) return error;
  matches = true;
  switch (param) {
    case Parameter::PROBE:
      if (!strcmp_P(reply, PSTR("OK"))) return RadioError::NONE;
      break;
    case Parameter::BAUD:
      // A different baud rate requires service. Never issue AT+B or AT+DEFAULT.
      if (!strcmp_P(reply, PSTR("OK+B9600"))) return RadioError::NONE;
      return RadioError::BAUD_RATE_ERROR;
    case Parameter::MODE:
      if (!strncmp_P(reply, PSTR("OK+FU"), 5) &&
          reply[5] >= '1' && reply[5] <= '4' && !reply[6]) {
        matches = reply[5] == '3';
        return RadioError::NONE;
      }
      break;
    case Parameter::CHANNEL: {
      uint8_t channel;
      if (getRadioChannel(reply, channel)) {
        matches = channel == RADIO_COMMON_CHANNEL;
        return RadioError::NONE;
      }
      break;
    }
    case Parameter::POWER:
      if (validPower(reply, matches)) return RadioError::NONE;
      break;
  }
  return RadioError::INVALID_RESPONSE;
}

RadioError setRadioChannel(uint8_t channel) {
  char command[8];
  if ((!RADIO_MULTICHANNEL_ENABLED && channel != RADIO_COMMON_CHANNEL) ||
      !formatChannel(channel, command)) return RadioError::CHANNEL_ERROR;
  HC12.print(command);
  char reply[HC12_RESPONSE_SIZE];
  RadioError error = readReply(reply);
  if (error != RadioError::NONE) return error;
  uint8_t confirmed;
  return getRadioChannel(reply, confirmed) && confirmed == channel
      ? RadioError::NONE : RadioError::CHANNEL_ERROR;
}

RadioError correctSetting(Parameter param) {
  discardInput();
  if (param == Parameter::CHANNEL) return setRadioChannel(RADIO_COMMON_CHANNEL);
  if (param == Parameter::MODE) HC12.print(F("AT+FU3"));
  else if (param == Parameter::POWER) HC12.print(F("AT+P8"));
  else return RadioError::CONFIG_ERROR;

  char reply[HC12_RESPONSE_SIZE];
  RadioError error = readReply(reply);
  if (error != RadioError::NONE) return error;
  if (param == Parameter::MODE)
    return !strcmp_P(reply, PSTR("OK+FU3")) ? RadioError::NONE : RadioError::MODE_ERROR;
  return !strcmp_P(reply, PSTR("OK+P8")) ? RadioError::NONE : RadioError::POWER_ERROR;
}

RadioError verify(Parameter param) {
  RadioError error = RadioError::CONFIG_ERROR;
  for (uint8_t attempt = 0; attempt < HC12_MAX_ATTEMPTS; ++attempt) {
    bool matches = false;
    error = query(param, matches);
    if (error != RadioError::NONE) continue;
    if (matches) return RadioError::NONE;

    // Always read back before retrying a write. A lost ACK can still mean
    // the setting was saved, and an ACK alone cannot confirm the new value.
    const RadioError ack = correctSetting(param);
    error = query(param, matches);
    if (error != RadioError::NONE) continue;
    if (matches) return RadioError::NONE;
    if (ack != RadioError::NONE) error = ack;
    else if (param == Parameter::MODE) error = RadioError::MODE_ERROR;
    else if (param == Parameter::CHANNEL) error = RadioError::CHANNEL_ERROR;
    else error = RadioError::POWER_ERROR;
  }
  return error;
}

RadioError verifyRadioSettings() {
  RadioError result = verify(Parameter::PROBE);
  if (result == RadioError::NONE) result = verify(Parameter::BAUD);
  if (result == RadioError::NONE) result = verify(Parameter::MODE);
  if (result == RadioError::NONE) result = verify(Parameter::CHANNEL);
  if (result == RadioError::NONE) result = verify(Parameter::POWER);
  return result;
}
}  // namespace

bool initHC12() {
  // Startup only: no re-entry in service, even after a failed attempt.
  // A future channel handover must wait HC12_REENTER_AT_MS after SET goes high.
  if (data.radioReady || data.radioError != RadioError::NONE || data.error ||
      key.keyWork || key.keyMode || data.autoMode || key.direction != Direction::STOP ||
      radioMotionBlocked()) return false;

  digitalWrite(HC_SET_PIN, LOW);
  delay(HC12_ENTER_AT_MS);
  data.radioError = verifyRadioSettings();
  // Leave AT mode on every path, including a missing or misconfigured module.
  digitalWrite(HC_SET_PIN, HIGH);
  delay(HC12_EXIT_AT_MS);
  discardInput();
  data.radioReady = data.radioError == RadioError::NONE;
  return data.radioReady;
}
