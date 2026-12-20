#include "trace_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr size_t kSize = 16384;
EXT_RAM_BSS_ATTR char g_ring[kSize];
size_t g_head = 0, g_tail = 0;  // write / read positions (head == tail: empty)
uint32_t g_dropped = 0;         // lines dropped since the last report
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t g_task = nullptr;

size_t usedLocked() { return (g_head + kSize - g_tail) % kSize; }

void push(const char *s, size_t n) {
  if (n == 0) return;
  bool ok = false;
  portENTER_CRITICAL(&g_mux);
  if (n < kSize - 1 - usedLocked()) {  // whole line or nothing
    const size_t first = n < kSize - g_head ? n : kSize - g_head;
    memcpy(g_ring + g_head, s, first);
    memcpy(g_ring, s + first, n - first);
    g_head = (g_head + n) % kSize;
    ok = true;
  } else {
    g_dropped++;
  }
  portEXIT_CRITICAL(&g_mux);
  if (ok && g_task != nullptr) xTaskNotifyGive(g_task);
}

void writerTask(void *) {
  static char chunk[256];
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
    for (;;) {
      size_t n = 0;
      uint32_t dropped = 0;
      portENTER_CRITICAL(&g_mux);
      const size_t used = usedLocked();
      n = used < sizeof(chunk) ? used : sizeof(chunk);
      for (size_t i = 0; i < n; i++) chunk[i] = g_ring[(g_tail + i) % kSize];
      g_tail = (g_tail + n) % kSize;
      dropped = g_dropped;
      g_dropped = 0;
      portEXIT_CRITICAL(&g_mux);
      if (n > 0) fwrite(chunk, 1, n, stdout);
      if (dropped > 0) printf("[trace] %lu lines dropped (console too slow)\n", (unsigned long)dropped);
      if (n == 0) break;
    }
    fflush(stdout);
  }
}

}  // namespace

void traceStart() {
  if (g_task == nullptr) xTaskCreatePinnedToCore(writerTask, "trace", 3072, nullptr, 1, &g_task, 1);
}

void tracePuts(const char *line) {
  char buf[512];
  const int n = snprintf(buf, sizeof(buf), "%s\n", line);
  push(buf, n < 0 ? 0 : (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1);
}

void tracef(const char *fmt, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  push(buf, n < 0 ? 0 : (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1);
}
