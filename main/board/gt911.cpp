#include "gt911.h"

#include <algorithm>

#include "lcd7b_board.h"
#include "sys_time.h"

namespace {
constexpr uint16_t GT911_REG_STATUS = 0x814E;
constexpr uint16_t GT911_REG_POINTS = 0x8150;
constexpr uint8_t GT911_ADDR_LOW = 0x14;
constexpr uint8_t GT911_ADDR_HIGH = 0x5D;
}

bool GT911Touch::probeAddress(uint8_t addr) {
  i2c_master_bus_handle_t bus = Lcd7bBoard::I2cBus();
  return bus != nullptr && i2c_master_probe(bus, addr, Lcd7bBoard::kI2cTimeoutMs) == ESP_OK;
}

bool GT911Touch::scanForAddress(uint8_t &addr_out) {
  if (probeAddress(GT911_ADDR_HIGH)) {
    addr_out = GT911_ADDR_HIGH;
    return true;
  }
  if (probeAddress(GT911_ADDR_LOW)) {
    addr_out = GT911_ADDR_LOW;
    return true;
  }
  return false;
}

bool GT911Touch::begin(uint8_t addr) {
  m_addr = addr;
  m_dev = Lcd7bBoard::I2cDevice(addr);
  return m_dev != nullptr && probeAddress(addr);
}

bool GT911Touch::readReg(uint16_t reg, uint8_t *buf, size_t len) {
  if (m_dev == nullptr) return false;
  if (!Lcd7bBoard::I2cLock(0)) return false;  // bus busy (GNSS poll): no wait, the caller keeps the last state
  const uint8_t addr[2] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFF)};
  const bool ok = i2c_master_transmit_receive(m_dev, addr, sizeof(addr), buf, len, Lcd7bBoard::kI2cTimeoutMs) == ESP_OK;
  Lcd7bBoard::I2cUnlock();
  return ok;
}

bool GT911Touch::writeReg(uint16_t reg, const uint8_t *buf, size_t len) {
  if (m_dev == nullptr || len > 8) return false;
  if (!Lcd7bBoard::I2cLock(0)) return false;  // bus busy (GNSS poll): no wait, the caller keeps the last state
  uint8_t out[2 + 8] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFF)};
  for (size_t i = 0; i < len; ++i) out[2 + i] = buf[i];
  const bool ok = i2c_master_transmit(m_dev, out, 2 + len, Lcd7bBoard::kI2cTimeoutMs) == ESP_OK;
  Lcd7bBoard::I2cUnlock();
  return ok;
}

bool GT911Touch::writeByte(uint16_t reg, uint8_t value) {
  return writeReg(reg, &value, 1);
}

bool GT911Touch::readProductId(char out[5]) {
  uint8_t buf[4] = {0};
  if (!readReg(0x8140, buf, sizeof(buf))) {
    return false;
  }
  out[0] = static_cast<char>(buf[0]);
  out[1] = static_cast<char>(buf[1]);
  out[2] = static_cast<char>(buf[2]);
  out[3] = static_cast<char>(buf[3]);
  out[4] = '\0';
  return true;
}

bool GT911Touch::readStatus(uint8_t &status) {
  return readReg(GT911_REG_STATUS, &status, 1);
}

uint8_t GT911Touch::lastPoints(int16_t *x, int16_t *y, uint8_t max_points) {
  if (m_last_count == 0 || m_quiet_ms > kHoldMs) {
    m_last_count = 0;
    return 0;
  }
  const uint8_t count = std::min<uint8_t>(m_last_count, max_points);
  for (uint8_t i = 0; i < count; ++i) {
    x[i] = m_last_x[i];
    y[i] = m_last_y[i];
  }
  return count;
}

uint8_t GT911Touch::readPoints(int16_t *x, int16_t *y, uint8_t max_points) {
  const uint32_t now = millis();
  uint32_t step = now - m_prev_read_ms;
  if (step > kQuietStepMs) step = kQuietStepMs;
  m_prev_read_ms = now;
  uint8_t status = 0;
  if (!readReg(GT911_REG_STATUS, &status, 1)) {
    return lastPoints(x, y, max_points);  // I2C hiccup: keep the current state
  }

  const bool ready = (status & 0x80) != 0;
  if (!ready) {
    m_quiet_ms += step;
    return lastPoints(x, y, max_points);  // no new report yet: the finger has not moved or lifted
  }
  const uint8_t touched = static_cast<uint8_t>(status & 0x0F);
  if (touched == 0 || touched > kMaxPoints) {  // finger lifted (or invalid report)
    m_last_count = 0;
    writeByte(GT911_REG_STATUS, 0);
    return 0;
  }

  const uint8_t count = touched;
  uint8_t point_buf[8 * kMaxPoints] = {0};
  if (!readReg(GT911_REG_POINTS, point_buf, static_cast<size_t>(count) * 8U)) {
    writeByte(GT911_REG_STATUS, 0);
    return lastPoints(x, y, max_points);
  }
  writeByte(GT911_REG_STATUS, 0);

  for (uint8_t i = 0; i < count; ++i) {
    const uint8_t *p = &point_buf[i * 8U];
    m_last_x[i] = static_cast<int16_t>(p[0] | (p[1] << 8));
    m_last_y[i] = static_cast<int16_t>(p[2] | (p[3] << 8));
  }
  m_last_count = count;
  m_quiet_ms = 0;
  return lastPoints(x, y, max_points);
}
