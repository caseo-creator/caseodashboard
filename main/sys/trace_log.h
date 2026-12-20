#pragma once

// Console traces that never block the caller: the text goes into a 16 KB ring buffer, written to the console
// (UART, 115200 baud: ~11 bytes a ms) by a low-priority task. Used by the bus task, whose loop runs every ms and
// must not wait for the UART. When the buffer is full, whole lines are dropped and counted.

#include <stddef.h>

void traceStart();                                                  // the writer task (before the first trace)
void tracePuts(const char *line);                                   // line + "\n"
void tracef(const char *fmt, ...) __attribute__((format(printf, 1, 2)));  // as printf (add the "\n")
