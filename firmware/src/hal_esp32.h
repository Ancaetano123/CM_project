// hal.h for the real boards: clock, USB console, radio, saved settings, screen and buzzer.
#pragma once
#include <Preferences.h>
#include <stdarg.h>
#include "board.h"
#include "hal.h"
#include "radio.h"
#include "ui.h"

static Preferences g_prefs;          // settings kept in flash: node number, receive amplifier
static uint8_t g_nodeId = 1;
static bool    g_beep = false;
static char    g_lineBuf[160];
static size_t  g_lineLen = 0;
static bool    g_raw = false;        // true while the "listen" command has the receiver

uint64_t halNowUs() { return (uint64_t)esp_timer_get_time(); }

void halLog(const char* fmt, ...) {
  char buf[320];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  CONSOLE.println(buf);
}

bool halRadioApply(const PhyCfg& c) { return radioApply(c); }

TxResult halRadioSend(const uint8_t* data, size_t len) {
  TxResult r = {false, 0, 0};
  femForTx();
  g_rxOn = false;
  g_dio1Flag = false;
  ledSet(true);
  const int16_t st = radio.startTransmit(data, len);   // returns when the transmission has started
  r.tStartUs = halNowUs();
  if (st == RADIOLIB_ERR_NONE) {
    const uint32_t limitMs = (uint32_t)(radio.getTimeOnAir(len) / 1000) + 1000;
    const uint32_t w0 = millis();
    while (!g_dio1Flag && (millis() - w0) < limitMs) delay(1);
    if (g_dio1Flag) {
      noInterrupts();
      r.tDoneUs = (uint64_t)g_dio1Us;                  // time taken inside the interrupt
      interrupts();
      r.ok = true;
    }
  }
  if (!r.ok) { r.tDoneUs = halNowUs(); g_radioErr = st; }
  radio.finishTransmit();
  g_dio1Flag = false;
  ledSet(false);
  return r;
}

// Starts the receiver. During "listen" the radio is also asked to note every preamble it detects,
// so a signal with another sync word leaves a trace. The interrupt line still only reports whole packets.
static int16_t rxStart() {
  if (!g_raw) return radio.startReceive();
  return radio.startReceive(RADIOLIB_SX126X_RX_TIMEOUT_INF,
                            RADIOLIB_IRQ_RX_DEFAULT_FLAGS | (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED),
                            RADIOLIB_IRQ_RX_DEFAULT_MASK, 0);
}

bool halRadioListen() {
  femForRx();
  g_dio1Flag = false;
  g_rxOn = (rxStart() == RADIOLIB_ERR_NONE);
  return g_rxOn;
}

// Collects typed characters; true when a whole line is there.
static bool consoleLine(char* out, size_t cap) {
  while (CONSOLE.available()) {
    const char ch = (char)CONSOLE.read();
    if (ch == '\r' || ch == '\n') {
      if (g_lineLen) {
        g_lineBuf[g_lineLen] = 0;
        strncpy(out, g_lineBuf, cap - 1);
        out[cap - 1] = 0;
        g_lineLen = 0;
        return true;
      }
    } else if (g_lineLen < sizeof(g_lineBuf) - 1) {
      g_lineBuf[g_lineLen++] = ch;
    }
  }
  return false;
}

HalEvent halWait(uint64_t untilUs, RxPacket* p, char* line, size_t lineCap) {
  for (;;) {
    if (g_rxOn && g_dio1Flag) {
      noInterrupts();
      p->tUs = (uint64_t)g_dio1Us;
      g_dio1Flag = false;
      interrupts();
      size_t len = radio.getPacketLength();
      if (len > sizeof(p->data)) len = sizeof(p->data);
      const int16_t st = radio.readData(p->data, len);  // the data is returned even when the checksum is wrong
      p->len = (uint8_t)len;
      p->crcOk = (st == RADIOLIB_ERR_NONE);
      p->rssi = radio.getRSSI();
      p->snr = radio.getSNR();
      p->ferrHz = radio.getFrequencyError();
      rxStart();                                        // keep listening
      if (st == RADIOLIB_ERR_NONE || st == RADIOLIB_ERR_CRC_MISMATCH) return EV_PACKET;
      continue;                                         // nothing usable (for example a damaged header)
    }
    if (consoleLine(line, lineCap)) return EV_LINE;
    if (halNowUs() >= untilUs) return EV_TIMEOUT;
    delay(1);
  }
}

bool halRawBegin(const RawCfg& c) {
  g_raw = false;
  if (!radioRawApply(c)) return false;
  g_raw = true;
  return halRadioListen();
}

// Reads the radio's event flags and clears the ones reported here. "Packet received" is left alone:
// that one belongs to halWait().
uint8_t halRawSense() {
  if (!g_raw || !g_rxOn) return 0;
  const uint32_t flags = radio.getIrqFlags();
  const uint32_t mine = flags & (RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID | RADIOLIB_SX126X_IRQ_HEADER_ERR);
  if (mine) radio.clearIrqFlags(mine);
  uint8_t out = 0;
  if (mine & RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED) out |= SENSE_PREAMBLE;
  if (mine & RADIOLIB_SX126X_IRQ_HEADER_VALID)      out |= SENSE_HEADER_OK;
  if (mine & RADIOLIB_SX126X_IRQ_HEADER_ERR)        out |= SENSE_HEADER_ERR;
  return out;
}

void halRawEnd() {
  if (!g_raw) return;
  g_raw = false;
  radioRawRestore();
}

uint8_t halNodeId() { return g_nodeId; }
void halSetNodeId(uint8_t id) { g_nodeId = id; g_prefs.putUChar("id", id); }
int8_t halPwrMin() { return radioPwrMin(); }
int8_t halPwrMax() { return radioPwrMax(); }

bool halSetLna(bool on) {
#if defined(BOARD_HELTEC_V4)
  if (g_fem != FEM_KCT8103L) return false;
  g_lna = on;
  g_prefs.putBool("lna", on);
  return true;
#else
  (void)on;
  return false;                                         // the Nesso's receive amplifier is always in the path
#endif
}

uint32_t halRandom() { return esp_random(); }

void halInfo(char* out, size_t cap) {
  snprintf(out, cap, "board=%s,radiolib=%d.%d.%d,radio=%s,code=%d,fem=%s,fem_detected=%s,tcxo_v=%.1f,lna=%d,pwr_min_dbm=%d,pwr_max_dbm=%d",
           BOARD_NAME, RADIOLIB_VERSION_MAJOR, RADIOLIB_VERSION_MINOR, RADIOLIB_VERSION_PATCH,
           g_radioErr == RADIOLIB_ERR_NONE ? "ok" : "FAIL", (int)g_radioErr, femName(g_fem), femName(g_femDetected),
           g_tcxoUsed, g_lna ? 1 : 0, (int)radioPwrMin(), (int)radioPwrMax());
}

void halUi(const char* l0, const char* l1, const char* l2, const char* l3) { uiShow(l0, l1, l2, l3, g_nodeId); }

void halSetBeep(bool on) { g_beep = on; }

void halBeep(float snrDb) {
#if defined(BOARD_NESSO_N1)
  if (!g_beep) return;
  // -20 dB sounds low, +10 dB sounds high
  float f = 600.0f + (snrDb + 20.0f) * 60.0f;
  if (f < 300.0f) f = 300.0f;
  if (f > 3000.0f) f = 3000.0f;
  tone(BEEP_PIN, (unsigned int)f, 40);
#else
  (void)snrDb;
#endif
}

// Reads the saved settings. A board that was never given a number gets one from its serial number.
static void halLoadSettings() {
  g_prefs.begin("lorabench", false);
#if defined(BOARD_NESSO_N1)
  const uint8_t fallback = 3;
#else
  const uint8_t fallback = (uint8_t)(10 + ((ESP.getEfuseMac() >> 40) & 0xFF) % 90);
#endif
  g_nodeId = g_prefs.getUChar("id", fallback);
  g_lna = g_prefs.getBool("lna", false);
}
