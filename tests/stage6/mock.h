#pragma once
#include <cstdint>
#include <cstdio>
#include <cassert>
#include <deque>
#include <array>
#include <vector>
#include <string>
#include <cstring>
#include <cstdlib>
#undef assert
#define assert(x)                                             \
  do {                                                        \
    if (!(x)) {                                               \
      fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
      exit(1);                                                \
    }                                                         \
  } while (0)
#define F(x) x
#define PSTR(x) x
#define strcmp_P strcmp
#define strncmp_P strncmp
#define strcpy_P strcpy
#define E2END 1023
using byte = uint8_t;
using Bytes = std::vector<byte>;
enum { LOW, HIGH, OUTPUT, INPUT, A0, COM0B0 = 4, COM0B1, COM0A0, COM0A1 };
#define _BV(x) (1 << (x))
#define PROGMEM
#define pgm_read_word(p) (*(p))
#define pgm_read_byte(p) (*(p))
#define bitRead(v, n) (((v) >> (n)) & 1)
// Capture even a momentary relay pulse within a single loop iteration.
struct OutputPort {
  byte value = 0, raised = 0;
  operator byte() const { return value; }
  void operator=(byte next) {
    raised |= next & ~value;
    value = next;
  }
  void operator&=(byte mask) { *this = value & mask; }
  void operator^=(byte mask) { *this = value ^ mask; }
} PORTD;
byte DDRD, TCCR0A = 3, TCCR0B = 3, TIMSK0 = 1, SREG = 128;
enum {
  WGM00 = 0,
  WGM01 = 1,
  WGM02 = 3,
  CS00 = 0,
  CS01 = 1,
  CS02 = 2,
  TOIE0 = 0,
  SREG_I = 7
};
enum { WDTO_8S = 9, WDTO_250MS = 4 };
int adc = 1023;
void stall(int point);
int analogRead(int) {
  stall(1);
  return adc;
}
using Image = std::array<byte, 1024>;
uint32_t t;
uint32_t millis() { return t; }
// Model the independent oscillator separately from Timer0.
struct Reset {};
struct Shutdown {};
void loop();
uint32_t wall, fedAt, limit, feeds;
int blockedAt = 0;
void advanceTime(uint32_t ms) {
  wall += ms;
  if (limit && wall - fedAt >= limit) {
    throw Reset{};
  }
}
void wdt_reset() {
  fedAt = wall;
  ++feeds;
}
void wdt_enable(byte value) {
  assert(value == WDTO_8S || value == WDTO_250MS);
  limit = value == WDTO_8S ? 8000 : 250;
}
void noInterrupts() {
  SREG = 0;
  throw Shutdown{};
}
void stall(int point) {
  if (blockedAt == point) advanceTime(limit);
}
void delay(int n) {
  advanceTime(n);
  t += n;
}
void pinMode(int, int) {}
void digitalWrite(int, int);
struct SoftwareSerial {
  std::deque<byte> q;
  Bytes frame;
  bool active = false, over = false;
  int advance = 0;
  bool overflow() {
    bool result = over;
    over = false;
    return result;
  }
  SoftwareSerial(int = 0, int = 0) {}
  void begin(int baud) {
    assert(baud == 9600);
    active = true;
  }
  std::vector<std::string> log;
  const char* (*overrideReply)(const char*, const char*) = nullptr;
  int commands = 0;
  bool absent = false, slow = false;
  void print(const char* cmd) {
    stall(3);
    commands++;
    log.emplace_back(cmd);
    delay(int(strlen(cmd)) + 1);
    if (absent) return;
    const char* reply = "OK";
    if (slow) {
      // Three tries per parameter, including write/readback retries.
      if (commands <= 6 && commands % 3) return;
      delay(138);
    }
    const bool match = !slow || (commands - 6) % 9 == 0;
    if (!strcmp(cmd, "AT+RB")) reply = "OK+B9600";
    if (!strcmp(cmd, "AT+RF")) reply = match ? "OK+FU3" : "OK+FU1";
    if (!strcmp(cmd, "AT+RC")) reply = match ? "OK+RC001" : "OK+RC002";
    if (!strcmp(cmd, "AT+RP")) reply = match ? "OK+RP:+20dBm" : "OK+RP:+17dBm";
    if (!strcmp(cmd, "AT+FU3")) reply = "OK+FU3";
    if (!strcmp(cmd, "AT+C001")) reply = "OK+C001";
    if (!strcmp(cmd, "AT+P8")) reply = "OK+P8";
    if (overrideReply) reply = overrideReply(cmd, reply);
    while (*reply) q.push_back(*reply++);
  }
  void stopListening() { active = false; }
  void listen() {
    active = true;
    q.clear();
    over = false;
  }
  int available() { return q.size(); }
  Bytes afterRead;
  int read() {
    stall(4);
    if (q.empty()) return -1;
    t += advance;
    advance = 0;
    int r = q.front();
    q.pop_front();
    if (q.empty() && !afterRead.empty()) {
      q.insert(q.end(), afterRead.begin(), afterRead.end());
      afterRead.clear();
    }
    return r;
  }
  void write(byte* b, int n) {
    stall(2);
    frame.assign(b, b + n);
#ifdef PANEL_ID
    // Approximate a 5-byte UART write at 9600 baud, excluding RF latency.
    delay(5);
#endif
  }
};
int pins[20], writes, cut = -1;
struct Memory {
  Image cells;
  void update(int a, byte v) {
#ifdef PANEL_ID
    assert(a >= 48 && a <= 50);
#else
    assert(a >= 32 && a < 48);
#endif
    assert(!(PORTD & 224));
    if (v == cells[a]) return;
    if (writes == cut) throw Reset{};
    ++writes;
    cells[a] = v;
    delay(4);
  }
  byte read(int a) {
#ifdef PANEL_ID
    assert(a >= 48 && a <= 50);
#else
    assert(a >= 32 && a < 48);
#endif
    return cells[a];
  }
  template <class V>
  V& get(int, V& v) {
    assert(false);  // Legacy configuration reads are forbidden.
    return v;
  }
  template <class V>
  void put(int, V&) {
    assert(false);
  }
} EEPROM;

// Artificial stalls advance the WDT clock without executing another loop.
template <class F>
void expectReset(int point, F f) {
  blockedAt = point;
  try {
    f();
    assert(false);
  } catch (Reset&) {
    assert(limit && wall - fedAt >= limit);
  }
  blockedAt = 0;
}

void checkShutdown(int fault) {
  switch (fault) {
    case 0:
      TCCR0A ^= 1;
      break;
    case 1:
      TCCR0B = 2;
      break;
    case 2:
      TCCR0B |= 8;
      break;
    case 3:
      TIMSK0 = 0;
      break;
    case 4:
      SREG = 0;
      break;
  }
  auto count = feeds;
  try {
    loop();
    assert(false);
  } catch (Shutdown&) {
  }
  assert(feeds == count);
  expectReset(0, [] { advanceTime(250); });
  SREG = 128;
  TCCR0A = TCCR0B = 3;
  TIMSK0 = 1;
}
