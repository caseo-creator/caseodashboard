// Names of the B&G Network commands and data channels (debug traces and debug page).

#include "bgnet.h"

namespace {

struct ChannelName {
  uint8_t id;
  const char *name;
};
// Names cross-checked between the Oppedijk and Yachtd write-ups; others vary between sources.
const ChannelName kChannels[] = {
    {0x01, "Rudder"},     {0x1C, "AirTemp F"},  {0x1D, "AirTemp C"},  {0x1E, "SeaTemp C"},
    {0x1F, "SeaTemp C?"}, {0x27, "OffCourse"},  {0x33, "Heel"},       {0x41, "BSP kn"},
    {0x42, "BSP raw"},    {0x44, "YawRate"},    {0x49, "Heading"},    {0x4A, "Hdg raw"},
    {0x4D, "AWS kn"},     {0x4E, "AWS raw"},    {0x4F, "AWS m/s"},    {0x50, "AWS NMEA"},
    {0x51, "AWA"},        {0x52, "AWA raw"},    {0x53, "TargetTWA"},  {0x55, "TWS kn"},
    {0x56, "TWS m/s"},    {0x57, "TWA?"},       {0x59, "TWA"},        {0x64, "AvgSpd kn"},
    {0x65, "AvgSpd raw"}, {0x69, "Course"},     {0x6A, "TWD"},        {0x75, "Timer"},
    {0x77, "Polar%"},     {0x7C, "TargetBSP"},  {0x7D, "VMG?"},       {0x7F, "VMG kn"},
    {0x81, "DR dist?"},   {0x82, "TideDrift"},  {0x83, "TideSet"},    {0x86, "BaroTrend"},
    {0x87, "Baro"},       {0x8D, "Battery V"},  {0x9B, "Trim"},       {0x9C, "MastAngle"},
    {0xC1, "Depth m"},    {0xC2, "Depth ft"},   {0xC3, "Depth fm"},   {0xCD, "Log NM"},
    {0xCF, "Trip NM"},    {0xD3, "DR course"},  {0xDB, "LocalTime"},  {0xDC, "UTC"},
    {0xE8, "COG T"},      {0xE9, "COG M"},      {0xEA, "SOG"},        {0xED, "XTE"},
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
    case 0x0B: case 0x0C: return "keep-alive";
    case 0x20: case 0x21: case 0x22: return "alarm";
    case 0x68: return "data req";
    case 0x6A: return "data reply";
    case 0xC8: return "FFD off";
    case 0xC9: return "light";
    case 0xCD: case 0xCE: return "damping";
    case 0xFC: return "chan assign";
    case 0xFD: return "assign ack";
    case 0xFF: return "FFD startup";
    default:   return "";
  }
}
