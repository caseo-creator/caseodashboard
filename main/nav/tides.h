// Tide prediction by harmonic synthesis (no network needed): heights above chart datum and next high / low waters.
// Constants: TICON-3 (see tides_data.h) for St Helier and Saint-Malo; Carteret, St Peter Port and Alderney by the SHOM
// secondary-port differences on Saint-Malo. Heights are above chart datum (SHOM mean levels; for the
// secondary ports the SHOM height differences).
#pragma once

#include <stdbool.h>
#include <time.h>

namespace tides {

enum Port { kCarteret, kStPeterPort, kStHelier, kAlderney, kPortCount };

struct Event {
  time_t utc;
  float height;  // m above chart datum
  bool high;
  int coef;      // high waters: French tide coefficient (20..120), low waters: -1
};

// French tide coefficient (SHOM definition): amplitude of the semi-diurnal tide at Brest divided by 3.05 m, x 100.
// The same for every French port; 45 = mean neap, 70 = mean tide, 95 = mean spring, 120 = highest.
int coefficientAt(time_t utc);

const char *portName(int port);
bool portAvailable(int port);

// Height (m above chart datum) at utc, and whether the tide is rising.
bool heightAt(int port, time_t utc, float *height, bool *rising);

// High / low waters after utc (at most max, within the next ~62 h). Returns the number found.
int nextEvents(int port, time_t utc, Event *out, int max);

}  // namespace tides
