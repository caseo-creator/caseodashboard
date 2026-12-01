#include <Arduino.h>
#include "src/Ray_N2K/Ray_N2K.h"
#include <time.h>
#include "n2k_time.h"
#include "n2k_extra.h"
#include "bgnet.h"
LinkState N2kExtra_Link() { return LinkState::Error; }  // alone on the PC: shows the red LED
bool N2kExtra_SeaTemp(float *) { return false; }
int BgNet_Link() { return 1; }  // receiving (green); N2K above shows the error state
#include "lvgl_arduino_lcd7b.h"
HostSerial Serial;
uint32_t g_host_ms = 0;
uint32_t millis() { return g_host_ms; }
extern "C" void lvgl_port_panel_restart(void) {}
void N2kTime_Attach(tNMEA2000 &) {}
bool N2kTime_IsSet() { return false; }
bool N2kTime_Local(struct tm *) { return false; }
namespace N2K {
float A_HDG = 0.2f, A_WIND = 0.2f;
float hdgMagSmoothed() { return 0; } float cogSmoothed() { return 0; } float sogSmoothed() { return 0; }
float stwSmoothed() { return 0; } float awsSmoothed() { return 0; } float awaSmoothed() { return 0; }
float twsSmoothed() { return 0; } float twaSmoothed() { return 0; } float rdrSmoothed() { return 0; }
float dtwNmSmoothed() { return 0; } float btwSmoothed() { return 0; } float xtcNmSmoothed() { return 0; }
int16_t etwDays() { return -1; } int8_t etwHours() { return -1; } int8_t etwMinutes() { return -1; }
float depth() { return 0; } double latitude() { return 0; } double longitude() { return 0; }
bool hasFreshHDG() { return false; } bool hasFreshCOG() { return false; } bool hasFreshSOG() { return false; }
bool hasFreshSTW() { return false; } bool hasFreshAWS() { return false; } bool hasFreshAWA() { return false; }
bool hasFreshTWS() { return false; } bool hasFreshTWA() { return false; } bool hasFreshDepth() { return false; }
bool hasFreshLatitude() { return false; } bool hasFreshLongitude() { return false; } bool hasFreshRDR() { return false; }
bool hasFreshDTW() { return false; } bool hasFreshBTW() { return false; } bool hasFreshXTC() { return false; }
bool hasFreshETW() { return false; }
}
