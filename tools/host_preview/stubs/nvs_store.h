#pragma once
// PC preview: nothing saved, every read returns its default.
#include <stddef.h>
#include <stdint.h>
class NvsStore {
 public:
  NvsStore(const char *, bool) {}
  bool ok() const { return true; }
  int32_t getInt(const char *, int32_t d) const { return d; }
  uint32_t getUInt(const char *, uint32_t d) const { return d; }
  bool getBool(const char *, bool d) const { return d; }
  size_t getBlob(const char *, void *, size_t) const { return 0; }
  bool putInt(const char *, int32_t) { return true; }
  bool putUInt(const char *, uint32_t) { return true; }
  bool putBool(const char *, bool) { return true; }
  bool putBlob(const char *, const void *, size_t) { return true; }
};
