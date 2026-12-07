// Names of the B&G Network commands and data channels (debug traces and debug page).

#include "bgnet.h"

#include <stdio.h>

namespace {

struct ChannelName {
  uint8_t id;
  const char *name;
};
// Names from github.com/ghotihook/pyfastnet (fastnet.json) and github.com/timmathews/bg-fastnet-driver (README
// menus), plus the pilot channels decoded on board (see bgnet.h); some ids have other meanings in other menus.
const ChannelName kChannels[] = {
    {0x07, "PilotAlarm"},  {0x0B, "Rudder"},      {0x1C, "AirTemp F"},   {0x1D, "AirTemp C"},
    {0x1E, "SeaTemp F"},   {0x1F, "SeaTemp C"},   {0x27, "Lift/Hdr"},    {0x29, "OffCourse"},
    {0x33, "Reaching"},    {0x34, "Heel"},        {0x41, "BSP kn"},      {0x42, "BSP raw"},
    {0x49, "Heading"},     {0x4A, "Hdg raw"},     {0x4D, "AWS kn"},      {0x4E, "AWS raw"},
    {0x4F, "AWS m/s"},     {0x50, "AWS NMEA"},    {0x51, "AWA"},         {0x52, "AWA raw"},
    {0x53, "TargetTWA"},   {0x55, "TWS kn"},      {0x56, "TWS m/s"},     {0x59, "TWA"},
    {0x64, "AvgSpd kn"},   {0x65, "AvgSpd raw"},  {0x69, "Course"},      {0x6D, "TWD"},
    {0x75, "Timer"},       {0x7D, "TargetBSP"},   {0x7F, "VMG kn"},      {0x81, "DR dist"},
    {0x82, "Leeway"},      {0x83, "TideRate"},    {0x84, "TideSet"},     {0x86, "BaroTrend"},
    {0x87, "Baro"},        {0x8D, "Battery V"},   {0x9B, "Trim"},        {0x9C, "MastAngle"},
    {0xA6, "PilotTarget"}, {0xA7, "EngageHdg"},   {0xAF, "PilotOffCrs"}, {0xB5, "PilotStat"},
    {0xC1, "Depth m"},     {0xC2, "Depth ft"},    {0xC3, "Depth fm"},    {0xCD, "Log NM"},
    {0xCF, "Trip NM"},     {0xD3, "DR course"},   {0xE4, "BTW M"},       {0xE7, "DTW"},
    {0xE9, "COG T"},       {0xEA, "COG M"},       {0xEB, "SOG"},         {0xED, "TTG"},
    {0xEE, "XTE"},
};

}  // namespace

const char *BgNet_ChannelName(uint8_t id) {
  for (const ChannelName &c : kChannels) {
    if (c.id == id) return c.name;
  }
  return "?";
}

const char *BgNet_CommandName(uint8_t cmd) {
  switch (cmd) {
    case 0x00: return "probe/reset";
    case 0x01: return "data";
    case 0x03: return "NMEA FFD";
    case 0x0C: return "keep-alive";
    case 0x20: case 0x21: case 0x22: return "alarm";
    case 0x68: return "data req";
    case 0x6A: return "data reply";
    case 0xC8: return "FFD off";
    case 0xC9: return "light";
    case 0xCD: case 0xCE: return "damping";
    case 0xFC: return "chan assign";
    case 0x02: return "label";
    case 0x0A: return "hello";
    case 0xF6: case 0xF7: case 0xF8: return "page";
    case 0xFA: return "ack";
    case 0xFB: return "request";
    case 0xFD: return "ack";
    case 0xFE: return "reset";
    case 0xFF: return "FFD startup";
    default:   return "";
  }
}

void BgNet_FormatValue(const BgNetCounter &c, char *out, size_t cap) {
  const uint8_t *d = c.data;
  static const uint16_t kDiv[4] = {1, 10, 100, 1000};
  const uint16_t div = kDiv[(c.fmt >> 6) & 3];
  const uint8_t type = c.fmt & 0x0F;
  if (c.len >= 2 && (type == 0x1 || type == 0x8) && c.id != 0xB5) {
    const int32_t v = type == 0x1 ? (int16_t)((d[0] << 8) | d[1]) : (((d[0] & 1) << 8) | d[1]);  // x8: 9-bit value
    if (div == 1) snprintf(out, cap, "%ld", (long)v);
    else snprintf(out, cap, "%.*f", div == 10 ? 1 : div == 100 ? 2 : 3, (double)v / div);
    return;
  }
  if (c.len >= 2 && type == 0x3) {  // segment + 8-bit value, segment bit 7 = port (negative)
    const int v = (d[0] & 0x80) ? -d[1] : d[1];
    if (div == 1) snprintf(out, cap, "%d", v);
    else snprintf(out, cap, "%.*f", div == 10 ? 1 : div == 100 ? 2 : 3, (double)v / div);
    return;
  }
  if (type == 0xF) {
    snprintf(out, cap, "--");
    return;
  }
  if (type == 0x7) {
    size_t n = 0;
    for (int i = 0; i < c.len && n + 1 < cap; i++) {
      if (d[i] >= 0x21 && d[i] < 0x7F) out[n++] = (char)d[i];
    }
    out[n] = '\0';
    return;
  }
  if (c.len >= 2 && type == 0x5) {
    snprintf(out, cap, "%02u:%02u", d[0], d[1]);
    return;
  }
  size_t n = 0;  // bit field or unknown format: hex
  out[0] = '\0';
  const int shown = c.len > 4 ? 3 : c.len;  // fits the debug list column
  for (int i = 0; i < shown && n + 3 < cap; i++) n += snprintf(out + n, cap - n, "%02X", d[i]);
  if (shown < c.len && n + 2 < cap) snprintf(out + n, cap - n, "..");
}

const char *BgNet_PilotAlarmText(uint16_t code) {
  switch (code) {
    case 3: return "Moteur de barre";  // "RUD DRV" on the B&G display (rudder drive fault)
    case 12: return "Erreur réseau";  // "NET ERR" on the B&G display
    case 6: return "Pas de NMEA";  // GPS steering without navigation data (seen on the controller as "no nmea")
    default: return "";
  }
}

const char *BgNet_SteerModeName(uint8_t steer) {
  switch (steer) {
    case kBgNetSteerCompass: return "Compas";
    case kBgNetSteerPower: return "Power";
    case kBgNetSteerNav: return "Nav";
    case kBgNetSteerVane: return "Vent";
    default: {
      static char buf[12];
      snprintf(buf, sizeof(buf), "Mode %u", steer);
      return buf;
    }
  }
}
