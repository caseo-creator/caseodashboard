#include "nvs_store.h"

NvsStore::NvsStore(const char *name_space, bool writable) {
  m_open = nvs_open(name_space, writable ? NVS_READWRITE : NVS_READONLY, &m_handle) == ESP_OK;
}

extern "C" __attribute__((weak)) void nvs_store_after_write(void) {}

NvsStore::~NvsStore() {
  if (m_open) nvs_close(m_handle);
  if (m_wrote) nvs_store_after_write();
}

int32_t NvsStore::getInt(const char *key, int32_t default_value) const {
  int32_t v = default_value;
  if (m_open && nvs_get_i32(m_handle, key, &v) != ESP_OK) v = default_value;
  return v;
}

uint32_t NvsStore::getUInt(const char *key, uint32_t default_value) const {
  uint32_t v = default_value;
  if (m_open && nvs_get_u32(m_handle, key, &v) != ESP_OK) v = default_value;
  return v;
}

bool NvsStore::getBool(const char *key, bool default_value) const {
  uint8_t v = default_value ? 1 : 0;
  if (m_open && nvs_get_u8(m_handle, key, &v) != ESP_OK) v = default_value ? 1 : 0;
  return v != 0;
}

size_t NvsStore::getBlob(const char *key, void *buf, size_t max_len) const {
  if (!m_open || buf == nullptr) return 0;
  size_t len = 0;
  if (nvs_get_blob(m_handle, key, nullptr, &len) != ESP_OK || len > max_len) return 0;
  if (nvs_get_blob(m_handle, key, buf, &len) != ESP_OK) return 0;
  return len;
}

bool NvsStore::commit(esp_err_t set_result) {
  m_wrote = true;
  return set_result == ESP_OK && nvs_commit(m_handle) == ESP_OK;
}

bool NvsStore::putInt(const char *key, int32_t value) { return m_open && commit(nvs_set_i32(m_handle, key, value)); }

bool NvsStore::putUInt(const char *key, uint32_t value) { return m_open && commit(nvs_set_u32(m_handle, key, value)); }

bool NvsStore::putBool(const char *key, bool value) {
  return m_open && commit(nvs_set_u8(m_handle, key, value ? 1 : 0));
}

bool NvsStore::putBlob(const char *key, const void *value, size_t len) {
  return m_open && value != nullptr && commit(nvs_set_blob(m_handle, key, value, len));
}
