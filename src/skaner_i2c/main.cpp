// Skaner wewnętrznej magistrali I2C (Wire1) w Arduino Nano 33 BLE.
// Pokazuje, który akcelerometr jest na płytce:
//   0x6B + 0x1E -> LSM9DS1 (Nano 33 BLE / BLE Sense, Rev1)
//   0x68 + 0x10 -> BMI270 + BMM150 (Nano 33 BLE Rev2 / Sense Rev2)
#include <Arduino.h>
#include <Wire.h>

void skanuj(TwoWire &bus, const char *nazwa) {
  Serial.print(nazwa);
  Serial.print(":");
  for (uint8_t a = 1; a < 127; a++) {
    bus.beginTransmission(a);
    if (bus.endTransmission() == 0) {
      Serial.print(" 0x");
      Serial.print(a, HEX);
    }
  }
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  Wire.begin();
  Wire1.begin();
}

void loop() {
  skanuj(Wire1, "Wire1 (czujniki na plytce)");
  skanuj(Wire, "Wire (piny A4/A5)");
  delay(2000);
}
