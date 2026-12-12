// Pomocniczy: diagnostyka modułu radiowego (ESP32-S3) w UNO R4 WiFi.
// Pokazuje wersję firmware i rozmowę AT przy starcie Bluetooth.
#include <Arduino.h>
#include <WiFiS3.h>
#include <ArduinoBLE.h>

extern ModemClass modem;

void setup() {
  Serial.begin(115200);
  delay(3000);
  Serial.print("Firmware modulu radiowego: ");
  Serial.println(WiFi.firmwareVersion());
  modem.debug(Serial, 2);
  Serial.println("--- BLE.begin() ---");
  int ok = BLE.begin();
  modem.noDebug();
  Serial.print("BLE.begin() = ");
  Serial.println(ok);
}

void loop() {}
