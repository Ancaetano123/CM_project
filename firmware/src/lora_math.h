// LoRa formulas shared by both ends: symbol time, time on air, demodulation limit, EU868 sub-bands.
// Plain C++ with no board code, so the PC simulation in sim/ uses the same file.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Packet settings that never change in this firmware:
// 8 preamble symbols, explicit header, payload CRC on, private sync word 0x12.
static const uint16_t LORA_PREAMBLE = 8;
static const uint8_t  LORA_SYNC     = 0x12;

// Duration of one symbol in microseconds: 2^SF / BW.
inline uint32_t loraSymbolUs(uint8_t sf, uint32_t bwHz) {
  return (uint32_t)((1000000ULL << sf) / bwHz);
}

// Low data rate optimisation: the radio turns it on when a symbol lasts 16 ms or more
// (SF11 and SF12 at 125 kHz, SF12 at 250 kHz). Same rule as RadioLib.
inline bool loraLdro(uint8_t sf, uint32_t bwHz) {
  return loraSymbolUs(sf, bwHz) >= 16000;
}

// Time on air in microseconds of a packet with `len` payload bytes.
// Formula from the SX1262 datasheet (section 6.1.4). cr is 5..8 for coding rate 4/5..4/8.
inline uint32_t loraToaUs(uint8_t sf, uint32_t bwHz, uint8_t cr, size_t len) {
  int32_t bits = 8 * (int32_t)len + 16 /* CRC */ - 4 * sf + 8 + 20 /* explicit header */;
  if (bits < 0) bits = 0;
  const int32_t perSymbol = 4 * (sf - (loraLdro(sf, bwHz) ? 2 : 0));
  const uint32_t coded = (uint32_t)((bits + perSymbol - 1) / perSymbol) * cr;   // ceil(bits / perSymbol) * cr
  // symbols = preamble + 4.25 + 8 + coded. Counted in quarter symbols to keep the 0.25.
  const uint32_t quarterSymbols = (LORA_PREAMBLE + 8) * 4 + 17 + coded * 4;
  return (uint32_t)(((uint64_t)loraSymbolUs(sf, bwHz) * quarterSymbols) / 4);
}

// Lowest signal-to-noise ratio at which the SX1262 still demodulates, in tenths of a dB
// (datasheet: -7.5 dB at SF7 and 2.5 dB lower for every step up to -20 dB at SF12).
inline int16_t loraSnrLimitX10(uint8_t sf) {
  return (int16_t)(-75 - 25 * ((int16_t)sf - 7));
}

// ---- EU 863 to 870 MHz sub-bands (ERC Recommendation 70-03, Annex 1) --------------------------------
struct Band {
  uint32_t    loHz, hiHz;
  uint16_t    dcPermille;    // duty cycle limit in tenths of a percent: 100 = 10 %
  const char* name;
};
static const Band BANDS[] = {
  {863000000UL, 865000000UL,   1, "863-865 MHz, 0.1 %"},
  {865000000UL, 868000000UL,  10, "865-868 MHz, 1 %"},
  {868000000UL, 868600000UL,  10, "868-868.6 MHz, 1 %"},
  {868700000UL, 869200000UL,   1, "868.7-869.2 MHz, 0.1 %"},
  {869400000UL, 869650000UL, 100, "869.4-869.65 MHz, 10 %"},
  {869700000UL, 870000000UL,  10, "869.7-870 MHz, 1 %"},
};
static const int N_BANDS = (int)(sizeof(BANDS) / sizeof(BANDS[0]));

// Index of the sub-band that contains the whole signal (centre frequency +- half the bandwidth),
// or -1 if the signal does not fit in any of them.
inline int bandIndex(uint32_t freqHz, uint32_t bwHz) {
  for (int i = 0; i < N_BANDS; i++) {
    if (freqHz - bwHz / 2 >= BANDS[i].loHz && freqHz + bwHz / 2 <= BANDS[i].hiHz) return i;
  }
  return -1;
}
