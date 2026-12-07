#include "HardwareSerial.h"

#include "driver/gpio.h"
#include "esp_log.h"

HardwareSerial Serial1(UART_NUM_1);

namespace {
const char *kTag = "HardwareSerial";
}

void HardwareSerial::begin(unsigned long baud, uint32_t config, int rx_pin, int tx_pin) {
  if (m_started) end();
  uart_config_t c = {};
  c.baud_rate = static_cast<int>(baud);
  c.data_bits = static_cast<uart_word_length_t>(config & 0xFF);
  c.parity = static_cast<uart_parity_t>((config >> 8) & 0xFF);
  c.stop_bits = static_cast<uart_stop_bits_t>((config >> 16) & 0xFF);
  c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  c.source_clk = UART_SCLK_DEFAULT;
  ESP_ERROR_CHECK(uart_driver_install(m_port, static_cast<int>(m_rx_buffer_size), 0, 20, &m_queue, 0));
  ESP_ERROR_CHECK(uart_param_config(m_port, &c));
  ESP_ERROR_CHECK(uart_set_pin(m_port, tx_pin, rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
  if (rx_pin >= 0) gpio_pullup_en(static_cast<gpio_num_t>(rx_pin));  // as the Arduino core does
  // Same reception timing as the Arduino core: bytes reach the buffer after 1 idle symbol or 120 bytes in the FIFO.
  uart_set_rx_timeout(m_port, 1);
  uart_set_rx_full_threshold(m_port, 120);
  if (xTaskCreate(eventTask, "uart_event", 3072, this, configMAX_PRIORITIES - 1, &m_task) != pdPASS) {
    ESP_LOGE(kTag, "UART%d event task not created", static_cast<int>(m_port));
  }
  m_started = true;
}

void HardwareSerial::end() {
  if (!m_started) return;
  if (m_task != nullptr) {
    vTaskDelete(m_task);
    m_task = nullptr;
  }
  uart_driver_delete(m_port);
  m_queue = nullptr;
  m_started = false;
}

// Line errors go to the onReceiveError() callback, as in the Arduino core (no flush: the data stays readable).
void HardwareSerial::eventTask(void *arg) {
  HardwareSerial *self = static_cast<HardwareSerial *>(arg);
  uart_event_t event;
  for (;;) {
    if (xQueueReceive(self->m_queue, &event, portMAX_DELAY) != pdTRUE) continue;
    hardwareSerial_error_t err = UART_NO_ERROR;
    switch (event.type) {
      case UART_FIFO_OVF: err = UART_FIFO_OVF_ERROR; break;
      case UART_BUFFER_FULL: err = UART_BUFFER_FULL_ERROR; break;
      case UART_BREAK: err = UART_BREAK_ERROR; break;
      case UART_PARITY_ERR: err = UART_PARITY_ERROR; break;
      case UART_FRAME_ERR: err = UART_FRAME_ERROR; break;
      default: break;
    }
    if (err != UART_NO_ERROR && self->m_on_error != nullptr) self->m_on_error(err);
  }
}

int HardwareSerial::available() {
  if (!m_started) return 0;
  size_t len = 0;
  uart_get_buffered_data_len(m_port, &len);
  return static_cast<int>(len);
}

int HardwareSerial::read() {
  if (!m_started) return -1;
  uint8_t b;
  return uart_read_bytes(m_port, &b, 1, 0) == 1 ? b : -1;
}

size_t HardwareSerial::write(const uint8_t *buf, size_t len) {
  if (!m_started) return 0;
  const int n = uart_write_bytes(m_port, buf, len);
  return n < 0 ? 0 : static_cast<size_t>(n);
}
