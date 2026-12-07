#include "Arduino.h"

#include "driver/gpio.h"

extern "C" uint32_t millis(void) { return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL); }

// ---------------------------------------------------------------------------------------------------------------------
// GPIO
// ---------------------------------------------------------------------------------------------------------------------
void pinMode(uint8_t pin, uint8_t mode) {
  gpio_config_t c = {};
  c.pin_bit_mask = 1ULL << pin;
  c.mode = (mode & OUTPUT) == OUTPUT ? GPIO_MODE_INPUT_OUTPUT : GPIO_MODE_INPUT;
  c.pull_up_en = mode == INPUT_PULLUP ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
  c.pull_down_en = mode == INPUT_PULLDOWN ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
  c.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&c);  // keeps the output level set before (digitalWrite() then pinMode(): no glitch)
}

void digitalWrite(uint8_t pin, uint8_t val) { gpio_set_level(static_cast<gpio_num_t>(pin), val ? 1 : 0); }

int digitalRead(uint8_t pin) { return gpio_get_level(static_cast<gpio_num_t>(pin)); }

// ---------------------------------------------------------------------------------------------------------------------
// Print
// ---------------------------------------------------------------------------------------------------------------------
size_t Print::write(const uint8_t *buf, size_t len) {
  size_t n = 0;
  while (len-- > 0) n += write(*buf++);
  return n;
}

size_t Print::printUnsigned(unsigned long long v, int base) {
  if (base < 2 || base > 16) base = 10;
  char buf[66];
  char *p = buf + sizeof(buf) - 1;
  *p = '\0';
  do {
    const unsigned d = static_cast<unsigned>(v % base);
    *--p = static_cast<char>(d < 10 ? '0' + d : 'A' + d - 10);
    v /= base;
  } while (v != 0);
  return write(p);
}

size_t Print::printSigned(long long v, int base) {
  if (base == 10 && v < 0) return write("-") + printUnsigned(static_cast<unsigned long long>(-(v + 1)) + 1, 10);
  return printUnsigned(static_cast<unsigned long long>(v), base);  // other bases: two's complement, as Arduino
}

size_t Print::print(double v, int digits) {
  if (isnan(v)) return write("nan");
  if (isinf(v)) return write(v < 0 ? "-inf" : "inf");
  char buf[48];
  snprintf(buf, sizeof(buf), "%.*f", digits < 0 ? 0 : digits, v);
  return write(buf);
}

size_t Print::printf(const char *format, ...) {
  char small[128];
  va_list args;
  va_start(args, format);
  const int len = vsnprintf(small, sizeof(small), format, args);
  va_end(args);
  if (len < 0) return 0;
  if (static_cast<size_t>(len) < sizeof(small)) return write(reinterpret_cast<const uint8_t *>(small), len);
  char *big = static_cast<char *>(malloc(len + 1));
  if (big == nullptr) return 0;
  va_start(args, format);
  vsnprintf(big, len + 1, format, args);
  va_end(args);
  const size_t n = write(reinterpret_cast<const uint8_t *>(big), len);
  free(big);
  return n;
}

// ---------------------------------------------------------------------------------------------------------------------
// Serial = ESP-IDF console
// ---------------------------------------------------------------------------------------------------------------------
ConsoleSerial Serial;

size_t ConsoleSerial::write(uint8_t c) { return fputc(c, stdout) == EOF ? 0 : 1; }

size_t ConsoleSerial::write(const uint8_t *buf, size_t len) { return fwrite(buf, 1, len, stdout); }
