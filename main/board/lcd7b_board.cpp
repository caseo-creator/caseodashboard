#include "lcd7b_board.h"

#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "soc/soc.h"
#include "soc/usb_serial_jtag_reg.h"
#include "soc/usb_wrap_reg.h"
#include "driver/gpio.h"

namespace Lcd7bBoard {
namespace {

static constexpr uint8_t kI2cAddress = 0x24;
static constexpr uint32_t kI2cHz = 400000;
const char *const kTag = "board";

// Register map of the 7B expander (Waveshare io_extension.h). Note: direction/output are swapped compared to the Rev 4 board.
static constexpr uint8_t kDirectionReg = 0x02; // 1 = output
static constexpr uint8_t kOutputReg = 0x03;
static constexpr uint8_t kBacklightReg = 0x05; // PWM duty, inverted: 0 = brightest, 247 = darkest (never fully off)

static constexpr uint8_t kBitTpRst = 1;     // EXIO1: touch reset (active low)
static constexpr uint8_t kBitDisp = 2;      // EXIO2: backlight enable
static constexpr uint8_t kBitLcdRst = 3;    // EXIO3: LCD reset (active low)
static constexpr uint8_t kBitSdCs = 4;      // EXIO4: TF card CS (active low)
static constexpr uint8_t kBitUsbSel = 5;    // EXIO5: low = USB on GPIO19/20, high = CAN transceiver
static constexpr uint8_t kBitLcdVddEn = 6;  // EXIO6: LCD VCOM / supply enable

static constexpr uint8_t kDirectionAllOut = 0xFF;
// Everything high except the backlight, which is switched on once the display shows a valid frame.
static constexpr uint8_t kOutputSafe = static_cast<uint8_t>(0xFF & ~(1u << kBitDisp));
static constexpr uint32_t kBeepShortMs = 30;
static constexpr uint8_t kDefaultBacklightPwm = 0;  // inverted PWM: 0 = maximum brightness

static const uint16_t kLcdResetLowMs = 20;
static const uint16_t kLcdPostResetDelayMs = 120;

i2c_master_bus_handle_t g_i2c_bus = nullptr;
struct I2cDev {
  uint8_t address;
  i2c_master_dev_handle_t handle;
};
I2cDev g_i2c_devs[8] = {};
int g_i2c_dev_count = 0;
SemaphoreHandle_t g_expander_mutex = nullptr;
SemaphoreHandle_t g_i2c_mutex = nullptr;
uint8_t g_output = kOutputSafe; // shadow of the output register
TaskHandle_t g_beeper_task_handle = nullptr;
portMUX_TYPE g_beeper_mux = portMUX_INITIALIZER_UNLOCKED;
volatile bool g_beeper_start_req = false;
volatile bool g_beeper_stop_req = false;
volatile uint32_t g_beeper_req_on_ms = 0;
volatile uint32_t g_beeper_req_off_ms = 0;
volatile uint16_t g_beeper_req_repeat = 0;

bool writeRegUnlocked(uint8_t reg, uint8_t value) {
  i2c_master_dev_handle_t dev = I2cDevice(kI2cAddress);
  const uint8_t buf[2] = {reg, value};
  return dev != nullptr && i2c_master_transmit(dev, buf, sizeof(buf), kI2cTimeoutMs) == ESP_OK;
}

bool writeOutputUnlocked(uint8_t value) {
  const bool ok = writeRegUnlocked(kOutputReg, value);
  if (ok) {
    g_output = value;
  }
  return ok;
}

// Expander writes wait for the bus up to 500 ms: a GNSS poll holds it for its whole length, several hundred ms
// while the receiver empties its backlog after start-up (the backlight stayed off when 50 ms were not enough).
constexpr TickType_t kExpanderLockTicks = pdMS_TO_TICKS(500);

bool writeReg(uint8_t reg, uint8_t value) {
  if (!I2cLock(kExpanderLockTicks)) {
    return false;
  }
  if ((g_expander_mutex != nullptr) && (xSemaphoreTake(g_expander_mutex, pdMS_TO_TICKS(50)) != pdTRUE)) {
    I2cUnlock();
    return false;
  }

  const bool ok = writeRegUnlocked(reg, value);

  if (g_expander_mutex != nullptr) {
    xSemaphoreGive(g_expander_mutex);
  }
  I2cUnlock();

  return ok;
}

// Sets or clears one EXIO bit, serialised against touch and other expander users.
bool updateOutputBit(uint8_t bit, bool high) {
  if (!I2cLock(kExpanderLockTicks)) {
    return false;
  }
  if ((g_expander_mutex != nullptr) && (xSemaphoreTake(g_expander_mutex, pdMS_TO_TICKS(50)) != pdTRUE)) {
    I2cUnlock();
    return false;
  }

  const uint8_t updated = high ? static_cast<uint8_t>(g_output | (1u << bit))
                               : static_cast<uint8_t>(g_output & ~(1u << bit));
  // Always written: the shadow can say "on" while the expander output is off (a failed write, an expander reset).
  const bool ok = writeOutputUnlocked(updated);

  if (g_expander_mutex != nullptr) {
    xSemaphoreGive(g_expander_mutex);
  }
  I2cUnlock();

  return ok;
}

void setBuzzer(bool active) {
#if LCD7B_BUZZER_GPIO >= 0
  gpio_set_level(static_cast<gpio_num_t>(LCD7B_BUZZER_GPIO), active ? 1 : 0);
#else
  (void)active;
#endif
}

void beeperPulseOnce(uint32_t on_ms) {
  setBuzzer(true);
  vTaskDelay(pdMS_TO_TICKS(on_ms));
  setBuzzer(false);
}

void beeperTask(void *pvParameters) {
  (void)pvParameters;
#if LCD7B_BUZZER_GPIO >= 0
  gpio_reset_pin(static_cast<gpio_num_t>(LCD7B_BUZZER_GPIO));
  gpio_set_direction(static_cast<gpio_num_t>(LCD7B_BUZZER_GPIO), GPIO_MODE_OUTPUT);
#endif
  setBuzzer(false);

  uint32_t cur_on_ms = 0;
  uint32_t cur_off_ms = 0;
  uint16_t cur_repeat = 0;
  uint16_t remaining = 0;
  bool active = false;

  for (;;) {
    bool stop_req = false;
    bool start_req = false;
    uint32_t req_on_ms = 0;
    uint32_t req_off_ms = 0;
    uint16_t req_repeat = 0;

    portENTER_CRITICAL(&g_beeper_mux);
    stop_req = g_beeper_stop_req;
    start_req = g_beeper_start_req;
    req_on_ms = g_beeper_req_on_ms;
    req_off_ms = g_beeper_req_off_ms;
    req_repeat = g_beeper_req_repeat;
    if (stop_req) g_beeper_stop_req = false;
    if (start_req) g_beeper_start_req = false;
    portEXIT_CRITICAL(&g_beeper_mux);

    if (stop_req) {
      active = false;
      setBuzzer(false);
    }

    if (start_req) {
      if (req_on_ms == 0) {
        active = false;
        setBuzzer(false);
      } else if (!(active && cur_on_ms == req_on_ms && cur_off_ms == req_off_ms && cur_repeat == req_repeat)) {
        cur_on_ms = req_on_ms;
        cur_off_ms = req_off_ms;
        cur_repeat = req_repeat;
        remaining = req_repeat;
        active = true;
      }
    }

    if (!active) {
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }

    beeperPulseOnce(cur_on_ms);

    if (cur_repeat != 0) {
      if (remaining > 0) {
        remaining--;
      }
      if (remaining == 0) {
        active = false;
        continue;
      }
    }

    if (cur_off_ms > 0) {
      vTaskDelay(pdMS_TO_TICKS(cur_off_ms));
    }
  }
}

} // namespace

i2c_master_bus_handle_t I2cBus() { return g_i2c_bus; }

i2c_master_dev_handle_t I2cDevice(uint8_t address, uint32_t scl_hz) {
  for (int i = 0; i < g_i2c_dev_count; i++) {
    if (g_i2c_devs[i].address == address) return g_i2c_devs[i].handle;
  }
  if (g_i2c_bus == nullptr || g_i2c_dev_count == static_cast<int>(sizeof(g_i2c_devs) / sizeof(g_i2c_devs[0]))) {
    return nullptr;
  }
  i2c_device_config_t c = {};
  c.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  c.device_address = address;
  c.scl_speed_hz = scl_hz;
  i2c_master_dev_handle_t handle = nullptr;
  if (i2c_master_bus_add_device(g_i2c_bus, &c, &handle) != ESP_OK) return nullptr;
  g_i2c_devs[g_i2c_dev_count++] = {address, handle};
  return handle;
}

bool StartupPrepare() {
  if (g_i2c_bus == nullptr) {
    i2c_master_bus_config_t c = {};
    c.i2c_port = I2C_NUM_0;
    c.sda_io_num = kI2cSda;
    c.scl_io_num = kI2cScl;
    c.clk_source = I2C_CLK_SRC_DEFAULT;
    c.glitch_ignore_cnt = 7;
    c.flags.enable_internal_pullup = true;
    const esp_err_t err = i2c_new_master_bus(&c, &g_i2c_bus);
    if (err != ESP_OK) {
      ESP_LOGE(kTag, "I2C bus init failed: %s", esp_err_to_name(err));
      g_i2c_bus = nullptr;
      return false;
    }
  }

  // Same order as Waveshare's IO_EXTENSION_Init() + 04_CAN: mode register first, then let the CH32V003 expander
  // reconfigure its pins before sending anything else. Writing the output register first and chaining writes without
  // a pause left EXIO5 (USB/CAN select) as a weak pull-up (~0.5 V on SEL) on some boots.
  bool ok = writeRegUnlocked(kDirectionReg, kDirectionAllOut);
  vTaskDelay(pdMS_TO_TICKS(10));
  ok &= writeOutputUnlocked(kOutputSafe);  // EXIO5 high: GPIO19/20 to the CAN transceiver
  vTaskDelay(pdMS_TO_TICKS(10));
  ok &= writeRegUnlocked(kBacklightReg, kDefaultBacklightPwm);
  vTaskDelay(pdMS_TO_TICKS(10));

  ok &= writeOutputUnlocked(static_cast<uint8_t>(kOutputSafe & ~(1u << kBitLcdRst)));
  vTaskDelay(pdMS_TO_TICKS(kLcdResetLowMs));
  ok &= writeOutputUnlocked(kOutputSafe);
  vTaskDelay(pdMS_TO_TICKS(kLcdPostResetDelayMs));

  return ok;
}

void ReleaseUsbPadsForCan() {
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_DP_PULLUP);
  // Same for the USB-OTG PHY (used when "USB Mode" is TinyUSB / USB-OTG).
  CLEAR_PERI_REG_MASK(USB_WRAP_OTG_CONF_REG, USB_WRAP_USB_PAD_ENABLE);
  CLEAR_PERI_REG_MASK(USB_WRAP_OTG_CONF_REG, USB_WRAP_DP_PULLUP);
}

namespace {
// Percentage of samples where GPIO19 reads high with the internal pull-down enabled.
int canRxHighPercentWithPulldown() {
  gpio_reset_pin(kCanRx);
  gpio_set_direction(kCanRx, GPIO_MODE_INPUT);
  gpio_set_pull_mode(kCanRx, GPIO_PULLDOWN_ONLY);
  vTaskDelay(pdMS_TO_TICKS(2));
  int high = 0;
  for (int i = 0; i < 500; i++) {
    high += gpio_get_level(kCanRx);
    esp_rom_delay_us(20);  // 10 ms window
  }
  return high / 5;
}
}  // namespace

int EnsureCanRouting(int max_attempts) {
  int result = -1;
  for (int attempt = 1; attempt <= max_attempts; attempt++) {
    writeReg(kDirectionReg, kDirectionAllOut);
    // Through the locked shadow update: the UI task can switch the backlight bit at the same time.
    updateOutputBit(kBitUsbSel, true);
    vTaskDelay(pdMS_TO_TICKS(20));
    // Transceiver RXD is push-pull high on an idle bus; some frames on a busy bus still leave it mostly high.
    if (canRxHighPercentWithPulldown() > 50) {
      result = attempt;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(50 * attempt));  // give the expander time to finish booting
  }
  gpio_set_pull_mode(kCanRx, GPIO_FLOATING);
  return result;
}

bool Begin() {
  if (g_expander_mutex == nullptr) {
    g_expander_mutex = xSemaphoreCreateMutex();
  }
  if (g_i2c_mutex == nullptr) {
    g_i2c_mutex = xSemaphoreCreateRecursiveMutex();  // recursive: a driver can hold the bus across several transfers
  }
  return (g_expander_mutex != nullptr) && (g_i2c_mutex != nullptr);
}

namespace {
// GT911 INT pin, no pull resistor (a pull-up left on it stops the GT911 from reporting touches).
void touchIntMode(gpio_mode_t mode) {
  gpio_config_t c = {};
  c.pin_bit_mask = 1ULL << kTouchInt;
  c.mode = mode;
  c.pull_up_en = GPIO_PULLUP_DISABLE;
  c.pull_down_en = GPIO_PULLDOWN_DISABLE;
  c.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&c);
}
}  // namespace

bool TouchResetPulse() {
  // GT911 latches its I2C address from INT at the rising edge of RST: INT low -> 0x5D (Waveshare 08_TOUCH sequence).
  gpio_set_level(kTouchInt, 0);
  touchIntMode(GPIO_MODE_INPUT_OUTPUT);
  if (!updateOutputBit(kBitTpRst, false)) {
    touchIntMode(GPIO_MODE_INPUT);
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(100));
  const bool ok = updateOutputBit(kBitTpRst, true);
  vTaskDelay(pdMS_TO_TICKS(10));
  touchIntMode(GPIO_MODE_INPUT);  // released: the GT911 drives it
  vTaskDelay(pdMS_TO_TICKS(190));
  return ok;
}

bool StartBeeperTask(BaseType_t core_id, UBaseType_t priority, uint32_t stack_words) {
  if (g_beeper_task_handle != nullptr) {
    return true;
  }
  return xTaskCreatePinnedToCore(beeperTask, "lcd7bBeep", stack_words, nullptr, priority, &g_beeper_task_handle, core_id) == pdPASS;
}

void BeeperStart(uint32_t on_ms, uint32_t off_ms, uint16_t repeat) {
  portENTER_CRITICAL(&g_beeper_mux);
  g_beeper_req_on_ms = on_ms;
  g_beeper_req_off_ms = off_ms;
  g_beeper_req_repeat = repeat;
  g_beeper_start_req = true;
  portEXIT_CRITICAL(&g_beeper_mux);
}

void BeeperStop() {
  portENTER_CRITICAL(&g_beeper_mux);
  g_beeper_stop_req = true;
  portEXIT_CRITICAL(&g_beeper_mux);
}

void BeepShort() {
  BeeperStart(kBeepShortMs, 0, 1);
}

bool SetBacklight(bool on) {
  return updateOutputBit(kBitDisp, on);
}

bool SetBacklightPwm(uint8_t pwm) {
  if (pwm > 247) {
    pwm = 247;
  }
  return writeReg(kBacklightReg, pwm);
}

uint8_t SliderValueToBacklightPwm(int16_t slider_value) {
  uint8_t pwm = static_cast<uint8_t>(255 - static_cast<uint8_t>(slider_value));
  if (pwm > 247) {
    pwm = 247;
  }
  return pwm;
}

bool I2cLock(TickType_t timeout_ticks) {
  if (g_i2c_mutex == nullptr) return true;
  return xSemaphoreTakeRecursive(g_i2c_mutex, timeout_ticks) == pdTRUE;
}

void I2cUnlock() {
  if (g_i2c_mutex != nullptr) {
    xSemaphoreGiveRecursive(g_i2c_mutex);
  }
}

} // namespace Lcd7bBoard
