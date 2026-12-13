// The test logic. Written as plain step-by-step code: every function reads like the
// procedure it carries out. It only talks to the board through hal.h, so the same file
// runs on the Heltec V4, on the Nesso N1 and in the PC simulation (folder sim/).
//
// How a test runs:
//   1. Every idle board listens on the rendezvous settings (config.h).
//   2. You type a command on one board, the "starter". It sends a START packet that holds the
//      whole plan and the time left until the test begins (T0).
//   3. Both ends build the same timetable from the plan and step through it by their own clocks.
//   4. At the end both go back to the rendezvous settings.
#pragma once
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "hal.h"
#include "lora_math.h"
#include "packets.h"
#include "plan.h"

// ---- state -----------------------------------------------------------------------------------------
static PhyCfg   g_rdv = {RDV_FREQ_HZ, RDV_BW_HZ, RDV_SF, RDV_CR, DEF_PWR_DBM};   // rendezvous settings
static PhyCfg   g_cur;                       // what the radio is set to now
static bool     g_listening = false;
static bool     g_abort = false;             // set when the user types "stop" during a test
static uint16_t g_run = 0;                   // number of the last test started here
static uint16_t g_helloSeq = 0;
static uint64_t g_nextTxUs[N_BANDS];         // duty cycle: earliest next transmission in each sub-band
static Slot     g_slots[MAX_CFG];            // timetable of the running test

// Collision experiment: when armed, this board transmits on top of the test packets of any sweep it hears.
struct ShadowCfg { bool on; uint8_t sf; int8_t pwr; uint8_t every; int32_t offMs; };
static ShadowCfg g_shadow = {false, 0, DEF_PWR_DBM, 2, 0};

// ---- small helpers -----------------------------------------------------------------------------------
static int8_t clampPwr(int v) {
  if (v > halPwrMax()) v = halPwrMax();
  if (v < halPwrMin()) v = halPwrMin();
  return (int8_t)v;
}

static bool setRadio(const PhyCfg& want, bool listen) {
  PhyCfg c = want;
  c.pwrDbm = clampPwr(c.pwrDbm);
  g_listening = false;
  if (!halRadioApply(c)) {
    halLog("ERR,the radio refused sf=%u bw=%lu cr=%u freq=%lu", c.sf, (unsigned long)c.bwHz, c.cr, (unsigned long)c.freqHz);
    return false;
  }
  g_cur = c;
  if (listen) g_listening = halRadioListen();
  return true;
}

static void listenAgain() { g_listening = halRadioListen(); }

// Sends one packet with the current settings and notes when this sub-band may be used again.
// Duty cycle rule used everywhere: after a packet of airtime T, the next one starts no earlier
// than T / limit after this one started (limit = 0.1 for 10 %).
static TxResult sendPacket(const uint8_t* data, size_t len) {
  TxResult r = halRadioSend(data, len);
  g_listening = false;
  const int b = bandIndex(g_cur.freqHz, g_cur.bwHz);
  if (b >= 0) {
    const uint32_t toa = loraToaUs(g_cur.sf, g_cur.bwHz, g_cur.cr, len);
    g_nextTxUs[b] = r.tStartUs + (uint64_t)toa * 1000 / BANDS[b].dcPermille;
  }
  return r;
}

static uint64_t txAllowedAtUs() {
  const int b = bandIndex(g_cur.freqHz, g_cur.bwHz);
  return b >= 0 ? g_nextTxUs[b] : 0;
}

static bool isStop(const char* line) {
  while (*line == ' ') line++;
  return !strncmp(line, "stop", 4) || !strncmp(line, "STOP", 4);
}

// Waits for a packet until the clock reaches tUs.
// Returns 1 = packet in *p, 0 = time reached, -1 = the user typed "stop".
static int waitPacket(uint64_t tUs, RxPacket* p) {
  char line[100];
  for (;;) {
    const HalEvent ev = halWait(tUs, p, line, sizeof(line));
    if (ev == EV_PACKET) return 1;
    if (ev == EV_TIMEOUT) return 0;
    if (isStop(line)) { g_abort = true; return -1; }
    halLog("# busy: only 'stop' is accepted now");
  }
}

// Sleeps until tUs. Returns false if the user typed "stop".
static bool waitUntil(uint64_t tUs) {
  RxPacket ignored;
  for (;;) {
    const int r = waitPacket(tUs, &ignored);
    if (r == 0) return true;
    if (r < 0) return false;
  }
}

static const char* modeName(uint8_t m) {
  return m == MODE_SWEEP ? "sweep" : (m == MODE_PING ? "ping" : "adr");
}

// One line in the log for every packet received during a test.
// Columns: RX,t_us,run,slot,type,src,cfg,seq,sf,bw_hz,cr,len,rssi_dbm,snr_db,ferr_hz,crc_ok,bit_err,tx_pwr_dbm
static void logRx(uint16_t run, uint16_t slot, const RxPacket& p, bool parsed, const PktHeader& h) {
  const uint16_t bitErr = p.crcOk ? 0 : pktFillerBitErrors(p.data, p.len);
  halLog("RX,%llu,%u,%u,%s,%d,%d,%d,%u,%lu,%u,%u,%.1f,%.2f,%ld,%d,%u,%d",
         (unsigned long long)p.tUs, run, slot, parsed ? pktTypeName(h.type) : "other",
         parsed ? h.src : -1, parsed ? (int)h.cfg : -1, parsed ? (int)h.seq : -1,
         g_cur.sf, (unsigned long)g_cur.bwHz, g_cur.cr, p.len, p.rssi, p.snr, (long)p.ferrHz,
         p.crcOk ? 1 : 0, bitErr, parsed ? h.a : 0);
}

// Columns: TX,t_us,run,slot,type,seq,sf,bw_hz,cr,pwr_dbm,len,toa_meas_us,toa_calc_us
static void logTx(uint16_t run, uint16_t slot, uint8_t type, uint16_t seq, size_t len, const TxResult& r) {
  halLog("TX,%llu,%u,%u,%s,%u,%u,%lu,%u,%d,%u,%lu,%lu",
         (unsigned long long)r.tStartUs, run, slot, pktTypeName(type), seq,
         g_cur.sf, (unsigned long)g_cur.bwHz, g_cur.cr, g_cur.pwrDbm, (unsigned)len,
         (unsigned long)(r.ok ? r.tDoneUs - r.tStartUs : 0),
         (unsigned long)loraToaUs(g_cur.sf, g_cur.bwHz, g_cur.cr, len));
}

// Columns: SLOT,run,slot,role,sf,bw_hz,cr,pwr_dbm,len,n,toa_us,period_us,ok,crc_fail
static void logSlot(uint16_t run, uint16_t slot, const char* role, const Slot& s, uint16_t n, uint16_t ok, uint16_t bad) {
  halLog("SLOT,%u,%u,%s,%u,%lu,%u,%d,%u,%u,%lu,%lu,%u,%u", run, slot, role, s.phy.sf, (unsigned long)s.phy.bwHz,
         s.phy.cr, s.phy.pwrDbm, s.len, n, (unsigned long)s.toaUs, (unsigned long)s.periodUs, ok, bad);
}

// When a test is stopped by hand on the transmitting board, it tells the receiver with one
// last packet on the settings in use, so the receiver does not wait for the planned end.
static void sendStop(uint16_t run) {
  const uint64_t okAt = txAllowedAtUs();
  if (okAt > halNowUs() + 20000000ULL) return;              // more than 20 s of duty cycle pause: not worth it
  RxPacket ignored;
  char line[100];
  while (halNowUs() < okAt) halWait(okAt, &ignored, line, sizeof(line));
  uint8_t pkt[PKT_MIN_LEN];
  PktHeader h = {PKT_STOP, halNodeId(), run, 0, 0, g_cur.pwrDbm, 0, 0};
  pktBuild(pkt, PKT_MIN_LEN, h);
  sendPacket(pkt, PKT_MIN_LEN);
}

static bool isStopPacket(const RxPacket& rx, bool parsed, const PktHeader& h, uint16_t run) {
  if (!rx.crcOk || !parsed || h.type != PKT_STOP || h.run != run) return false;
  halLog("# the other board stopped the test");
  g_abort = true;
  return true;
}
// "stop" typed after the START but before the test began: the other board is still waiting on the
// rendezvous settings until shortly before T0. Tell it, if the duty cycle lets us speak in time.
static void stopBeforeT0(uint16_t run, uint64_t t0) {
  uint64_t at = txAllowedAtUs();
  if (at < halNowUs()) at = halNowUs();
  const uint32_t toa = loraToaUs(g_cur.sf, g_cur.bwHz, g_cur.cr, PKT_MIN_LEN);
  if (at + toa + 500000 < t0) sendStop(run);
  else halLog("# too late to tell the other board (duty cycle pause): type stop there too, or let its test run out");
}

// =====================================================================================================
// SWEEP: the transmitter sends n numbered packets on every setting, the receiver logs what arrives.
// =====================================================================================================
static void sweepTransmit(const Plan& p, uint16_t count, uint64_t t0) {
  uint8_t pkt[255];
  for (uint16_t k = 0; k < count && !g_abort; k++) {
    const Slot& s = g_slots[k];
    if (!setRadio(s.phy, false)) continue;
    uint16_t sent = 0;
    for (uint16_t i = 0; i < p.n; i++) {
      // every packet has its own fixed moment, counted from T0, so timing errors never add up
      const uint64_t tSend = t0 + s.offsetUs + GUARD_PRE_US + (uint64_t)i * s.periodUs;
      if (!waitUntil(tSend)) break;
      PktHeader h = {PKT_DATA, halNodeId(), p.run, k, i, g_cur.pwrDbm, 0, 0};
      const size_t len = pktBuild(pkt, s.len, h);
      const TxResult r = sendPacket(pkt, len);
      logTx(p.run, k, PKT_DATA, i, len, r);
      if (r.ok) sent++;
    }
    logSlot(p.run, k, "tx", s, p.n, sent, 0);
    if (g_abort) sendStop(p.run);
  }
}

static void sweepReceive(const Plan& p, uint16_t count, uint64_t t0) {
  RxPacket rx;
  char ui1[24], ui2[24], ui3[24];
  uint64_t lastUi = 0;
  for (uint16_t k = 0; k < count && !g_abort; k++) {
    const Slot& s = g_slots[k];
    if (!setRadio(s.phy, true)) continue;
    uint16_t ok = 0, bad = 0;
    for (;;) {
      const uint64_t tEnd = t0 + s.offsetUs + s.durUs;
      const int r = waitPacket(tEnd, &rx);
      if (r <= 0) break;                                   // slot over, or "stop"
      PktHeader h;
      const bool parsed = pktParse(rx.data, rx.len, &h);
      logRx(p.run, k, rx, parsed, h);
      if (isStopPacket(rx, parsed, h, p.run)) break;
      if (!rx.crcOk) { bad++; continue; }
      if (!parsed || h.type != PKT_DATA || h.run != p.run || h.cfg != k) continue;
      ok++;
      halBeep(rx.snr);
      // Follow the transmitter's clock: this packet was due to end at a known moment.
      // Small differences are halved each time (smooth); a large one is taken out at once.
      const int64_t due = (int64_t)(t0 + s.offsetUs + GUARD_PRE_US + (uint64_t)h.seq * s.periodUs + s.toaUs);
      const int64_t late = (int64_t)rx.tUs - due;
      if (late > -2000000 && late < 2000000) {
        t0 = (uint64_t)((int64_t)t0 + ((late > 50000 || late < -50000) ? late : late / 2));
      }
      if (rx.tUs - lastUi > 400000) {                      // refresh the small screen now and then
        lastUi = rx.tUs;
        snprintf(ui1, sizeof(ui1), "SF%u BW%lu #%u", s.phy.sf, (unsigned long)(s.phy.bwHz / 1000), h.seq);
        snprintf(ui2, sizeof(ui2), "RSSI %.0f dBm", rx.rssi);
        snprintf(ui3, sizeof(ui3), "SNR %.1f  ok %u", rx.snr, ok);
        halUi("receiving", ui1, ui2, ui3);
      }
    }
    logSlot(p.run, k, "rx", s, p.n, ok, bad);
  }
}

// =====================================================================================================
// PING: like a sweep, but every packet is answered, which gives the round-trip time and the
// signal quality in both directions.
// Columns: PING,t_us,run,slot,seq,sf,bw_hz,cr,len,toa_us,rtt_us,rssi_dbm,snr_db,peer_rssi_dbm,peer_snr_db,ok
// =====================================================================================================
static void pingTransmit(const Plan& p, uint16_t count, uint64_t t0) {
  uint8_t pkt[255];
  RxPacket rx;
  for (uint16_t k = 0; k < count && !g_abort; k++) {
    const Slot& s = g_slots[k];
    if (!setRadio(s.phy, false)) continue;
    uint16_t answered = 0;
    for (uint16_t i = 0; i < p.n && !g_abort; i++) {
      const uint64_t tSend = t0 + s.offsetUs + GUARD_PRE_US + (uint64_t)i * s.periodUs;
      if (!waitUntil(tSend)) break;
      PktHeader h = {PKT_PING, halNodeId(), p.run, k, i, g_cur.pwrDbm, 0, 0};
      const size_t len = pktBuild(pkt, s.len, h);
      const TxResult r = sendPacket(pkt, len);
      logTx(p.run, k, PKT_PING, i, len, r);
      listenAgain();
      // the answer has the same length, so it should be complete one airtime after ours ended
      const uint64_t deadline = r.tDoneUs + s.toaUs + PING_EXTRA_US - 50000;
      bool got = false;
      while (!got) {
        const int w = waitPacket(deadline, &rx);
        if (w <= 0) break;
        PktHeader a;
        const bool parsed = pktParse(rx.data, rx.len, &a);
        logRx(p.run, k, rx, parsed, a);
        if (rx.crcOk && parsed && a.type == PKT_PONG && a.run == p.run && a.cfg == k && a.seq == i) {
          got = true;
          answered++;
          halLog("PING,%llu,%u,%u,%u,%u,%lu,%u,%u,%lu,%lu,%.1f,%.2f,%d,%.2f,1",
                 (unsigned long long)r.tStartUs, p.run, k, i, s.phy.sf, (unsigned long)s.phy.bwHz, s.phy.cr, s.len,
                 (unsigned long)s.toaUs, (unsigned long)(rx.tUs - r.tStartUs), rx.rssi, rx.snr, a.b, a.c / 4.0);
        }
      }
      if (!got && !g_abort) {
        halLog("PING,%llu,%u,%u,%u,%u,%lu,%u,%u,%lu,0,0,0,0,0,0",
               (unsigned long long)r.tStartUs, p.run, k, i, s.phy.sf, (unsigned long)s.phy.bwHz, s.phy.cr, s.len,
               (unsigned long)s.toaUs);
      }
    }
    logSlot(p.run, k, "ping", s, p.n, answered, 0);
    if (g_abort) sendStop(p.run);
  }
}

static void pingAnswer(const Plan& p, uint16_t count, uint64_t t0) {
  uint8_t pkt[255];
  RxPacket rx;
  for (uint16_t k = 0; k < count && !g_abort; k++) {
    const Slot& s = g_slots[k];
    if (!setRadio(s.phy, true)) continue;
    uint16_t ok = 0, bad = 0;
    for (;;) {
      const int r = waitPacket(t0 + s.offsetUs + s.durUs, &rx);
      if (r <= 0) break;
      PktHeader h;
      const bool parsed = pktParse(rx.data, rx.len, &h);
      logRx(p.run, k, rx, parsed, h);
      if (isStopPacket(rx, parsed, h, p.run)) break;
      if (!rx.crcOk) { bad++; continue; }
      if (!parsed || h.type != PKT_PING || h.run != p.run || h.cfg != k) continue;
      ok++;
      PktHeader a = {PKT_PONG, halNodeId(), p.run, k, h.seq, g_cur.pwrDbm, pktClampI8(rx.rssi), pktClampI8(rx.snr * 4)};
      const size_t len = pktBuild(pkt, rx.len, a);             // answer with the same length
      const TxResult t = sendPacket(pkt, len);
      logTx(p.run, k, PKT_PONG, h.seq, len, t);
      listenAgain();
    }
    logSlot(p.run, k, "pong", s, p.n, ok, bad);
  }
}

// =====================================================================================================
// ADR: the self-adapting link. The "node" sends an uplink, the "gateway" measures its SNR and
// answers with the spreading factor to use next. If the two lose each other, both fall back
// to SF12 on their own and meet there.
// Columns: ADR,t_us,run,role,seq,sf,event,rssi_dbm,snr_db,peer_rssi_dbm,peer_snr_db,next_sf
// =====================================================================================================
static uint64_t adrPeriodUs(const Plan& p, uint8_t sf, uint32_t bwHz, uint8_t cr) {
  const uint64_t paced = (uint64_t)loraToaUs(sf, bwHz, cr, p.len[0]) * 1000 / p.dcPermille;
  const uint64_t least = (uint64_t)ADR_MIN_PERIOD_MS * 1000;
  return paced > least ? paced : least;
}

// Fastest spreading factor that still has the wanted margin at this SNR.
static uint8_t adrChoose(float snrDb, uint8_t current) {
  for (uint8_t sf = 7; sf <= 12; sf++) {
    float need = loraSnrLimitX10(sf) / 10.0f + ADR_MARGIN_DB;
    if (sf < current) need += ADR_HYST_DB;                 // be a little reluctant to speed up
    if (snrDb >= need) return sf;
  }
  return 12;
}

static void adrNode(const Plan& p, uint64_t t0) {
  PhyCfg c = g_slots[0].phy;                               // frequency, bandwidth, coding rate, power of the test
  const uint64_t tEnd = t0 + (uint64_t)p.n * 1000000ULL;
  uint8_t pkt[255];
  RxPacket rx;
  char ui1[24], ui2[24], ui3[24];
  uint8_t sf = 12, misses = 0;
  uint16_t seq = 0;
  uint64_t tSend = t0 + 500000;
  while (!g_abort && tSend + ADR_QUIET_END_US < tEnd) {
    c.sf = sf;
    if (!setRadio(c, false) || !waitUntil(tSend)) break;
    PktHeader h = {PKT_ADR_DATA, halNodeId(), p.run, 0, seq, g_cur.pwrDbm, (int8_t)sf, 0};
    const size_t len = pktBuild(pkt, p.len[0], h);
    const TxResult r = sendPacket(pkt, len);
    logTx(p.run, 0, PKT_ADR_DATA, seq, len, r);
    listenAgain();
    const uint64_t deadline = r.tDoneUs + loraToaUs(sf, c.bwHz, c.cr, PKT_MIN_LEN) + 400000;
    bool acked = false;
    uint8_t next = sf;
    while (!acked) {
      const int w = waitPacket(deadline, &rx);
      if (w <= 0) break;
      PktHeader a;
      if (rx.crcOk && pktParse(rx.data, rx.len, &a) && a.type == PKT_ADR_ACK && a.run == p.run && a.seq == seq) {
        acked = true;
        next = (uint8_t)a.a;
        if (next < 7 || next > 12) next = sf;
        halLog("ADR,%llu,%u,node,%u,%u,acked,%.1f,%.2f,%d,%.2f,%u", (unsigned long long)rx.tUs, p.run, seq, sf,
               rx.rssi, rx.snr, a.b, a.c / 4.0, next);
        snprintf(ui2, sizeof(ui2), "SNR %.1f dB", a.c / 4.0);
      }
    }
    if (g_abort) break;
    if (acked) {
      misses = 0;
    } else {
      misses++;
      if (misses >= 2) next = 12;                          // two uplinks in a row unanswered: go to the safest setting
      halLog("ADR,%llu,%u,node,%u,%u,no_answer,0,0,0,0,%u", (unsigned long long)halNowUs(), p.run, seq, sf, next);
      snprintf(ui2, sizeof(ui2), "no answer");
    }
    snprintf(ui1, sizeof(ui1), "SF%u  #%u", sf, seq);
    snprintf(ui3, sizeof(ui3), "next SF%u", next);
    halUi("adaptive link", ui1, ui2, ui3);
    tSend = r.tStartUs + adrPeriodUs(p, sf, c.bwHz, c.cr);  // pause set by the packet just sent
    sf = next;
    seq++;
  }
  waitUntil(tEnd);
}

static void adrGateway(const Plan& p, uint64_t t0) {
  PhyCfg c = g_slots[0].phy;
  const uint64_t tEnd = t0 + (uint64_t)p.n * 1000000ULL;
  uint8_t pkt[255];
  RxPacket rx;
  char ui1[24], ui2[24], ui3[24];
  float history[ADR_HISTORY];
  uint8_t have = 0;
  uint8_t sf = 12;
  c.sf = sf;
  if (!setRadio(c, true)) return;
  uint64_t lastHeard = t0;
  uint8_t  lastSf = 12;                                     // spreading factor of the last uplink heard
  while (!g_abort) {
    // The node's next uplink starts one pause after its last one, and that pause was set by the
    // spreading factor it used then. If that uplink and the one after it both stay away, the node
    // has given up on this setting and is about to try SF12. Be there before it does.
    const uint64_t nextDue = lastHeard - loraToaUs(lastSf, c.bwHz, c.cr, p.len[0]) + adrPeriodUs(p, lastSf, c.bwHz, c.cr);
    uint64_t giveUp = nextDue + adrPeriodUs(p, sf, c.bwHz, c.cr) + loraToaUs(sf, c.bwHz, c.cr, p.len[0]) + 400000;
    // The node sends nothing in the last ADR_QUIET_END_US of the session, so silence there is not a lost link.
    const bool nodeDone = nextDue + ADR_QUIET_END_US + 300000 >= tEnd;
    if (sf == 12 || nodeDone || giveUp > tEnd) giveUp = tEnd;
    const int w = waitPacket(giveUp, &rx);
    if (w < 0) break;
    if (w == 0) {
      if (halNowUs() >= tEnd) break;
      halLog("ADR,%llu,%u,gw,0,%u,fallback,0,0,0,0,12", (unsigned long long)halNowUs(), p.run, sf);
      sf = 12;  have = 0;  c.sf = sf;
      setRadio(c, true);
      halUi("adaptive link", "lost: SF12", "", "");
      continue;
    }
    PktHeader h;
    if (!rx.crcOk || !pktParse(rx.data, rx.len, &h) || h.type != PKT_ADR_DATA || h.run != p.run) continue;
    lastHeard = rx.tUs;
    lastSf = sf;
    // decide from the weakest of the last few measurements
    if (have < ADR_HISTORY) history[have++] = rx.snr;
    else { for (uint8_t i = 1; i < ADR_HISTORY; i++) history[i - 1] = history[i]; history[ADR_HISTORY - 1] = rx.snr; }
    float weakest = history[0];
    for (uint8_t i = 1; i < have; i++) if (history[i] < weakest) weakest = history[i];
    const uint8_t next = adrChoose(weakest, sf);
    PktHeader a = {PKT_ADR_ACK, halNodeId(), p.run, 0, h.seq, (int8_t)next, pktClampI8(rx.rssi), pktClampI8(rx.snr * 4)};
    const size_t len = pktBuild(pkt, PKT_MIN_LEN, a);
    const TxResult t = sendPacket(pkt, len);
    logTx(p.run, 0, PKT_ADR_ACK, h.seq, len, t);
    halLog("ADR,%llu,%u,gw,%u,%u,uplink,%.1f,%.2f,0,0,%u", (unsigned long long)rx.tUs, p.run, h.seq, sf, rx.rssi, rx.snr, next);
    halBeep(rx.snr);
    snprintf(ui1, sizeof(ui1), "SF%u  #%u", sf, h.seq);
    snprintf(ui2, sizeof(ui2), "SNR %.1f dB", rx.snr);
    snprintf(ui3, sizeof(ui3), "next SF%u", next);
    halUi("adaptive link", ui1, ui2, ui3);
    sf = next;
    c.sf = sf;
    setRadio(c, true);
  }
}

// =====================================================================================================
// SHADOW: collision experiment. This board heard the START of somebody else's sweep and now
// transmits on top of every "every"-th test packet. The packets it leaves alone are the
// clean reference inside the same slot.
// =====================================================================================================
static void shadowTransmit(const Plan& p, uint16_t count, uint64_t t0) {
  uint8_t pkt[255];
  for (uint16_t k = 0; k < count && !g_abort; k++) {
    const Slot& s = g_slots[k];
    PhyCfg c = s.phy;
    if (g_shadow.sf) c.sf = g_shadow.sf;                    // 0 = same spreading factor as the test
    c.pwrDbm = g_shadow.pwr;
    if (!setRadio(c, false)) continue;
    // this board has its own duty cycle to respect: it may have to skip more packets
    const uint32_t myToa = loraToaUs(c.sf, c.bwHz, c.cr, s.len);
    const uint64_t myPeriod = (uint64_t)myToa * 1000 / p.dcPermille;
    uint16_t every = g_shadow.every;
    while ((uint64_t)every * s.periodUs < myPeriod) every++;
    uint16_t sent = 0;
    for (uint16_t i = every - 1; i < p.n; i += every) {
      const int64_t tSend = (int64_t)(t0 + s.offsetUs + GUARD_PRE_US + (uint64_t)i * s.periodUs) + (int64_t)g_shadow.offMs * 1000;
      if (!waitUntil((uint64_t)tSend)) break;
      PktHeader h = {PKT_SHADOW, halNodeId(), p.run, k, i, g_cur.pwrDbm, 0, 0};
      const size_t len = pktBuild(pkt, s.len, h);
      const TxResult r = sendPacket(pkt, len);
      logTx(p.run, k, PKT_SHADOW, i, len, r);
      if (r.ok) sent++;
    }
    halLog("SHADOW,%u,%u,sf=%u,pwr=%d,every=%u,off_ms=%ld,sent=%u", p.run, k, c.sf, g_cur.pwrDbm, every, (long)g_shadow.offMs, sent);
  }
}

// =====================================================================================================
// Starting and joining a test
// =====================================================================================================
static void runTest(const Plan& p, uint16_t count, uint64_t t0, bool iTransmit, bool asShadow) {
  const char* role = asShadow ? "shadow" : (iTransmit ? "transmit" : "receive");
  halLog("RUN,begin,%u,%s,%s,slots=%u,n=%u,duration_s=%.1f", p.run, modeName(p.mode), role, count, p.n,
         planDurationUs(p, g_slots, count) / 1e6);
  halUi(modeName(p.mode), role, "", "");
  g_abort = false;
  if (asShadow)                  shadowTransmit(p, count, t0);
  else if (p.mode == MODE_SWEEP) { if (iTransmit) sweepTransmit(p, count, t0); else sweepReceive(p, count, t0); }
  else if (p.mode == MODE_PING)  { if (iTransmit) pingTransmit(p, count, t0);  else pingAnswer(p, count, t0); }
  else                           { if (iTransmit) adrNode(p, t0);              else adrGateway(p, t0); }
  // The transmitter is done before the receiver's last slot ends. Wait for the planned end,
  // so both boards are back on the rendezvous settings before the next command.
  if (!g_abort) waitUntil(t0 + planDurationUs(p, g_slots, count) + 150000);
  halLog("RUN,%s,%u", g_abort ? "stopped" : "end", p.run);
  g_abort = false;
  setRadio(g_rdv, true);
  halUi("idle", "listening", "", "");
}

static void sendAck(uint16_t run, uint8_t to, const RxPacket& heard) {
  if (halNowUs() < txAllowedAtUs()) return;                // duty cycle: stay silent, the START comes twice anyway
  uint8_t pkt[PKT_MIN_LEN];
  PktHeader a = {PKT_ACK, halNodeId(), run, to, 0, g_cur.pwrDbm, pktClampI8(heard.rssi), pktClampI8(heard.snr * 4)};
  pktBuild(pkt, PKT_MIN_LEN, a);
  sendPacket(pkt, PKT_MIN_LEN);
  listenAgain();
}

// Called by the starter: sends the START (twice if nobody answers the first) and runs the test.
static void startTest(Plan& p) {
  const uint16_t count = planBuild(p, g_slots, MAX_CFG);
  if (count == 0) { halLog("ERR,too many settings in one test (limit %d): split it", MAX_CFG); return; }
  const uint64_t duration = planDurationUs(p, g_slots, count);
  if (duration > (uint64_t)MAX_RUN_S * 1000000ULL) {
    halLog("ERR,this test would take %.1f h (limit %d h): use fewer settings or fewer packets", duration / 3.6e9, MAX_RUN_S / 3600);
    return;
  }
  p.run = ++g_run;
  if (!setRadio(g_rdv, true)) return;

  const int rb = bandIndex(g_rdv.freqHz, g_rdv.bwHz);
  const uint32_t toaStart = loraToaUs(g_rdv.sf, g_rdv.bwHz, g_rdv.cr, START_LEN);
  const uint32_t toaAck   = loraToaUs(g_rdv.sf, g_rdv.bwHz, g_rdv.cr, PKT_MIN_LEN);
  const uint64_t pace     = (uint64_t)toaStart * 1000 / BANDS[rb].dcPermille;   // earliest second START
  const uint64_t ackWin   = toaAck + 700000;
  // Time from the end of the first START to T0. The packet carries it in steps of 10 ms, so use a whole
  // number of steps: both ends must count exactly the same time.
  const uint64_t toT0     = ((pace + toaStart + ackWin + 800000) / 10000 + 1) * 10000;

  uint64_t okAt = txAllowedAtUs();
  if (okAt > halNowUs()) {
    halLog("# waiting %.1f s for the duty cycle before the START", (okAt - halNowUs()) / 1e6);
    if (!waitUntil(okAt)) { g_abort = false; return; }
  }
  halLog("RUN,start,%u,%s,to=%u,rev=%d,slots=%u,duration_s=%.1f,begins_in_s=%.1f", p.run, modeName(p.mode), p.dst,
         p.rev ? 1 : 0, count, duration / 1e6, (toaStart + toT0) / 1e6);
  halUi("starting", modeName(p.mode), "", "");

  uint8_t pkt[START_LEN];
  startEncode(p, count, (uint32_t)toT0, halNodeId(), pkt);
  const uint64_t tCall = halNowUs();
  const TxResult r1 = sendPacket(pkt, START_LEN);
  const uint64_t t0 = r1.tDoneUs + toT0;
  // How long the radio needs to get a packet on the air (measured on this START, used for the second one).
  int64_t lag = (int64_t)r1.tDoneUs - (int64_t)(tCall + toaStart);
  if (lag < 0) lag = 0;
  if (lag > 20000) lag = 20000;
  listenAgain();

  // wait for the ACK; send the START a second time if none came
  bool acked = false;
  RxPacket rx;
  PktHeader a;
  for (int attempt = 1; attempt <= 2 && !acked && !g_abort; attempt++) {
    uint64_t deadline = (attempt == 1 ? r1.tDoneUs : halNowUs()) + ackWin;
    if (deadline > t0 - 200000) deadline = t0 - 200000;
    for (;;) {
      const int w = waitPacket(deadline, &rx);
      if (w <= 0) break;
      if (rx.crcOk && pktParse(rx.data, rx.len, &a) && a.type == PKT_ACK && a.run == p.run && a.cfg == halNodeId()) {
        acked = true;
        halLog("RUN,ack,%u,from=%u,rssi_dbm=%.1f,snr_db=%.2f,peer_rssi_dbm=%d,peer_snr_db=%.2f", p.run, a.src, rx.rssi, rx.snr, a.b, a.c / 4.0);
        break;
      }
    }
    if (acked || g_abort || attempt == 2) break;
    if (!waitUntil(r1.tStartUs + pace)) break;             // duty cycle pause before the second START
    // Time left at the end of the second START, again as a whole number of 10 ms steps:
    // round it down and begin the packet that little bit later.
    int64_t left = (int64_t)t0 - (int64_t)(halNowUs() + 5000 + lag + toaStart);
    if (left < 1000000) break;
    left -= left % 10000;
    if (!waitUntil((uint64_t)((int64_t)t0 - left - (int64_t)toaStart - lag))) break;
    startEncode(p, count, (uint32_t)left, halNodeId(), pkt);
    sendPacket(pkt, START_LEN);
    listenAgain();
  }
  if (g_abort) { stopBeforeT0(p.run, t0); halLog("RUN,stopped,%u", p.run); g_abort = false; setRadio(g_rdv, true); return; }
  if (!acked) halLog("# no ACK heard (normal with to=0). The test runs anyway; type stop if the other board is not there.");
  if (!waitUntil(t0 - 100000)) { stopBeforeT0(p.run, t0); halLog("RUN,stopped,%u", p.run); g_abort = false; setRadio(g_rdv, true); return; }
  runTest(p, count, t0, !p.rev, false);
}

// Called when an idle board hears a START.
static void joinTest(const RxPacket& first) {
  Plan p;
  uint16_t count;
  uint32_t toT0;
  uint8_t src;
  if (!startDecode(first.data, first.len, &p, &count, &toT0, &src)) return;
  const bool forMe = (p.dst == halNodeId());
  const bool forAll = (p.dst == 0);
  const bool asShadow = g_shadow.on && p.mode == MODE_SWEEP;
  if (!forMe && !forAll && !asShadow) {
    halLog("# heard a START from node %u for node %u: not for me", src, p.dst);
    return;
  }
  if (planBuild(p, g_slots, MAX_CFG) != count) {
    halLog("ERR,the START from node %u does not match my timetable (different firmware version?)", src);
    return;
  }
  uint64_t t0 = first.tUs + toT0;
  halLog("RUN,join,%u,%s,from=%u,rssi_dbm=%.1f,snr_db=%.2f,begins_in_s=%.1f", p.run, modeName(p.mode), src, first.rssi, first.snr, toT0 / 1e6);
  if (forMe && !asShadow) sendAck(p.run, src, first);
  // The START may come a second time. Stay on the rendezvous settings until shortly before T0.
  RxPacket rx;
  g_abort = false;
  for (;;) {
    const int w = waitPacket(t0 - 400000, &rx);
    if (w < 0) { halLog("RUN,stopped,%u", p.run); g_abort = false; return; }
    if (w == 0) break;
    Plan again;
    uint16_t c2;
    uint32_t left;
    uint8_t s2;
    if (rx.crcOk && startDecode(rx.data, rx.len, &again, &c2, &left, &s2) && again.run == p.run && s2 == src) {
      t0 = rx.tUs + left;
      if (forMe && !asShadow) sendAck(p.run, src, rx);
    }
    PktHeader h;
    if (isStopPacket(rx, pktParse(rx.data, rx.len, &h), h, p.run)) {   // called off before it began
      halLog("RUN,stopped,%u", p.run);
      g_abort = false;
      return;
    }
  }
  runTest(p, count, t0, p.rev, asShadow);
}

// =====================================================================================================
// HELLO: "who is listening?" on the rendezvous settings. The quickest link check.
// Columns: HELLO,from,rtt_ms,rssi_dbm,snr_db,peer_rssi_dbm,peer_snr_db
// =====================================================================================================
static void cmdHello() {
  if (!setRadio(g_rdv, true)) return;
  const uint64_t okAt = txAllowedAtUs();
  if (okAt > halNowUs()) {
    halLog("# waiting %.1f s for the duty cycle", (okAt - halNowUs()) / 1e6);
    if (!waitUntil(okAt)) { g_abort = false; return; }
  }
  uint8_t pkt[PKT_MIN_LEN];
  PktHeader h = {PKT_PING, halNodeId(), 0, CFG_HELLO, ++g_helloSeq, g_cur.pwrDbm, 0, 0};
  pktBuild(pkt, PKT_MIN_LEN, h);
  const TxResult r = sendPacket(pkt, PKT_MIN_LEN);
  listenAgain();
  const uint32_t toa = loraToaUs(g_rdv.sf, g_rdv.bwHz, g_rdv.cr, PKT_MIN_LEN);
  const uint64_t deadline = r.tDoneUs + 5ULL * (toa + 200000) + 500000;   // up to five boards answer one after another
  halLog("# hello sent, listening %.1f s for answers", (deadline - halNowUs()) / 1e6);
  RxPacket rx;
  int answers = 0;
  for (;;) {
    const int w = waitPacket(deadline, &rx);
    if (w <= 0) break;
    PktHeader a;
    if (rx.crcOk && pktParse(rx.data, rx.len, &a) && a.type == PKT_PONG && a.cfg == CFG_HELLO && a.seq == g_helloSeq) {
      answers++;
      halLog("HELLO,%u,%.1f,%.1f,%.2f,%d,%.2f", a.src, (rx.tUs - r.tStartUs) / 1000.0, rx.rssi, rx.snr, a.b, a.c / 4.0);
    }
  }
  if (answers == 0) halLog("HELLO,none");
  g_abort = false;
  listenAgain();
}

static void answerHello(const RxPacket& rx, const PktHeader& h) {
  halLog("# hello from node %u: rssi %.1f dBm, snr %.2f dB", h.src, rx.rssi, rx.snr);
  // boards answer one after another, in the order of their node numbers, so the answers do not collide
  const uint32_t toa = loraToaUs(g_rdv.sf, g_rdv.bwHz, g_rdv.cr, PKT_MIN_LEN);
  const uint64_t myTurn = rx.tUs + (uint64_t)((halNodeId() + 4) % 5) * (toa + 200000) + 20000;
  if (!waitUntil(myTurn)) { g_abort = false; listenAgain(); return; }
  if (halNowUs() < txAllowedAtUs()) { listenAgain(); return; }   // duty cycle
  uint8_t pkt[PKT_MIN_LEN];
  PktHeader a = {PKT_PONG, halNodeId(), 0, CFG_HELLO, h.seq, g_cur.pwrDbm, pktClampI8(rx.rssi), pktClampI8(rx.snr * 4)};
  pktBuild(pkt, PKT_MIN_LEN, a);
  sendPacket(pkt, PKT_MIN_LEN);
  listenAgain();
}

// =====================================================================================================
// LISTEN: receive whatever LoRa is on the air with the given settings, also packets that are not ours
// (for example from the Waveshare USB pens). Receive only: this command never transmits.
//   HEAR   one line per packet heard
//   SENSE  the radio noticed the start of a packet, but no packet followed
//   LISTEN start, one line per step, end
// =====================================================================================================
struct ListenStat { uint16_t packets, crcFail, preambleOnly, headerErr; };

// Letters, digits and a few harmless signs are shown as they are; every other byte (also the comma,
// which would break the CSV file) is shown as a dot.
static bool hearPlain(uint8_t b) {
  if ((b >= '0' && b <= '9') || (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z')) return true;
  return b != 0 && strchr(" $*#@_:;=+-/!?()", (char)b) != NULL;
}

// Columns: HEAR,t_us,freq_hz,sf,bw_hz,sync,iq,len,rssi_dbm,snr_db,ferr_hz,crc_ok,hex,text
static void logHear(const RawCfg& c, const RxPacket& p) {
  static const char digits[] = "0123456789ABCDEF";
  char hex[2 * HEAR_MAX_BYTES + 1], text[HEAR_MAX_BYTES + 1];
  const size_t shown = p.len > HEAR_MAX_BYTES ? HEAR_MAX_BYTES : p.len;
  for (size_t i = 0; i < shown; i++) {
    hex[2 * i]     = digits[p.data[i] >> 4];
    hex[2 * i + 1] = digits[p.data[i] & 15];
    text[i]        = hearPlain(p.data[i]) ? (char)p.data[i] : '.';
  }
  hex[2 * shown] = 0;
  text[shown] = 0;
  halLog("HEAR,%llu,%lu,%u,%lu,0x%02X,%d,%u,%.1f,%.2f,%ld,%d,%s,%s", (unsigned long long)p.tUs, (unsigned long)c.freqHz, c.sf,
         (unsigned long)c.bwHz, c.sync, c.invertIq ? 1 : 0, p.len, p.rssi, p.snr, (long)p.ferrHz, p.crcOk ? 1 : 0, hex, text);
}

// Columns: SENSE,t_us,freq_hz,sf,bw_hz,sync,iq,event
static void logSense(const RawCfg& c, const char* event) {
  halLog("SENSE,%llu,%lu,%u,%lu,0x%02X,%d,%s", (unsigned long long)halNowUs(), (unsigned long)c.freqHz, c.sf,
         (unsigned long)c.bwHz, c.sync, c.invertIq ? 1 : 0, event);
}

// Listens with one setting until the clock reaches tEnd.
// Returns 1 = time reached, 0 = the user typed "stop", -1 = the radio refused the settings.
static int listenFor(const RawCfg& c, uint64_t tEnd, ListenStat* st) {
  if (!halRawBegin(c)) return -1;
  // After the radio reports a preamble, a readable header follows within about 16 symbols.
  // If none came after 40 symbols, the preamble belonged to something this setting cannot read.
  uint64_t headerDue = 40ULL * loraSymbolUs(c.sf, c.bwHz);
  if (headerDue < 60000) headerDue = 60000;
  uint64_t preambleAt = 0;
  RxPacket rx;
  char line[100], ui2[24], ui3[24];
  for (;;) {
    const uint64_t now = halNowUs();
    if (now >= tEnd) return 1;
    const HalEvent ev = halWait(now + 10000 < tEnd ? now + 10000 : tEnd, &rx, line, sizeof(line));
    if (ev == EV_LINE) {
      if (isStop(line)) return 0;
      halLog("# listening: only 'stop' is accepted now");
      continue;
    }
    if (ev == EV_PACKET) {
      logHear(c, rx);
      if (rx.crcOk) st->packets++; else st->crcFail++;
      halBeep(rx.snr);
      halRawSense();                                       // these flags belong to the packet just logged
      preambleAt = 0;
      snprintf(ui2, sizeof(ui2), "%.0f dBm %.1f dB", rx.rssi, rx.snr);
      snprintf(ui3, sizeof(ui3), "heard %u", st->packets + st->crcFail);
      halUi("listen", "packet", ui2, ui3);
      continue;
    }
    const uint8_t s = halRawSense();
    if (s & SENSE_HEADER_ERR) {
      st->headerErr++;
      logSense(c, "header_error");
      preambleAt = 0;
    } else if (s & SENSE_HEADER_OK) {
      preambleAt = 0;                                      // a packet is coming in; halWait() will hand it over
    } else if ((s & SENSE_PREAMBLE) && !preambleAt) {
      preambleAt = halNowUs();
    }
    if (preambleAt && halNowUs() - preambleAt > headerDue) {
      st->preambleOnly++;
      logSense(c, "preamble_only");
      preambleAt = 0;
    }
  }
}

// Order in which "scan=all" tries the 256 sync words: the two common ones first.
static uint8_t listenScanSync(uint16_t step) {
  if (step == 0) return 0x12;
  if (step == 1) return 0x34;
  uint16_t v = (uint16_t)(step - 2);
  if (v >= 0x12) v++;
  if (v >= 0x34) v++;
  return (uint8_t)v;
}

static void cmdListen(const char* args) {
  RawCfg base = {RDV_FREQ_HZ, 125000, 7, LORA_SYNC, false};
  long timeS = 60, dwellS = 25;
  int scan = 0;                                            // 0 = one setting, 1 = the four usual ones, 2 = every sync word
  char buf[120];
  strncpy(buf, args ? args : "", sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = 0;
  for (char* tok = strtok(buf, " \t"); tok; tok = strtok(NULL, " \t")) {
    if (!strncmp(tok, "freq=", 5)) {
      const double f = atof(tok + 5);
      base.freqHz = (uint32_t)(f < 100000.0 ? f * 1e6 + 0.5 : f + 0.5);   // MHz or Hz
    }
    else if (!strncmp(tok, "sf=", 3))    base.sf = (uint8_t)atoi(tok + 3);
    else if (!strncmp(tok, "bw=", 3))    base.bwHz = (uint32_t)atol(tok + 3) * 1000UL;
    else if (!strncmp(tok, "sync=", 5))  base.sync = (uint8_t)strtoul(tok + 5, NULL, 16);
    else if (!strncmp(tok, "iq=", 3))    base.invertIq = atoi(tok + 3) != 0;
    else if (!strncmp(tok, "time=", 5))  timeS = atol(tok + 5);
    else if (!strncmp(tok, "dwell=", 6)) dwellS = atol(tok + 6);
    else if (!strncmp(tok, "scan=", 5))  scan = !strcmp(tok + 5, "all") ? 2 : (atoi(tok + 5) != 0 ? 1 : 0);
    else { halLog("ERR,listen: unknown '%s' (use freq= sf= bw= sync= iq= time= scan= dwell=)", tok); return; }
  }
  if (base.sf < 7 || base.sf > 12) { halLog("ERR,listen: sf must be one value from 7 to 12"); return; }
  if (base.bwHz != 125000 && base.bwHz != 250000 && base.bwHz != 500000) { halLog("ERR,listen: bw must be 125, 250 or 500 (kHz)"); return; }
  if (base.freqHz < LISTEN_MIN_HZ + base.bwHz / 2 || base.freqHz > LISTEN_MAX_HZ - base.bwHz / 2) {
    halLog("ERR,listen: the channel must lie inside %.0f to %.0f MHz", LISTEN_MIN_HZ / 1e6, LISTEN_MAX_HZ / 1e6);
    return;
  }
  if (timeS < 1 || timeS > LISTEN_MAX_S || dwellS < 2 || dwellS > LISTEN_MAX_S) { halLog("ERR,listen: time and dwell are seconds, at most %d", LISTEN_MAX_S); return; }

  const uint16_t steps = scan == 0 ? 1 : (scan == 1 ? 4 : 256);
  const long stepS = scan == 0 ? timeS : dwellS;
  halLog("LISTEN,start,freq_hz=%lu,sf=%u,bw_hz=%lu,steps=%u,step_s=%ld,total_s=%ld", (unsigned long)base.freqHz, base.sf,
         (unsigned long)base.bwHz, steps, stepS, stepS * steps);
  halLog("# receive only: nothing is transmitted. Until this ends the board hears no START and no hello. 'stop' ends it.");

  ListenStat total = {0, 0, 0, 0};
  int foundSync = -1, foundIq = 0, result = 1;
  char ui1[24], ui2[24];
  for (uint16_t k = 0; k < steps && result == 1; k++) {
    RawCfg c = base;
    if (scan == 1) { c.sync = (k & 1) ? 0x34 : 0x12; c.invertIq = (k >= 2); }
    if (scan == 2) c.sync = listenScanSync(k);
    snprintf(ui1, sizeof(ui1), "%.3f SF%u", c.freqHz / 1e6, c.sf);
    snprintf(ui2, sizeof(ui2), "sync %02X iq%d", c.sync, c.invertIq ? 1 : 0);
    halUi("listen", ui1, ui2, "");
    ListenStat st = {0, 0, 0, 0};
    result = listenFor(c, halNowUs() + (uint64_t)stepS * 1000000ULL, &st);
    if (result < 0) { halLog("ERR,the radio refused freq=%lu sf=%u bw=%lu", (unsigned long)c.freqHz, c.sf, (unsigned long)c.bwHz); break; }
    halLog("LISTEN,step,%u,sync=0x%02X,iq=%d,packets=%u,crc_fail=%u,preamble_only=%u,header_error=%u", k + 1, c.sync, c.invertIq ? 1 : 0,
           st.packets, st.crcFail, st.preambleOnly, st.headerErr);
    total.packets += st.packets;  total.crcFail += st.crcFail;  total.preambleOnly += st.preambleOnly;  total.headerErr += st.headerErr;
    if (st.packets && foundSync < 0) { foundSync = c.sync; foundIq = c.invertIq ? 1 : 0; }
    if (scan == 2 && st.packets) break;                    // found it: no need to try the other sync words
  }
  halRawEnd();
  if (result == 0) halLog("LISTEN,stopped");
  if (foundSync >= 0) {
    halLog("LISTEN,end,packets=%u,crc_fail=%u,preamble_only=%u,header_error=%u,found_sync=0x%02X,found_iq=%d", total.packets, total.crcFail,
           total.preambleOnly, total.headerErr, foundSync, foundIq);
  } else {
    halLog("LISTEN,end,packets=%u,crc_fail=%u,preamble_only=%u,header_error=%u,found_sync=none,found_iq=none", total.packets, total.crcFail,
           total.preambleOnly, total.headerErr);
    if (total.crcFail)           halLog("# packets arrived, but all with a wrong checksum: weak signal, or a format with another checksum");
    else if (total.headerErr)    halLog("# the sync word matched but no header was readable: weak signal, or a header this radio does not know");
    else if (total.preambleOnly) halLog("# no packet, but %u preambles: LoRa with this SF and bandwidth is on the air here with another sync word (try scan=1 or scan=all), or it was noise", total.preambleOnly);
    else                         halLog("# nothing at all: other frequency, SF or bandwidth, mirrored chirps (iq=1), or nothing was sent");
  }
  setRadio(g_rdv, true);
  halUi("idle", "listening", "", "");
}

// =====================================================================================================
// Commands typed on the USB console
// =====================================================================================================
static void printHelp() {
  halLog("# Commands (type on ONE board; the other follows by radio):");
  halLog("#   hello                      who is listening? quickest link check");
  halLog("#   run  <settings>            sweep: numbered packets on every setting");
  halLog("#   ping <settings> to=<node>  like run, but every packet is answered (round-trip time)");
  halLog("#   adr  to=<node> time=300    self-adapting link for 300 s");
  halLog("#   plan <settings>            show the timetable of a run without sending anything");
  halLog("#   shadow pwr=8 every=2 [sf=7] [off=100]  make this board an interferer for every sweep it hears; 'shadow off' ends it");
  halLog("#   listen freq=866.0 sf=7 [bw=125] [sync=12] [iq=0] [time=60] [scan=1|all] [dwell=25]");
  halLog("#                              receive LoRa packets of other devices (never transmits)");
  halLog("#   stop                       end the running test on this board");
  halLog("#   info | id <n> | pwr <dBm> | lna 0|1 | rdv <sf> | beep 0|1");
  halLog("# Settings: sf=7-12  bw=125,250  cr=5,8  pwr=14,10  len=20  n=40  freq=869.525  dc=10  to=2  rev=1");
  halLog("#   rev=1 makes the other board transmit and this one receive.");
}

static void printInfo() {
  char info[160];
  halInfo(info, sizeof(info));
  halLog("BOOT,fw=%s,id=%u,%s", FW_VERSION, halNodeId(), info);
  const int rb = bandIndex(g_rdv.freqHz, g_rdv.bwHz);
  halLog("# rendezvous: %.3f MHz, %lu kHz, SF%u, 4/%u, %d dBm (%s)", g_rdv.freqHz / 1e6, (unsigned long)(g_rdv.bwHz / 1000),
         g_rdv.sf, g_rdv.cr, clampPwr(g_rdv.pwrDbm), rb >= 0 ? BANDS[rb].name : "outside the sub-bands");
  if (g_shadow.on) halLog("# shadow armed: sf=%u (0 = same as the test), pwr=%d, every=%u, off_ms=%ld", g_shadow.sf, g_shadow.pwr, g_shadow.every, (long)g_shadow.offMs);
}

static void printPlan(const Plan& p) {
  const uint16_t count = planBuild(p, g_slots, MAX_CFG);
  if (count == 0) { halLog("ERR,too many settings in one test (limit %d)", MAX_CFG); return; }
  // Columns: PLAN,slot,sf,bw_hz,cr,pwr_dbm,len,toa_ms,period_ms,slot_s
  uint64_t air = 0;
  for (uint16_t k = 0; k < count; k++) {
    const Slot& s = g_slots[k];
    halLog("PLAN,%u,%u,%lu,%u,%d,%u,%.1f,%.1f,%.1f", k, s.phy.sf, (unsigned long)s.phy.bwHz, s.phy.cr, s.phy.pwrDbm, s.len,
           s.toaUs / 1e3, s.periodUs / 1e3, s.durUs / 1e6);
    air += (uint64_t)s.toaUs * p.n;
  }
  const uint64_t total = planDurationUs(p, g_slots, count);
  halLog("PLAN,total,slots=%u,packets=%lu,airtime_s=%.1f,duration_s=%.1f,duration_min=%.1f,pacing_percent=%.1f", count,
         (unsigned long)count * p.n, air / 1e6, total / 1e6, total / 6e7, p.dcPermille / 10.0);
  if (total > (uint64_t)MAX_RUN_S * 1000000ULL) halLog("# longer than the limit of %d h for one test: 'run' would refuse it", MAX_RUN_S / 3600);
}

static void handleCommand(char* line) {
  while (*line == ' ' || *line == '\t') line++;
  size_t n = strlen(line);
  while (n && (line[n - 1] == ' ' || line[n - 1] == '\r' || line[n - 1] == '\n' || line[n - 1] == '\t')) line[--n] = 0;
  if (!n) return;
  for (char* c = line; *c; c++) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c + 32);   // commands in lower case
  char* args = strchr(line, ' ');
  if (args) { *args = 0; args++; while (*args == ' ') args++; } else { args = line + n; }

  Plan p;
  char err[120];
  if (!strcmp(line, "help") || !strcmp(line, "?")) printHelp();
  else if (!strcmp(line, "info")) printInfo();
  else if (!strcmp(line, "hello")) cmdHello();
  else if (!strcmp(line, "stop")) halLog("# no test is running");
  else if (!strcmp(line, "id")) {
    const int v = atoi(args);
    if (v >= 1 && v <= 250) { halSetNodeId((uint8_t)v); halLog("# node number is now %u (remembered)", halNodeId()); }
    else halLog("ERR,id must be 1 to 250");
  }
  else if (!strcmp(line, "pwr")) {
    g_rdv.pwrDbm = clampPwr(atoi(args));
    setRadio(g_rdv, true);
    halLog("# power for hello, START and ACK: %d dBm (this board can do %d to %d)", g_rdv.pwrDbm, halPwrMin(), halPwrMax());
  }
  else if (!strcmp(line, "lna")) {
    const bool on = atoi(args) != 0;
    if (halSetLna(on)) { listenAgain(); halLog("# receive amplifier %s. RSSI readings shift when it is on; SNR is the number to compare.", on ? "on" : "off"); }
    else halLog("# this board has no switchable receive amplifier");
  }
  else if (!strcmp(line, "rdv")) {
    const int v = atoi(args);
    if (v >= 7 && v <= 12) {
      g_rdv.sf = (uint8_t)v;
      setRadio(g_rdv, true);
      halLog("# rendezvous is now SF%u until the next reset. Set the SAME value on every board.", g_rdv.sf);
    } else halLog("ERR,rdv takes a spreading factor 7 to 12");
  }
  else if (!strcmp(line, "beep")) { halSetBeep(atoi(args) != 0); halLog("# beep %s", atoi(args) ? "on" : "off"); }
  else if (!strcmp(line, "listen")) cmdListen(args);
  else if (!strcmp(line, "shadow")) {
    if (!strncmp(args, "off", 3)) { g_shadow.on = false; halLog("# shadow off"); return; }
    ShadowCfg s = {true, 0, DEF_PWR_DBM, 2, 0};
    char buf[100];
    strncpy(buf, args, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    for (char* tok = strtok(buf, " "); tok; tok = strtok(NULL, " ")) {
      if (!strncmp(tok, "sf=", 3))         s.sf = (uint8_t)atoi(tok + 3);
      else if (!strncmp(tok, "pwr=", 4))   s.pwr = (int8_t)atoi(tok + 4);
      else if (!strncmp(tok, "every=", 6)) s.every = (uint8_t)atoi(tok + 6);
      else if (!strncmp(tok, "off=", 4))   s.offMs = atol(tok + 4);
      else { halLog("ERR,shadow: unknown '%s' (use sf= pwr= every= off=)", tok); return; }
    }
    if ((s.sf != 0 && (s.sf < 7 || s.sf > 12)) || s.every < 1 || s.pwr > MAX_PWR_DBM) { halLog("ERR,shadow: sf 7 to 12 (or leave out for 'same'), every >= 1, pwr <= %d", MAX_PWR_DBM); return; }
    g_shadow = s;
    halLog("# shadow armed until 'shadow off': this board transmits on top of every %u. packet of each sweep it hears (sf=%u, 0 = same; pwr=%d dBm; off=%ld ms)",
           s.every, s.sf, clampPwr(s.pwr), (long)s.offMs);
  }
  else if (!strcmp(line, "plan") || !strcmp(line, "run") || !strcmp(line, "ping") || !strcmp(line, "adr")) {
    const uint8_t mode = !strcmp(line, "ping") ? MODE_PING : (!strcmp(line, "adr") ? MODE_ADR : MODE_SWEEP);
    if (!planParse(mode, args, &p, err, sizeof(err))) { halLog("ERR,%s", err); return; }
    if (!strcmp(line, "plan")) printPlan(p);
    else if (p.dst == halNodeId()) halLog("ERR,to=%u is this board's own number: give the number of the OTHER board", p.dst);
    else startTest(p);
  }
  else halLog("# unknown command '%s'. Type help.", line);
}

// =====================================================================================================
// Called from setup() and loop()
// =====================================================================================================
static void benchSetup() {
  for (int i = 0; i < N_BANDS; i++) g_nextTxUs[i] = 0;
  g_run = (uint16_t)(halRandom() & 0x7F00);                // so two power-ups do not reuse run numbers
  printInfo();
  if (setRadio(g_rdv, true)) halLog("# ready. Type help.");
  halUi("idle", "listening", "", "");
}

static void benchLoop() {
  RxPacket rx;
  char line[160];
  const HalEvent ev = halWait(halNowUs() + 500000, &rx, line, sizeof(line));
  if (ev == EV_LINE) {
    handleCommand(line);
    if (!g_listening) setRadio(g_rdv, true);
  } else if (ev == EV_PACKET) {
    PktHeader h;
    if (rx.crcOk && pktParse(rx.data, rx.len, &h)) {
      if (h.type == PKT_START) joinTest(rx);
      else if (h.type == PKT_PING && h.cfg == CFG_HELLO) answerHello(rx, h);
    }
    if (!g_listening) setRadio(g_rdv, true);
  }
}
