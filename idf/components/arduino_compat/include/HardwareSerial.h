#pragma once

// Arduino HardwareSerial subset over the ESP-IDF UART driver (used for UART1, the B&G Network).

#include <stddef.h>
#include <stdint.h>

#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

typedef enum {
  UART_NO_ERROR,
  UART_BREAK_ERROR,
  UART_BUFFER_FULL_ERROR,
  UART_FIFO_OVF_ERROR,
  UART_FRAME_ERROR,
  UART_PARITY_ERROR
} hardwareSerial_error_t;

// Line formats: data bits | parity << 8 | stop bits << 16 (ESP-IDF enum values).
#define SERIAL_CONFIG(bits, parity, stop) ((uint32_t)(bits) | ((uint32_t)(parity) << 8) | ((uint32_t)(stop) << 16))
#define SERIAL_8N1 SERIAL_CONFIG(UART_DATA_8_BITS, UART_PARITY_DISABLE, UART_STOP_BITS_1)
#define SERIAL_8N2 SERIAL_CONFIG(UART_DATA_8_BITS, UART_PARITY_DISABLE, UART_STOP_BITS_2)
#define SERIAL_8E1 SERIAL_CONFIG(UART_DATA_8_BITS, UART_PARITY_EVEN, UART_STOP_BITS_1)
#define SERIAL_8E2 SERIAL_CONFIG(UART_DATA_8_BITS, UART_PARITY_EVEN, UART_STOP_BITS_2)
#define SERIAL_8O1 SERIAL_CONFIG(UART_DATA_8_BITS, UART_PARITY_ODD, UART_STOP_BITS_1)
#define SERIAL_8O2 SERIAL_CONFIG(UART_DATA_8_BITS, UART_PARITY_ODD, UART_STOP_BITS_2)

class HardwareSerial {
 public:
  typedef void (*OnReceiveErrorCb)(hardwareSerial_error_t error);

  explicit HardwareSerial(uart_port_t port) : m_port(port) {}

  // Before begin(), as with Arduino.
  void setRxBufferSize(size_t size) { m_rx_buffer_size = size; }
  // Called from the UART event task (parity / frame / break / overflow errors).
  void onReceiveError(OnReceiveErrorCb cb) { m_on_error = cb; }

  void begin(unsigned long baud, uint32_t config = SERIAL_8N1, int rx_pin = -1, int tx_pin = -1);
  void end();
  int available();
  int read();
  size_t write(const uint8_t *buf, size_t len);
  size_t write(uint8_t c) { return write(&c, 1); }

 private:
  static void eventTask(void *arg);

  uart_port_t m_port;
  size_t m_rx_buffer_size = 256;
  OnReceiveErrorCb m_on_error = nullptr;
  QueueHandle_t m_queue = nullptr;
  TaskHandle_t m_task = nullptr;
  bool m_started = false;
};

extern HardwareSerial Serial1;
