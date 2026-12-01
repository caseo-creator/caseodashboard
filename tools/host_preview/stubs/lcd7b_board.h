#pragma once
#include <stdint.h>
namespace Lcd7bBoard {
inline void BeeperStart(uint32_t, uint32_t, uint16_t) {} inline void BeeperStop() {} inline void BeepShort() {}
inline bool SetBacklight(bool) { return true; } inline bool SetBacklightPwm(uint8_t) { return true; }
inline uint8_t SliderValueToBacklightPwm(int16_t v) { return (uint8_t)v; } }
