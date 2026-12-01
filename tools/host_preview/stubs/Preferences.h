#pragma once
#include <stdint.h>
#include <stddef.h>
class Preferences { public:
  bool begin(const char *, bool = false) { return true; } void end() {}
  int getInt(const char *, int d = 0) { return d; } bool getBool(const char *, bool d = false) { return d; }
  size_t putInt(const char *, int) { return 4; }
  uint32_t getUInt(const char *, uint32_t d = 0) { return d; } size_t putUInt(const char *, uint32_t) { return 4; }
  size_t getBytes(const char *, void *, size_t) { return 0; } size_t putBytes(const char *, const void *, size_t n) { return n; } size_t putBool(const char *, bool) { return 1; } };
