// LoRa PHY test bench, Comunicações Móveis 2026/27, Group 11.
// One program for the Heltec WiFi LoRa 32 V4 and the Arduino Nesso N1.
// Everything interesting is in bench.h; this file only starts the board.
#include <Arduino.h>
#include "config.h"
#include "board.h"
#include "hal_esp32.h"
#include "bench.h"

static bool g_radioOk = false;

void setup() {
  CONSOLE.begin(115200);
#if ARDUINO_USB_MODE
  CONSOLE.setTxTimeoutMs(30);          // never let a stuck PC program hold the board up for long
#endif
  radioPinsIdle();
  ledBegin();
  uiBegin();
  uiShow("LoRa bench", "starting", "", "", 0);
  const uint32_t t0 = millis();
  while (!CONSOLE && millis() - t0 < 3000) delay(10);   // give the PC a moment to open the port

  halLoadSettings();
  g_radioOk = radioBegin(g_rdv);
  if (g_radioOk) {
    benchSetup();
#if defined(BOARD_HELTEC_V4)
    if (g_fem != g_femDetected) {
      halLog("# WARNING: HELTEC_FEM in config.h says %s but the board looks like %s. Check the marking (V4.2 or V4.3).",
             femName(g_fem), femName(g_femDetected));
    }
#endif
  }
}

void loop() {
  if (g_radioOk) {
    benchLoop();
    return;
  }
  // The radio did not start: say so every few seconds, because the first message is easy to miss.
  char info[200];
  halInfo(info, sizeof(info));
  halLog("ERR,radio did not start,%s", info);
  halLog("# -2: SX1262 not found (wrong environment for this board?). -706/-707: oscillator, see TCXO in config.h.");
  uiShow("LoRa bench", "RADIO ERROR", "see USB log", "", g_nodeId);
  delay(5000);
}
