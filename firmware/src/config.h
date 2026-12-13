// LoRa PHY test bench: settings you may want to change.
// One program for both boards. The board is chosen by the environment in platformio.ini.
#pragma once

#define FW_VERSION "1.2"

// ---- rendezvous settings -----------------------------------------------------------------------
// Every idle board listens with these settings. A test always starts with a START packet sent
// this way, so the two ends never have to be set up by hand. They are the most robust settings
// used anywhere in the tests (SF12, 125 kHz), so if any test setting can work, the start can too.
#define RDV_FREQ_HZ   869525000UL   // 869.4 to 869.65 MHz sub-band: 10 % duty cycle
#define RDV_BW_HZ     125000UL
#define RDV_SF        12
#define RDV_CR        5             // coding rate 4/5

// ---- power ---------------------------------------------------------------------------------------
// Power is always given as dBm at the antenna connector. 14 dBm (25 mW) is the limit in most of
// the 863 to 870 MHz band, so this firmware never asks for more.
#define MAX_PWR_DBM   14
#define DEF_PWR_DBM   14

// ---- self-adapting link (the "adr" command) ------------------------------------------------------
// The receiving end moves the link to the fastest spreading factor whose signal-to-noise limit is
// ADR_MARGIN_DB below the weakest of the last ADR_HISTORY measurements.
#define ADR_MARGIN_DB     6      // safety margin above the demodulation limit
#define ADR_HYST_DB       2      // extra margin asked before moving to a faster setting
#define ADR_HISTORY       3      // number of recent SNR values looked at
#define ADR_MIN_PERIOD_MS 1500   // shortest time between two uplinks
#define ADR_QUIET_END_US  3000000ULL  // the node sends no new packet in the last 3 s of a session

// ---- Heltec V4 hardware ----------------------------------------------------------------------------
// Front end chip between the SX1262 and the antenna:
//   1 = KCT8103L (boards marked V4.3), 2 = GC1109 (boards marked V4.2), 0 = detect at boot.
// The detection always runs and a warning is printed if it disagrees with this setting.
#define HELTEC_FEM        1
#define HELTEC_TCXO_V     1.8f   // oscillator supply from SX1262 pin DIO3 (value used by Meshtastic)
#define HELTEC_USE_LDO    0

// ---- Nesso N1 hardware -----------------------------------------------------------------------------
#define NESSO_TCXO_V          3.0f   // value in M5Stack's LoRa example for this board
#define NESSO_USE_LDO         1
#define USE_NESSO_DISPLAY     1      // 0 = leave the screen off
#define NESSO_ENABLE_CHARGING 1      // 1 = charge the battery from USB

// ---- listening to other LoRa devices (the "listen" command) -----------------------------------------
#define LISTEN_MIN_HZ     863000000UL   // the command accepts channels inside 863 to 870 MHz
#define LISTEN_MAX_HZ     870000000UL
#define LISTEN_MAX_S      3600          // longest time on one setting
#define HEAR_MAX_BYTES    64            // bytes of a heard packet that are printed

// ---- limits ------------------------------------------------------------------------------------------
#define MAX_CFG           300        // most settings in one run
#define MAX_RUN_S         (6 * 3600) // longest run
