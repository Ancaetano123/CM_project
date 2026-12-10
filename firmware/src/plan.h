// A "plan" describes one test: which settings to step through, how many packets on each,
// and who transmits. The board that starts a test sends the plan in a START packet; both
// ends then build the same timetable from it, so they change settings at the same moments
// without talking to each other again.
#pragma once
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "hal.h"
#include "lora_math.h"
#include "packets.h"

enum : uint8_t { MODE_SWEEP = 1, MODE_PING = 2, MODE_ADR = 3 };

struct Plan {
  uint8_t  mode;         // MODE_SWEEP, MODE_PING or MODE_ADR
  bool     rev;          // false: the board that starts the test transmits. true: the other one does
  uint8_t  dst;          // node the test is for, 0 = every board that hears the START
  uint16_t run;          // number that identifies this test in the logs
  uint32_t freqHz;
  uint8_t  sfMask;       // bit 0 = SF7 ... bit 5 = SF12
  uint8_t  bwMask;       // bit 0 = 125 kHz, bit 1 = 250 kHz, bit 2 = 500 kHz
  uint8_t  crMask;       // bit 0 = 4/5 ... bit 3 = 4/8
  uint8_t  nPwr;  int8_t  pwr[4];   // power levels, dBm at the antenna
  uint8_t  nLen;  uint8_t len[4];   // payload lengths, bytes
  uint16_t n;            // packets per setting (adr: duration in seconds)
  uint16_t dcPermille;   // pacing: share of time on air in tenths of a percent (100 = 10 %)
};

// One line of the timetable: a setting, and when its slot starts and ends (counted from T0).
struct Slot {
  PhyCfg   phy;
  uint8_t  len;
  uint32_t toaUs;        // time on air of one packet (formula)
  uint32_t periodUs;     // from the start of one packet to the start of the next
  uint64_t offsetUs;     // slot start
  uint64_t durUs;        // slot length
};

static const uint32_t BW_LIST_HZ[3] = {125000UL, 250000UL, 500000UL};
static const uint32_t GUARD_PRE_US  = 250000;   // the receiver is ready this long before the first packet
static const uint32_t GUARD_POST_US = 150000;   // and stays this long after the last one could end
static const uint32_t MIN_GAP_US    = 60000;    // shortest pause between packets (time to print a log line)
static const uint32_t PING_EXTRA_US = 300000;   // ping: room for the turn-around and the answer
static const uint8_t  START_LEN     = 30;

inline uint32_t planPeriodUs(const Plan& p, uint32_t toaUs) {
  // Duty cycle rule: a packet of length T is followed by silence so that T / period <= limit.
  const uint64_t paced = (uint64_t)toaUs * 1000 / p.dcPermille;
  const uint64_t least = (p.mode == MODE_PING) ? (2ULL * toaUs + PING_EXTRA_US) : ((uint64_t)toaUs + MIN_GAP_US);
  return (uint32_t)(paced > least ? paced : least);
}

// Builds the timetable. Order of the settings: payload length, power, bandwidth, coding rate,
// spreading factor (spreading factor changes fastest). Returns the number of slots, or 0 if
// there are more than `cap`.
inline uint16_t planBuild(const Plan& p, Slot* out, uint16_t cap) {
  uint16_t k = 0;
  uint64_t off = 0;
  for (uint8_t li = 0; li < p.nLen; li++)
    for (uint8_t pi = 0; pi < p.nPwr; pi++)
      for (uint8_t b = 0; b < 3; b++) {
        if (!(p.bwMask & (1 << b))) continue;
        for (uint8_t cr = 5; cr <= 8; cr++) {
          if (!(p.crMask & (1 << (cr - 5)))) continue;
          for (uint8_t sf = 7; sf <= 12; sf++) {
            if (!(p.sfMask & (1 << (sf - 7)))) continue;
            if (k >= cap) return 0;
            Slot& s = out[k++];
            s.phy.freqHz = p.freqHz;
            s.phy.bwHz   = BW_LIST_HZ[b];
            s.phy.sf     = sf;
            s.phy.cr     = cr;
            s.phy.pwrDbm = p.pwr[pi];
            s.len        = p.len[li];
            s.toaUs      = loraToaUs(sf, s.phy.bwHz, cr, s.len);
            s.periodUs   = planPeriodUs(p, s.toaUs);
            s.offsetUs   = off;
            s.durUs      = GUARD_PRE_US + (uint64_t)p.n * s.periodUs + GUARD_POST_US;
            off += s.durUs;
          }
        }
      }
  return k;
}

inline uint64_t planDurationUs(const Plan& p, const Slot* slots, uint16_t count) {
  if (p.mode == MODE_ADR) return (uint64_t)p.n * 1000000ULL;
  if (count == 0) return 0;
  return slots[count - 1].offsetUs + slots[count - 1].durUs;
}

// ---- START packet ------------------------------------------------------------------------------------
// Common header (see packets.h) with: cfg = number of slots, seq = n, a = dst, b = mode | rev << 7,
// c = sfMask, then
//   [12] bwMask | crMask << 4   [13..16] frequency in Hz   [17] nPwr | nLen << 4
//   [18..21] power levels   [22..25] lengths   [26..27] pacing   [28..29] time to T0 in 10 ms steps
// "Time to T0" counts from the end of this packet.
inline size_t startEncode(const Plan& p, uint16_t count, uint32_t toT0Us, uint8_t src, uint8_t* out) {
  PktHeader h;
  h.type = PKT_START;  h.src = src;  h.run = p.run;  h.cfg = count;  h.seq = p.n;
  h.a = (int8_t)p.dst;
  h.b = (int8_t)(p.mode | (p.rev ? 0x80 : 0));
  h.c = (int8_t)p.sfMask;
  pktBuild(out, PKT_MIN_LEN, h);
  out[12] = (uint8_t)(p.bwMask | (p.crMask << 4));
  out[13] = (uint8_t)(p.freqHz & 0xFF);         out[14] = (uint8_t)((p.freqHz >> 8) & 0xFF);
  out[15] = (uint8_t)((p.freqHz >> 16) & 0xFF); out[16] = (uint8_t)((p.freqHz >> 24) & 0xFF);
  out[17] = (uint8_t)(p.nPwr | (p.nLen << 4));
  for (int i = 0; i < 4; i++) out[18 + i] = (uint8_t)p.pwr[i];
  for (int i = 0; i < 4; i++) out[22 + i] = p.len[i];
  out[26] = (uint8_t)(p.dcPermille & 0xFF);     out[27] = (uint8_t)(p.dcPermille >> 8);
  const uint32_t ticks = toT0Us / 10000;        // 10 ms steps
  out[28] = (uint8_t)(ticks & 0xFF);            out[29] = (uint8_t)((ticks >> 8) & 0xFF);
  return START_LEN;
}

inline bool startDecode(const uint8_t* d, size_t len, Plan* p, uint16_t* count, uint32_t* toT0Us, uint8_t* src) {
  PktHeader h;
  if (len != START_LEN || !pktParse(d, len, &h) || h.type != PKT_START) return false;
  p->run = h.run;  *count = h.cfg;  p->n = h.seq;
  p->dst = (uint8_t)h.a;
  p->mode = (uint8_t)(h.b & 0x7F);
  p->rev = ((uint8_t)h.b & 0x80) != 0;
  p->sfMask = (uint8_t)h.c;
  p->bwMask = d[12] & 0x0F;  p->crMask = d[12] >> 4;
  p->freqHz = (uint32_t)d[13] | ((uint32_t)d[14] << 8) | ((uint32_t)d[15] << 16) | ((uint32_t)d[16] << 24);
  p->nPwr = d[17] & 0x0F;    p->nLen = d[17] >> 4;
  for (int i = 0; i < 4; i++) p->pwr[i] = (int8_t)d[18 + i];
  for (int i = 0; i < 4; i++) p->len[i] = d[22 + i];
  p->dcPermille = (uint16_t)(d[26] | (d[27] << 8));
  *toT0Us = (uint32_t)(d[28] | (d[29] << 8)) * 10000UL;
  *src = h.src;
  // refuse anything that does not make sense, so a damaged packet cannot start a test
  if (p->mode < MODE_SWEEP || p->mode > MODE_ADR) return false;
  if (p->nPwr < 1 || p->nPwr > 4 || p->nLen < 1 || p->nLen > 4) return false;
  if (p->n == 0 || p->dcPermille == 0 || p->dcPermille > 1000) return false;
  if (!(p->sfMask & 0x3F) || !(p->bwMask & 0x07) || !(p->crMask & 0x0F)) return false;
  for (int i = 0; i < p->nLen; i++) if (p->len[i] < PKT_MIN_LEN) return false;
  return true;
}

// ---- reading a plan from a typed command ----------------------------------------------------------------
// Reads "7-12" or "7,9,12" into out[]. Returns the number of values, 0 on a format error.
inline uint8_t planReadList(const char* v, int* out, uint8_t cap) {
  uint8_t n = 0;
  if (!*v) return 0;
  const char* dash = strchr(v + 1, '-');           // "+1" so a leading minus sign is not a range
  if (dash && !strchr(v, ',')) {
    const int a = atoi(v), b = atoi(dash + 1);
    for (int x = a; x <= b && n < cap; x++) out[n++] = x;
    return n;
  }
  while (*v && n < cap) {
    out[n++] = atoi(v);
    const char* comma = strchr(v, ',');
    if (!comma) break;
    v = comma + 1;
  }
  return n;
}

// Fills `p` from text such as "sf=7-12 bw=125,250 n=40 to=2". On an error, `err` says what is wrong.
inline bool planParse(uint8_t mode, const char* args, Plan* p, char* err, size_t errCap) {
  memset(p, 0, sizeof(*p));
  p->mode = mode;
  p->freqHz = RDV_FREQ_HZ;
  p->sfMask = (mode == MODE_ADR) ? 0x20 : 0x3F;    // sweep and ping: SF7 to SF12
  p->bwMask = 0x01;                                // 125 kHz
  p->crMask = 0x01;                                // 4/5
  p->nPwr = 1;  p->pwr[0] = DEF_PWR_DBM;
  p->nLen = 1;  p->len[0] = (mode == MODE_ADR) ? 12 : 20;
  p->n = (mode == MODE_ADR) ? 300 : (mode == MODE_PING ? 10 : 20);
  p->dcPermille = 0;                               // 0 = use the limit of the sub-band
  err[0] = 0;

  char buf[160];
  strncpy(buf, args ? args : "", sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = 0;
  for (char* tok = strtok(buf, " \t"); tok; tok = strtok(NULL, " \t")) {
    char* eq = strchr(tok, '=');
    if (!eq) { snprintf(err, errCap, "'%s' is not key=value", tok); return false; }
    *eq = 0;
    const char* key = tok;
    const char* val = eq + 1;
    int list[8];
    if (!strcmp(key, "to"))        p->dst = (uint8_t)atoi(val);
    else if (!strcmp(key, "rev"))  p->rev = atoi(val) != 0;
    else if (!strcmp(key, "n") || !strcmp(key, "time")) {
      const long v = atol(val);
      if (v < 1 || v > 65535) { snprintf(err, errCap, "%s must be 1 to 65535", key); return false; }
      p->n = (uint16_t)v;
    }
    else if (!strcmp(key, "freq")) {
      const double f = atof(val);
      p->freqHz = (uint32_t)(f < 100000.0 ? f * 1e6 + 0.5 : f + 0.5);   // MHz or Hz
    }
    else if (!strcmp(key, "dc")) {
      const double pc = atof(val);
      if (pc < 0.1 || pc > 10.0) { snprintf(err, errCap, "dc is a percentage from 0.1 to 10"); return false; }
      p->dcPermille = (uint16_t)(pc * 10.0 + 0.5);
    }
    else if (!strcmp(key, "sf")) {
      const uint8_t k = planReadList(val, list, 8);
      p->sfMask = 0;
      for (uint8_t i = 0; i < k; i++) {
        if (list[i] < 7 || list[i] > 12) { snprintf(err, errCap, "sf must be 7 to 12"); return false; }
        p->sfMask |= (uint8_t)(1 << (list[i] - 7));
      }
      if (!k) { snprintf(err, errCap, "sf: write 7-12 or 7,9,12"); return false; }
    }
    else if (!strcmp(key, "bw")) {
      const uint8_t k = planReadList(val, list, 8);
      p->bwMask = 0;
      for (uint8_t i = 0; i < k; i++) {
        if (list[i] == 125) p->bwMask |= 1;
        else if (list[i] == 250) p->bwMask |= 2;
        else if (list[i] == 500) p->bwMask |= 4;
        else { snprintf(err, errCap, "bw must be 125, 250 or 500 (kHz)"); return false; }
      }
      if (!k) { snprintf(err, errCap, "bw: write 125 or 125,250"); return false; }
    }
    else if (!strcmp(key, "cr")) {
      const uint8_t k = planReadList(val, list, 8);
      p->crMask = 0;
      for (uint8_t i = 0; i < k; i++) {
        if (list[i] < 5 || list[i] > 8) { snprintf(err, errCap, "cr must be 5 to 8 (5 means 4/5)"); return false; }
        p->crMask |= (uint8_t)(1 << (list[i] - 5));
      }
      if (!k) { snprintf(err, errCap, "cr: write 5 or 5,8"); return false; }
    }
    else if (!strcmp(key, "pwr")) {
      const uint8_t k = planReadList(val, list, 8);
      if (k < 1 || k > 4) { snprintf(err, errCap, "pwr: one to four values, for example 14,10,6"); return false; }
      p->nPwr = k;
      for (uint8_t i = 0; i < k; i++) {
        if (list[i] < -9 || list[i] > MAX_PWR_DBM) { snprintf(err, errCap, "pwr must be -9 to %d dBm", MAX_PWR_DBM); return false; }
        p->pwr[i] = (int8_t)list[i];
      }
    }
    else if (!strcmp(key, "len")) {
      const uint8_t k = planReadList(val, list, 8);
      if (k < 1 || k > 4) { snprintf(err, errCap, "len: one to four values, for example 12,50,100,200"); return false; }
      p->nLen = k;
      for (uint8_t i = 0; i < k; i++) {
        if (list[i] < PKT_MIN_LEN || list[i] > 255) { snprintf(err, errCap, "len must be %d to 255 bytes", PKT_MIN_LEN); return false; }
        p->len[i] = (uint8_t)list[i];
      }
    }
    else { snprintf(err, errCap, "unknown key '%s'", key); return false; }
  }

  // the widest bandwidth must fit in one sub-band at this frequency
  uint32_t widest = 125000;
  if (p->bwMask & 2) widest = 250000;
  if (p->bwMask & 4) widest = 500000;
  const int band = bandIndex(p->freqHz, widest);
  if (band < 0) {
    snprintf(err, errCap, "%lu kHz at %.3f MHz does not fit in an EU868 sub-band (500 kHz fits at freq=868.3)",
             (unsigned long)(widest / 1000), p->freqHz / 1e6);
    return false;
  }
  if (p->dcPermille == 0 || p->dcPermille > BANDS[band].dcPermille) {
    if (p->dcPermille > BANDS[band].dcPermille) {
      halLog("# dc lowered to the limit of this sub-band (%s)", BANDS[band].name);
    }
    p->dcPermille = BANDS[band].dcPermille;
  }
  if ((mode != MODE_SWEEP || p->rev) && p->dst == 0) {
    snprintf(err, errCap, "say which board answers: add to=<its node number>");
    return false;
  }
  if (mode == MODE_ADR) {
    const bool oneBw = p->bwMask == 1 || p->bwMask == 2 || p->bwMask == 4;
    const bool oneCr = p->crMask == 1 || p->crMask == 2 || p->crMask == 4 || p->crMask == 8;
    if (!oneBw || !oneCr || p->nPwr != 1 || p->nLen != 1) {
      snprintf(err, errCap, "adr takes one bw, one cr, one pwr and one len");
      return false;
    }
  }
  return true;
}
