// TEST EKRANU TFT (nakładka 2,4"/2,8" na UNO): odczyt ID sterownika + kolory + napis.
// Wgranie: pio run -e uno_r4_test_ekran -t upload  (MCUFRIEND_kbv z lib/, z obsługą UNO R4)
// Co 3 s wypisuje na Serial (115200) rejestry identyfikacyjne i maluje ekran od nowa.
#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <MCUFRIEND_kbv.h>

MCUFRIEND_kbv tft;
uint16_t ekranId = 0;

void pokazRejestr(uint16_t reg) {
  Serial.print("reg 0x"); Serial.print(reg, HEX); Serial.print(":");
  for (int8_t i = 0; i < 4; i++) { Serial.print(" "); Serial.print(tft.readReg(reg, i), HEX); }
  Serial.println();
}

void diagnostyka() {
  Serial.println("--- rejestry ekranu ---");
  Serial.print("readID: 0x"); Serial.println(tft.readID(), HEX);
  pokazRejestr(0x00);
  pokazRejestr(0x04);
  pokazRejestr(0xBF);
  pokazRejestr(0xD3);
  pokazRejestr(0xEF);
}

void rysuj() {
  uint16_t id = tft.readID();
  if (id == 0xD3D3 || id == 0xFFFF || id == 0x0000) id = 0x9341;   // nieznane: próbuj ILI9341
  ekranId = id;
  tft.begin(id);
  tft.setRotation(1);
  uint16_t kolory[] = {TFT_RED, TFT_GREEN, TFT_BLUE, TFT_BLACK};
  for (uint16_t k : kolory) {
    unsigned long t0 = millis();
    tft.fillScreen(k);
    Serial.print("fillScreen ms: "); Serial.println(millis() - t0);
    delay(300);
  }
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(3);
  tft.setCursor(10, 20); tft.println("Rownowaga");
  tft.setCursor(10, 60); tft.println("Klasy");
  tft.setTextSize(2);
  tft.setCursor(10, 120); tft.print("ID: 0x"); tft.println(id, HEX);
  Serial.print("Uzyte ID: 0x"); Serial.print(id, HEX);
  Serial.print("  rozdzielczosc "); Serial.print(tft.width()); Serial.print("x"); Serial.println(tft.height());
}

void setup() {
  Serial.begin(115200);
  while (!Serial && millis() < 5000) {}
  diagnostyka();
  rysuj();
}

void loop() {
  delay(3000);
  diagnostyka();
  rysuj();
}
