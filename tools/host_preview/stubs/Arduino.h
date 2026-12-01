#pragma once
#include <stdint.h>
#include <initializer_list>
#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
uint32_t millis();
struct HostSerial { template <typename... A> int printf(const char *f, A... a) { return ::printf(f, a...); }
  void println(const char *s) { puts(s); } };
extern HostSerial Serial;
