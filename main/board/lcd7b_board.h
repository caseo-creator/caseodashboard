#pragma once

// Board support for the Waveshare ESP32-S3-Touch-LCD-7B (1024x600 RGB panel, GT911 touch,
// Waveshare IO expander at 0x24 with backlight PWM, TJA1051 CAN transceiver).

#include <stdint.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// The 7B has no buzzer on board. Set this to a free GPIO (not 6: B&G Network transmitter, see bgnet.h)
// to drive an external active buzzer (through a transistor); -1 disables the beeper.
#ifndef LCD7B_BUZZER_GPIO
#define LCD7B_BUZZER_GPIO -1
#endif

namespace Lcd7bBoard {

static constexpr gpio_num_t kI2cSda = GPIO_NUM_8;
static constexpr gpio_num_t kI2cScl = GPIO_NUM_9;
static constexpr gpio_num_t kTouchInt = GPIO_NUM_4;
static constexpr gpio_num_t kCanTx = GPIO_NUM_20;  // shared with native USB D+, routed to CAN by EXIO5
static constexpr gpio_num_t kCanRx = GPIO_NUM_19;  // shared with native USB D-, routed to CAN by EXIO5

bool StartupPrepare();
bool Begin();
bool StartBeeperTask(BaseType_t core_id = 1, UBaseType_t priority = 1, uint32_t stack_words = 2048);

void BeeperStart(uint32_t on_ms, uint32_t off_ms, uint16_t repeat);
void BeeperStop();
void BeepShort();

bool SetBacklight(bool on);
bool SetBacklightPwm(uint8_t pwm);
uint8_t SliderValueToBacklightPwm(int16_t slider_value);

// I2C bus (expander, touch, GNSS), created by StartupPrepare(). I2cDevice() adds a device on first use (cached;
// 400 kHz unless given).
i2c_master_bus_handle_t I2cBus();
i2c_master_dev_handle_t I2cDevice(uint8_t address, uint32_t scl_hz = 400000);
static constexpr int kI2cTimeoutMs = 50;

// One I2C bus for the GT911 touch panel (display task), the LC76G GNSS receiver (gnss task) and this expander
// (backlight, buzzer, CAN routing), behind one recursive lock. The LC76G drops a request when other traffic comes
// between its steps: a GNSS poll holds the lock for its whole length (usually a few tens of ms at 100 kHz, more when it has a backlog), and the
// touch panel takes the lock without waiting (I2cLock(0)), keeping its last state when the bus is busy.
bool I2cLock(TickType_t timeout_ticks = pdMS_TO_TICKS(50));
void I2cUnlock();

// Detaches the internal USB PHY from GPIO19/20 so the TWAI controller owns them (CAN path). Call before NMEA2000.Open().
void ReleaseUsbPadsForCan();

// Forces the CAN routing before the TWAI driver is installed: writes the expander mode (all outputs) and output
// registers unconditionally, then checks that the transceiver RXD really reaches GPIO19 (it drives it high on an idle
// bus, which beats the internal pull-down). Retries up to max_attempts times. The expander register read-back cannot
// be trusted: it can report 0xFF while EXIO5 is still a weak pull-up. Returns the attempt that worked, or -1.
int EnsureCanRouting(int max_attempts = 10);

// Resets the GT911 with INT held low so it comes up at address 0x5D.
bool TouchResetPulse();

} // namespace Lcd7bBoard
