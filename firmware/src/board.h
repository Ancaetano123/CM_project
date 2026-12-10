// Which board this is, the USB console and the LED.
// Pin names come from the ESP32 Arduino core (variants heltec_wifi_lora_32_V4 and arduino_nesso_n1).
#pragma once
#include <Arduino.h>
#include "config.h"

#if defined(ARDUINO_HELTEC_WIFI_LORA_32_V4)
  #define BOARD_HELTEC_V4 1
  #define BOARD_NAME "heltec_v4"
#elif defined(ARDUINO_ARDUINO_NESSO_N1)
  // The Nesso N1 keeps several control lines (LoRa enable, receive amplifier, LED, screen) on an
  // I2C I/O expander. This library provides pinMode/digitalWrite for them, the screen and the charger.
  #include <Arduino_Nesso_N1.h>
  #define BOARD_NESSO_N1 1
  #define BOARD_NAME "nesso_n1"
#else
  #error "Unsupported board. Build with the heltec_v4 or the nesso_n1 environment of platformio.ini."
#endif

// ---- serial console over the USB-C port --------------------------------------------------------------
// Both boards use the USB port built into the ESP32 chip (no separate USB-to-serial chip).
// platformio.ini / the board file set ARDUINO_USB_CDC_ON_BOOT=1, which makes Serial that port.
#if ARDUINO_USB_CDC_ON_BOOT
  #define CONSOLE Serial
#elif defined(ARDUINO_USB_MODE) && (ARDUINO_USB_MODE == 1)
  HWCDC HWCDCSerial;
  #define CONSOLE HWCDCSerial
#else
  #error "Set USB CDC On Boot: Enabled (Arduino IDE) or -DARDUINO_USB_CDC_ON_BOOT=1 (PlatformIO)."
#endif

// ---- LED ---------------------------------------------------------------------------------------------
inline void ledSet(bool on) {
#if defined(BOARD_NESSO_N1)
  digitalWrite(LED_BUILTIN, on ? LOW : HIGH);   // inverted on the Nesso N1
#else
  digitalWrite(LED_BUILTIN, on ? HIGH : LOW);   // GPIO35 on the Heltec V4
#endif
}

inline void ledBegin() {
  pinMode(LED_BUILTIN, OUTPUT);
  ledSet(false);
}
