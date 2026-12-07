#pragma once

// Arduino Preferences subset over NVS. Same NVS types as the Arduino core (i32, u32, u8 for bool, blob), so the data
// written by one build is read by the other.

#include <stddef.h>
#include <stdint.h>

#include "nvs.h"

class Preferences {
 public:
  ~Preferences() { end(); }
  bool begin(const char *name, bool read_only = false);
  void end();

  int32_t getInt(const char *key, int32_t default_value = 0);
  uint32_t getUInt(const char *key, uint32_t default_value = 0);
  bool getBool(const char *key, bool default_value = false);
  size_t getBytes(const char *key, void *buf, size_t max_len);

  size_t putInt(const char *key, int32_t value);
  size_t putUInt(const char *key, uint32_t value);
  size_t putBool(const char *key, bool value);
  size_t putBytes(const char *key, const void *value, size_t len);

 private:
  nvs_handle_t m_handle = 0;
  bool m_open = false;
  bool m_read_only = false;
};
