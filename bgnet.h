#pragma once

// B&G Network listener on the on-board RS485 port (SP3485, terminals A1 = TX+ / B1 = TX-), with Serial debug traces.
// Every frame is printed with a millisecond timestamp: time since boot, plus the local time once the clock has been
// set from the NMEA2000 GNSS (time of reception of the frame's last byte, a few ms after it went on the wire).
// The SP3485 is used for reception only: GPIO16 (its DI input, which also drives the board's automatic direction
// circuit) is held high as a plain GPIO, so its driver is never enabled and its receiver listens all the time, also
// while this board transmits (read-back of its own bytes, collision detection).
// Transmission goes out on GPIO6 through an external open-collector stage (NPN / N-MOSFET pulling the bus line to
// 0 V, the bus pull-up gives the high level): the UART TX is inverted, so the idle UART leaves the transistor off and
// the line released. Nothing is transmitted yet.
//
// Frame: TO, FROM, SIZE, COMMAND, HEADER_CS, then SIZE body bytes, then BODY_CS.
// HEADER_CS makes the 5 header bytes sum to 0 (mod 256); BODY_CS likewise for the body (some sources seed it with 0x56,
// both variants are accepted and reported).

#include <Arduino.h>

// H2000/H3000: 28800 baud. Network Quad / Network Wind: 11000 baud. 8 data bits, odd parity, 2 stop bits.
#ifndef BGNET_BAUD
#define BGNET_BAUD 11000
#endif
// Schematic: SP3485 RO -> net "RS485_TXD" -> GPIO15 (ESP32 receives here), DI <- "RS485_RXD" <- GPIO16.
#ifndef BGNET_RX_PIN
#define BGNET_RX_PIN 15
#endif
#ifndef BGNET_TX_PIN
#define BGNET_TX_PIN 6  // expansion header, to the open-collector transistor
#endif
#ifndef BGNET_RS485_DI_PIN
#define BGNET_RS485_DI_PIN 16  // held high: SP3485 always receiving
#endif
// 1 = also hex-dump every received byte (rate limited), useful when no frame is recognised.
#ifndef BGNET_PRINT_RAW
#define BGNET_PRINT_RAW 0
#endif
// Print limit (frames per second), 0 = print every frame. At 115200 baud the console carries about 11 kB/s: a busy
// bus with record decoding can exceed it, the loop then waits on Serial (the UART keeps 2 kB of B&G Network input).
#ifndef BGNET_MAX_FRAMES_PER_S
#define BGNET_MAX_FRAMES_PER_S 0
#endif
#ifndef BGNET_REPORT_MS
#define BGNET_REPORT_MS 2000
#endif

// Holds the SP3485 in reception (GPIO16 high). Call first thing in setup(), BgNet_Begin() calls it again.
void BgNet_KeepTransceiverReceiving();

// Opens the UART. Call once from setup(). traces: print the frames and the periodic report on Serial.
void BgNet_Begin(bool traces);

// Link state for the top-bar LED: 0 = no traffic, 1 = valid frames in the last 2 s, 2 = only errors (bad checksums,
// parity / framing errors: wrong baud rate or A/B swapped) in the last 2 s.
int BgNet_Link();

// Call from loop(): reads the UART, decodes frames and prints them, plus a status report every BGNET_REPORT_MS.
void BgNet_Loop();
