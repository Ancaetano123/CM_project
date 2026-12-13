// SX1262 radio through RadioLib 8, plus the front end of each board.
// The start-up sequence (pins, oscillator supply, front end control) is the one that already
// ran on these exact boards in the HushNet proof of concept.
#pragma once
#include <RadioLib.h>
#include "board.h"
#include "hal.h"
#include "lora_math.h"

#if RADIOLIB_VERSION_MAJOR < 8
  #error "This firmware needs RadioLib 8 (platformio.ini pins version 8.0.0)."
#endif

// ---- radio object and pins ---------------------------------------------------------------------------
#if defined(BOARD_HELTEC_V4)
  // SS 8, SCK 9, MOSI 10, MISO 11, reset 12, busy 13. The core calls the interrupt line "DIO0"
  // for historical reasons; on the SX1262 it is DIO1 (GPIO14).
  static SX1262 radio = new Module(SS, DIO0, RST_LoRa, BUSY_LoRa);
  static const float TCXO_TRY[] = {HELTEC_TCXO_V, 1.6f, 0.0f};   // voltages tried in this order, 0 = crystal
  #define RADIO_USE_LDO HELTEC_USE_LDO

  // Front end module (FEM) between the SX1262 and the antenna. Pin use follows the Meshtastic firmware.
  static const uint8_t PIN_FEM_POWER = 7;    // FEM supply, HIGH = on
  static const uint8_t PIN_FEM_CSD   = 2;    // FEM enable, HIGH = on (also used to detect the FEM type)
  static const uint8_t PIN_KCT_CTX   = 5;    // KCT8103L (V4.3): LOW = receive through its amplifier, HIGH = bypass and transmit
  static const uint8_t PIN_GC_CPS    = 46;   // GC1109 (V4.2): HIGH = power amplifier on, LOW = bypassed
#else
  // CS 23, DIO1 15, busy 19, SCK 20, MOSI 21, MISO 22. The reset line is on the I/O expander
  // (LORA_ENABLE), so RadioLib gets no reset pin.
  static SX1262 radio = new Module(LORA_CS, LORA_IRQ, RADIOLIB_NC, LORA_BUSY);
  static const float TCXO_TRY[] = {NESSO_TCXO_V, 1.6f, 0.0f};
  #define RADIO_USE_LDO NESSO_USE_LDO
#endif

enum FemType : uint8_t { FEM_NONE = 0, FEM_KCT8103L = 1, FEM_GC1109 = 2 };
static FemType g_fem = FEM_NONE;           // front end this firmware drives
static FemType g_femDetected = FEM_NONE;   // what the test at power-up saw (Heltec only)
static float   g_tcxoUsed = 0;
static int16_t g_radioErr = 0;             // last RadioLib error code
static bool    g_lna = false;              // Heltec V4.3: receive through the front end amplifier
static bool    g_rxOn = false;

static volatile bool    g_dio1Flag = false;
static volatile int64_t g_dio1Us = 0;

// The radio pulls DIO1 when a packet has been sent or received. The time is taken here,
// inside the interrupt, so it does not depend on what the main program is busy with.
static void IRAM_ATTR onDio1() {
  g_dio1Us = esp_timer_get_time();
  g_dio1Flag = true;
}

inline const char* femName(FemType f) {
  switch (f) {
    case FEM_KCT8103L: return "KCT8103L";
    case FEM_GC1109:   return "GC1109";
    default:           return "none";
  }
}

// Gain in dB between the SX1262 output and the antenna connector while transmitting.
//   KCT8103L (Heltec V4.3): the power amplifier is always in the transmit path, about +13 dB
//                           (Meshtastic gain table). Not measured on these boards.
//   GC1109 (Heltec V4.2):   amplifier kept bypassed, about 1 dB loss.
//   Nesso N1:               no amplifier.
// Safety rule: if either the setting or the power-up test says KCT8103L, +13 dB is assumed,
// so a wrong setting can only make the signal weaker than asked for, never stronger.
inline int8_t femTxGainDb() {
  if (g_fem == FEM_KCT8103L || g_femDetected == FEM_KCT8103L) return 13;
  if (g_fem == FEM_GC1109) return -1;
  return 0;
}

// The SX1262 itself covers -9 to +22 dBm.
inline int8_t radioPwrMin() { return (int8_t)(-9 + femTxGainDb()); }
inline int8_t radioPwrMax() {
  const int v = 22 + femTxGainDb();
  return (int8_t)(v > MAX_PWR_DBM ? MAX_PWR_DBM : v);
}

#if defined(BOARD_HELTEC_V4)
inline void femBegin() {
  pinMode(PIN_FEM_POWER, OUTPUT);
  digitalWrite(PIN_FEM_POWER, HIGH);
  delay(5);
  // Same test as the Meshtastic firmware: with the FEM powered, GPIO2 reads HIGH on KCT8103L
  // boards (V4.3) and LOW on GC1109 boards (V4.2).
  pinMode(PIN_FEM_CSD, INPUT);
  delay(2);
  g_femDetected = (digitalRead(PIN_FEM_CSD) == HIGH) ? FEM_KCT8103L : FEM_GC1109;
#if HELTEC_FEM == 1
  g_fem = FEM_KCT8103L;
#elif HELTEC_FEM == 2
  g_fem = FEM_GC1109;
#else
  g_fem = g_femDetected;
#endif
  pinMode(PIN_FEM_CSD, OUTPUT);
  digitalWrite(PIN_FEM_CSD, HIGH);
  if (g_fem == FEM_KCT8103L) {
    pinMode(PIN_KCT_CTX, OUTPUT);
    digitalWrite(PIN_KCT_CTX, HIGH);          // bypass until a receive call decides
  } else {
    pinMode(PIN_GC_CPS, OUTPUT);
    digitalWrite(PIN_GC_CPS, LOW);            // amplifier bypassed
  }
}
#endif

inline void femForTx() {
#if defined(BOARD_HELTEC_V4)
  if (g_fem == FEM_KCT8103L) digitalWrite(PIN_KCT_CTX, HIGH);
#endif
}

inline void femForRx() {
#if defined(BOARD_HELTEC_V4)
  if (g_fem == FEM_KCT8103L) digitalWrite(PIN_KCT_CTX, g_lna ? LOW : HIGH);
#endif
}

// Keeps the SX1262 deselected while other devices on the same SPI bus (the screen of the
// Nesso N1) are being set up. Called first thing in setup().
inline void radioPinsIdle() {
#if defined(BOARD_HELTEC_V4)
  pinMode(SS, OUTPUT);
  digitalWrite(SS, HIGH);
#else
  pinMode(LORA_CS, OUTPUT);
  digitalWrite(LORA_CS, HIGH);
#endif
}

// Nesso N1: RadioLib cannot pulse the reset line (it is on the I/O expander), so do it here.
inline void radioHardReset() {
#if !defined(BOARD_HELTEC_V4)
  digitalWrite(LORA_ENABLE, LOW);
  delay(100);
  digitalWrite(LORA_ENABLE, HIGH);
  delay(100);
#endif
}

inline RadioLibTCXOVoltage_t tcxoEnum(float v) {
  if (v < 0.1f)  return VoltageNone;   // crystal instead of TCXO
  if (v < 1.65f) return Voltage1V6;
  if (v < 1.75f) return Voltage1V7;
  if (v < 2.0f)  return Voltage1V8;
  if (v < 2.3f)  return Voltage2V2;
  if (v < 2.55f) return Voltage2V4;
  if (v < 2.85f) return Voltage2V7;
  if (v < 3.15f) return Voltage3V0;
  return Voltage3V3;
}

// Sets everything that changes between tests. The radio is left idle (standby).
inline bool radioApply(const PhyCfg& c) {
  g_rxOn = false;
  int16_t st = radio.standby();
  if (st == RADIOLIB_ERR_NONE) st = radio.setFrequency(c.freqHz);
  if (st == RADIOLIB_ERR_NONE) st = radio.setBandwidth(c.bwHz);
  if (st == RADIOLIB_ERR_NONE) st = radio.setSpreadingFactor(c.sf);
  if (st == RADIOLIB_ERR_NONE) st = radio.setCodingRate(c.cr);
  if (st == RADIOLIB_ERR_NONE) st = radio.setOutputPower((int8_t)(c.pwrDbm - femTxGainDb()));
  g_radioErr = st;
  return st == RADIOLIB_ERR_NONE;
}

// ---- raw listening (the "listen" command) -------------------------------------------------------------
// Tunes the receiver to somebody else's LoRa settings. Coding rate and power do not matter here:
// the coding rate of a packet is read from its header, and nothing is sent.
inline bool radioRawApply(const RawCfg& c) {
  const PhyCfg p = {c.freqHz, c.bwHz, c.sf, 5, radioPwrMin()};
  if (!radioApply(p)) return false;
  int16_t st = radio.setSyncWord(c.sync);
  if (st == RADIOLIB_ERR_NONE) st = radio.invertIQ(c.invertIq);
  g_radioErr = st;
  return st == RADIOLIB_ERR_NONE;
}

// Back to the two packet settings every other command relies on. The radio is left idle.
inline void radioRawRestore() {
  g_rxOn = false;
  radio.standby();
  radio.setSyncWord(LORA_SYNC);
  radio.invertIQ(false);
}

// Powers the radio up and sets the fixed parts: sync word, preamble, CRC, RF switch, interrupt.
inline bool radioBegin(const PhyCfg& c) {
#if defined(BOARD_HELTEC_V4)
  pinMode(Vext, OUTPUT);
  digitalWrite(Vext, LOW);                    // Vext rail on (active low), as the Meshtastic firmware does
  femBegin();
#else
  // Arduino Nesso N1 user manual: LORA_ENABLE high = module enabled (low = reset),
  // LORA_ANTENNA_SWITCH high = RF switch powered, LORA_LNA_ENABLE high = receive path connected.
  pinMode(LORA_ENABLE, OUTPUT);
  pinMode(LORA_ANTENNA_SWITCH, OUTPUT);
  digitalWrite(LORA_ANTENNA_SWITCH, HIGH);
  pinMode(LORA_LNA_ENABLE, OUTPUT);
  digitalWrite(LORA_LNA_ENABLE, HIGH);
#endif
  int16_t st = RADIOLIB_ERR_UNKNOWN;
  for (size_t i = 0; i < sizeof(TCXO_TRY) / sizeof(TCXO_TRY[0]); i++) {
    if (i > 0 && TCXO_TRY[i] == TCXO_TRY[0]) continue;      // already tried
    radioHardReset();
    g_tcxoUsed = TCXO_TRY[i];
    radio.tcxoVoltage = tcxoEnum(g_tcxoUsed);
    radio.useRegulatorLDO = (RADIO_USE_LDO != 0);
    ConfigLoRa_t lc;
    lc.frequency = c.freqHz;
    lc.bandwidth = c.bwHz;
    lc.spreadingFactor = c.sf;
    lc.codingRate = c.cr;
    lc.syncWord = LORA_SYNC;
    lc.power = (int8_t)(radioPwrMin() - femTxGainDb());     // lowest power until a test sets its own
    lc.preambleLength = LORA_PREAMBLE;
    st = radio.begin(lc);
    // RadioLib reports these two codes when the oscillator does not start (wrong TCXO voltage, or a crystal).
    if (st != RADIOLIB_ERR_SPI_CMD_FAILED && st != RADIOLIB_ERR_SPI_CMD_INVALID) break;
  }
  g_radioErr = st;
  if (st != RADIOLIB_ERR_NONE) return false;
  radio.setDio2AsRfSwitch(true);              // DIO2 drives the transmit/receive switch on both boards
  radio.setCurrentLimit(140.0);               // RadioLib's default of 60 mA would limit the output
  radio.setCRC(2);                            // 16-bit payload checksum
  radio.explicitHeader();
  radio.setDio1Action(onDio1);
  return radioApply(c);
}
