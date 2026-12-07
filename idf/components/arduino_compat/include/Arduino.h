#pragma once

// Minimal Arduino API on top of ESP-IDF, limited to what CaseoDashboard uses: time, GPIO, Serial (console) and
// Serial1 (UART1). ARDUINO is deliberately not defined, so the NMEA2000 library keeps its plain ESP-IDF code paths.

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
using std::max;  // as the Arduino ESP32 core (std::min / std::max, not macros)
using std::min;

typedef uint8_t byte;
typedef uint16_t word;
typedef bool boolean;

#define HIGH 1
#define LOW 0
#define INPUT 0x01
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
#define INPUT_PULLDOWN 0x09

#ifndef PI
#define PI 3.1415926535897932384626433832795
#endif
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define RAD_TO_DEG 57.295779513082320876798154814105

#define DEC 10
#define HEX 16
#define BIN 2

#define F(s) (s)

// C linkage and uint32_t: the NMEA2000 library declares it so (N2kDef.h) when ARDUINO is not defined.
extern "C" uint32_t millis(void);
inline unsigned long micros() { return (unsigned long)esp_timer_get_time(); }
inline void delay(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }  // CONFIG_FREERTOS_HZ=1000: 1 tick per ms
inline void delayMicroseconds(uint32_t us) { esp_rom_delay_us(us); }

void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t val);
int digitalRead(uint8_t pin);

// Arduino Print: number formatting of print() / println(), plus printf().
class Print {
 public:
  virtual ~Print() = default;
  virtual size_t write(uint8_t c) = 0;
  virtual size_t write(const uint8_t *buf, size_t len);
  size_t write(const char *s) { return s ? write(reinterpret_cast<const uint8_t *>(s), strlen(s)) : 0; }

  size_t print(const char *s) { return write(s); }
  size_t print(char c) { return write(static_cast<uint8_t>(c)); }
  size_t print(unsigned char v, int base = DEC) { return printUnsigned(v, base); }
  size_t print(int v, int base = DEC) { return printSigned(v, base); }
  size_t print(unsigned int v, int base = DEC) { return printUnsigned(v, base); }
  size_t print(long v, int base = DEC) { return printSigned(v, base); }
  size_t print(unsigned long v, int base = DEC) { return printUnsigned(v, base); }
  size_t print(long long v, int base = DEC) { return printSigned(v, base); }
  size_t print(unsigned long long v, int base = DEC) { return printUnsigned(v, base); }
  size_t print(double v, int digits = 2);

  size_t println() { return write("\n"); }
  template <typename T>
  size_t println(T v) {
    const size_t n = print(v);
    return n + println();
  }
  template <typename T>
  size_t println(T v, int format) {
    const size_t n = print(v, format);
    return n + println();
  }

  size_t printf(const char *format, ...) __attribute__((format(printf, 2, 3)));

 private:
  size_t printSigned(long long v, int base);
  size_t printUnsigned(unsigned long long v, int base);
};

// Serial: the ESP-IDF console (stdout, UART0 115200). begin() does nothing, the console is already set up.
class ConsoleSerial : public Print {
 public:
  void begin(unsigned long) {}
  void flush() { fflush(stdout); }
  using Print::write;
  size_t write(uint8_t c) override;
  size_t write(const uint8_t *buf, size_t len) override;
};
extern ConsoleSerial Serial;

#include "HardwareSerial.h"
