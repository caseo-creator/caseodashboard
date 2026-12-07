#include "Wire.h"

#include <string.h>

#include "esp_log.h"

TwoWire Wire(I2C_NUM_0);

namespace {
const char *kTag = "Wire";
}

bool TwoWire::begin(int sda, int scl, uint32_t frequency) {
  if (m_bus != nullptr) return true;
  m_frequency = frequency;
  i2c_master_bus_config_t c = {};
  c.i2c_port = m_port;
  c.sda_io_num = static_cast<gpio_num_t>(sda);
  c.scl_io_num = static_cast<gpio_num_t>(scl);
  c.clk_source = I2C_CLK_SRC_DEFAULT;
  c.glitch_ignore_cnt = 7;
  c.flags.enable_internal_pullup = true;
  const esp_err_t err = i2c_new_master_bus(&c, &m_bus);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "I2C bus init failed: %s", esp_err_to_name(err));
    m_bus = nullptr;
    return false;
  }
  return true;
}

i2c_master_dev_handle_t TwoWire::device(uint8_t address) {
  for (int i = 0; i < m_device_count; i++) {
    if (m_devices[i].address == address) return m_devices[i].handle;
  }
  if (m_bus == nullptr || m_device_count == kMaxDevices) return nullptr;
  i2c_device_config_t c = {};
  c.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  c.device_address = address;
  c.scl_speed_hz = m_frequency;
  i2c_master_dev_handle_t handle = nullptr;
  if (i2c_master_bus_add_device(m_bus, &c, &handle) != ESP_OK) return nullptr;
  m_devices[m_device_count++] = {address, handle};
  return handle;
}

void TwoWire::beginTransmission(uint8_t address) {
  m_tx_address = address;
  m_tx_len = 0;
  m_pending_write = false;
}

size_t TwoWire::write(uint8_t data) {
  if (m_tx_len >= kBufferSize) return 0;
  m_tx[m_tx_len++] = data;
  return 1;
}

size_t TwoWire::write(const uint8_t *data, size_t len) {
  size_t n = 0;
  while (n < len && write(data[n]) == 1) n++;
  return n;
}

uint8_t TwoWire::endTransmission(bool send_stop) {
  if (m_bus == nullptr) return 4;
  if (m_tx_len == 0) {  // address probe
    return i2c_master_probe(m_bus, m_tx_address, kTimeoutMs) == ESP_OK ? 0 : 2;
  }
  if (!send_stop) {  // register address: sent with the read, as one transaction
    m_pending_write = true;
    return 0;
  }
  i2c_master_dev_handle_t dev = device(m_tx_address);
  if (dev == nullptr) return 4;
  const esp_err_t err = i2c_master_transmit(dev, m_tx, m_tx_len, kTimeoutMs);
  m_tx_len = 0;
  return err == ESP_OK ? 0 : (err == ESP_ERR_NOT_FOUND ? 2 : 4);
}

size_t TwoWire::requestFrom(int address, int len) {
  m_rx_len = m_rx_pos = 0;
  if (len <= 0) return 0;
  if (static_cast<size_t>(len) > kBufferSize) len = kBufferSize;
  i2c_master_dev_handle_t dev = device(static_cast<uint8_t>(address));
  if (dev == nullptr) return 0;
  esp_err_t err;
  if (m_pending_write && m_tx_address == address) {
    err = i2c_master_transmit_receive(dev, m_tx, m_tx_len, m_rx, len, kTimeoutMs);
  } else {
    err = i2c_master_receive(dev, m_rx, len, kTimeoutMs);
  }
  m_pending_write = false;
  m_tx_len = 0;
  if (err != ESP_OK) return 0;
  m_rx_len = static_cast<size_t>(len);
  return m_rx_len;
}
