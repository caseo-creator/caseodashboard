#pragma once

// CaseoDashboard UI (LVGL 9 native widgets, no images): swipeable pages (wind, tides, trip, settings),
// three themes, refreshed from the NMEA2000 data (n2k_data) or from the demo simulation.

// Builds the UI on the default display and starts its refresh timer. Call with the LVGL lock held.
void UiWidgets_Init();
