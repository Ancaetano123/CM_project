// Small text screen of the Nesso N1 (1.14 inch LCD, through the Arduino_Nesso_N1 library).
// The Heltec's OLED is not used: the Heltec is meant to sit on a laptop, where the log is.
#pragma once
#include "board.h"

#if defined(BOARD_NESSO_N1) && USE_NESSO_DISPLAY

static NessoDisplay g_lcd;
#if NESSO_ENABLE_CHARGING
static NessoBattery g_battery;
#endif

inline void uiBegin() {
  g_lcd.begin();              // also resets the LCD and switches the backlight on
  g_lcd.setRotation(1);       // landscape, 240 x 135
  g_lcd.fillScreen(TFT_BLACK);
  g_lcd.setTextSize(2);       // 12 x 16 pixel characters: 20 columns
  g_lcd.setTextWrap(false);
#if NESSO_ENABLE_CHARGING
  g_battery.begin();
  g_battery.enableCharge();
#endif
}

inline void uiShow(const char* l0, const char* l1, const char* l2, const char* l3, uint8_t nodeId) {
  char foot[24];
#if NESSO_ENABLE_CHARGING
  snprintf(foot, sizeof(foot), "node %u  bat %u%%", nodeId, (unsigned)g_battery.getChargeLevel());
#else
  snprintf(foot, sizeof(foot), "node %u", nodeId);
#endif
  const char* lines[5] = {l0, l1, l2, l3, foot};
  g_lcd.startWrite();
  g_lcd.fillScreen(TFT_BLACK);
  for (int i = 0; i < 5; i++) {
    g_lcd.setTextColor(i == 0 ? TFT_YELLOW : (i == 4 ? TFT_CYAN : TFT_WHITE));
    g_lcd.setCursor(0, 2 + i * 26);
    g_lcd.print(lines[i] ? lines[i] : "");
  }
  g_lcd.endWrite();
}

#else

inline void uiBegin() {
#if defined(BOARD_NESSO_N1)
  pinMode(LCD_CS, OUTPUT);    // the LCD shares the SPI bus with the radio: keep it deselected
  digitalWrite(LCD_CS, HIGH);
#endif
}
inline void uiShow(const char*, const char*, const char*, const char*, uint8_t) {}

#endif
