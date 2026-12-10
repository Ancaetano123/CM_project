// The few things the test logic (bench.h) needs from a board.
// hal_esp32.h implements them for the real boards, sim/hal_sim.cpp for the PC simulation.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Radio settings that change between tests. Everything else is fixed (see lora_math.h).
struct PhyCfg {
  uint32_t freqHz;
  uint32_t bwHz;     // 125000, 250000 or 500000
  uint8_t  sf;       // 7..12
  uint8_t  cr;       // 5..8 = coding rate 4/5..4/8
  int8_t   pwrDbm;   // wanted power at the antenna connector
};

struct RxPacket {
  uint8_t  data[255];
  uint8_t  len;
  bool     crcOk;    // false: the radio received the packet but its checksum is wrong
  float    rssi;     // dBm, as the SX1262 reports it
  float    snr;      // dB
  int32_t  ferrHz;   // frequency offset between the two boards
  uint64_t tUs;      // board clock when the packet was complete
};

struct TxResult {
  bool     ok;
  uint64_t tStartUs;   // transmission started
  uint64_t tDoneUs;    // radio reported "transmission done"
};

enum HalEvent { EV_TIMEOUT = 0, EV_PACKET = 1, EV_LINE = 2 };

uint64_t halNowUs();                                    // board clock, microseconds since power-up
void     halLog(const char* fmt, ...);                  // one line to the USB console
bool     halRadioApply(const PhyCfg& c);                // set the radio (it stays idle)
TxResult halRadioSend(const uint8_t* data, size_t len); // send one packet, returns when it is out
bool     halRadioListen();                              // start receiving
// Sleeps until something happens: a packet arrives (only while receiving), a line is typed,
// or the clock reaches untilUs.
HalEvent halWait(uint64_t untilUs, RxPacket* pkt, char* line, size_t lineCap);

uint8_t  halNodeId();
void     halSetNodeId(uint8_t id);
int8_t   halPwrMin();                                   // lowest and highest antenna power of this board
int8_t   halPwrMax();
bool     halSetLna(bool on);                            // Heltec V4.3 receive amplifier; false if the board has none
uint32_t halRandom();
void     halInfo(char* out, size_t cap);                // board description for the BOOT line
void     halUi(const char* l0, const char* l1, const char* l2, const char* l3);   // small screen, if any
void     halSetBeep(bool on);                           // beeps on or off (Nesso only)
void     halBeep(float snrDb);                          // short beep, pitch follows the SNR
