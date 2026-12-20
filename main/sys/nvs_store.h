#pragma once

// One NVS namespace, open for the lifetime of the object. Values: i32, u32, bool (u8), blob. Every put commits.
// After a write, closing the store calls nvs_store_after_write() (weak, empty by default): the display port uses it
// to resynchronise the RGB panel, which a flash write can leave shifted. Any task may write.

#include <stddef.h>
#include <stdint.h>

#include "nvs.h"

extern "C" void nvs_store_after_write(void);

class NvsStore {
 public:
  NvsStore(const char *name_space, bool writable);
  ~NvsStore();
  NvsStore(const NvsStore &) = delete;
  NvsStore &operator=(const NvsStore &) = delete;

  bool ok() const { return m_open; }

  int32_t getInt(const char *key, int32_t default_value) const;
  uint32_t getUInt(const char *key, uint32_t default_value) const;
  bool getBool(const char *key, bool default_value) const;
  size_t getBlob(const char *key, void *buf, size_t max_len) const;  // 0: missing or larger than max_len

  bool putInt(const char *key, int32_t value);
  bool putUInt(const char *key, uint32_t value);
  bool putBool(const char *key, bool value);
  bool putBlob(const char *key, const void *value, size_t len);

 private:
  bool commit(esp_err_t set_result);

  nvs_handle_t m_handle = 0;
  bool m_open = false;
  bool m_wrote = false;
};
