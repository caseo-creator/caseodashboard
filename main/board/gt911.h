#pragma once

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"

class GT911Touch {
public:
  bool begin(uint8_t addr);  // on the board I2C bus (Lcd7bBoard::I2cBus)
  uint8_t address() const { return m_addr; }
  uint8_t readPoints(int16_t *x, int16_t *y, uint8_t max_points);
  static bool probeAddress(uint8_t addr);
  static bool scanForAddress(uint8_t &addr_out);
  bool readProductId(char out[5]);
  bool readStatus(uint8_t &status);

private:
  bool readReg(uint16_t reg, uint8_t *buf, size_t len);
  bool writeReg(uint16_t reg, const uint8_t *buf, size_t len);
  bool writeByte(uint16_t reg, uint8_t value);

  i2c_master_dev_handle_t m_dev = nullptr;
  uint8_t m_addr = 0;

  // Last report: returned again while the GT911 has no new one ready (it reports every ~10 ms, the touch is polled
  // more often). Reporting "no touch" in between made LVGL see press / release / press, i.e. double clicks.
  static constexpr uint8_t kMaxPoints = 5;
  // No new report for this long while polled: the finger is considered lifted (the GT911 normally says so itself).
  // Only the time between two reads that found nothing new counts, at most kQuietStepMs each: a caller held up
  // (the UI rendering a page at the start of a slide) or a bus busy with the GNSS receiver is not a silent panel;
  // counting it lifted the finger in the middle of slow slides.
  static constexpr uint32_t kHoldMs = 100;
  static constexpr uint32_t kQuietStepMs = 20;
  uint32_t m_quiet_ms = 0;     // polled time without a new report
  uint32_t m_prev_read_ms = 0;
  uint8_t m_last_count = 0;
  int16_t m_last_x[kMaxPoints] = {};
  int16_t m_last_y[kMaxPoints] = {};

  uint8_t lastPoints(int16_t *x, int16_t *y, uint8_t max_points);
};
