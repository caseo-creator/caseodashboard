#include "Preferences.h"

bool Preferences::begin(const char *name, bool read_only) {
  if (m_open) end();
  if (nvs_open(name, read_only ? NVS_READONLY : NVS_READWRITE, &m_handle) != ESP_OK) return false;
  m_open = true;
  m_read_only = read_only;
  return true;
}

void Preferences::end() {
  if (!m_open) return;
  nvs_close(m_handle);
  m_open = false;
}

int32_t Preferences::getInt(const char *key, int32_t default_value) {
  int32_t v = default_value;
  if (m_open) nvs_get_i32(m_handle, key, &v);
  return v;
}

uint32_t Preferences::getUInt(const char *key, uint32_t default_value) {
  uint32_t v = default_value;
  if (m_open) nvs_get_u32(m_handle, key, &v);
  return v;
}

bool Preferences::getBool(const char *key, bool default_value) {
  uint8_t v = default_value ? 1 : 0;
  if (m_open) nvs_get_u8(m_handle, key, &v);
  return v != 0;
}

size_t Preferences::getBytes(const char *key, void *buf, size_t max_len) {
  if (!m_open || buf == nullptr) return 0;
  size_t len = 0;
  if (nvs_get_blob(m_handle, key, nullptr, &len) != ESP_OK || len > max_len) return 0;
  if (nvs_get_blob(m_handle, key, buf, &len) != ESP_OK) return 0;
  return len;
}

// Each put commits, as in the Arduino core.
size_t Preferences::putInt(const char *key, int32_t value) {
  if (!m_open || m_read_only || nvs_set_i32(m_handle, key, value) != ESP_OK || nvs_commit(m_handle) != ESP_OK) return 0;
  return sizeof(value);
}

size_t Preferences::putUInt(const char *key, uint32_t value) {
  if (!m_open || m_read_only || nvs_set_u32(m_handle, key, value) != ESP_OK || nvs_commit(m_handle) != ESP_OK) return 0;
  return sizeof(value);
}

size_t Preferences::putBool(const char *key, bool value) {
  if (!m_open || m_read_only || nvs_set_u8(m_handle, key, value ? 1 : 0) != ESP_OK || nvs_commit(m_handle) != ESP_OK) {
    return 0;
  }
  return 1;
}

size_t Preferences::putBytes(const char *key, const void *value, size_t len) {
  if (!m_open || m_read_only || value == nullptr) return 0;
  if (nvs_set_blob(m_handle, key, value, len) != ESP_OK || nvs_commit(m_handle) != ESP_OK) return 0;
  return len;
}
