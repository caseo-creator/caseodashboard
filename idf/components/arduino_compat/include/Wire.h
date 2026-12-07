#pragma once

// Arduino TwoWire subset over the ESP-IDF i2c_master driver (IO expander, GT911 touch controller).
// endTransmission(false) followed by requestFrom() becomes one write-read transaction (repeated start).

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"

class TwoWire {
 public:
  explicit TwoWire(i2c_port_num_t port) : m_port(port) {}

  bool begin(int sda, int scl, uint32_t frequency = 100000);
  void beginTransmission(uint8_t address);
  size_t write(uint8_t data);
  size_t write(const uint8_t *data, size_t len);
  // 0: success, 2: no answer to the address, 4: other error (Arduino codes).
  uint8_t endTransmission(bool send_stop = true);
  size_t requestFrom(int address, int len);
  int available() { return (int)(m_rx_len - m_rx_pos); }
  int read() { return m_rx_pos < m_rx_len ? m_rx[m_rx_pos++] : -1; }

 private:
  static constexpr size_t kBufferSize = 128;
  static constexpr int kTimeoutMs = 50;
  static constexpr int kMaxDevices = 8;

  i2c_master_dev_handle_t device(uint8_t address);

  i2c_port_num_t m_port;
  uint32_t m_frequency = 100000;
  i2c_master_bus_handle_t m_bus = nullptr;
  struct {
    uint8_t address;
    i2c_master_dev_handle_t handle;
  } m_devices[kMaxDevices] = {};
  int m_device_count = 0;

  uint8_t m_tx_address = 0;
  uint8_t m_tx[kBufferSize] = {};
  size_t m_tx_len = 0;
  bool m_pending_write = false;  // endTransmission(false): write kept for the next requestFrom()
  uint8_t m_rx[kBufferSize] = {};
  size_t m_rx_len = 0, m_rx_pos = 0;
};

extern TwoWire Wire;
