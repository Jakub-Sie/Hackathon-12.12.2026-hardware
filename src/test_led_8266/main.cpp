// TEST LISTWY WS2812 (8 diod) NA ESP8266 NodeMCU: DIN listwy na pinie D4 (GPIO 2).
// Wgranie: pio run -e esp8266_test_led -t upload
// Kolory co sekundę: czerwony, zielony, niebieski, biały, potem "biegnąca" dioda.
#include <Arduino.h>
#include <Adafruit_NeoPixel.h>

#define PIN_LISTWA D4
Adafruit_NeoPixel listwa(8, PIN_LISTWA, NEO_GRB + NEO_KHZ800);

void setup() {
  Serial.begin(115200);
  listwa.begin();
  listwa.setBrightness(60);
  Serial.println("\nTEST LED ESP8266: listwa na D4 (GPIO2)");
}

void kolor(const char *nazwa, uint8_t r, uint8_t g, uint8_t b) {
  listwa.fill(listwa.Color(r, g, b));
  listwa.show();
  Serial.printf("kolor: %s\n", nazwa);
  delay(1000);
}

void loop() {
  kolor("CZERWONY", 255, 0, 0);
  kolor("ZIELONY", 0, 255, 0);
  kolor("NIEBIESKI", 0, 0, 255);
  kolor("BIALY", 255, 255, 255);
  for (int i = 0; i < 8; i++) {
    listwa.clear();
    listwa.setPixelColor(i, listwa.Color(255, 120, 0));
    listwa.show();
    delay(150);
  }
  Serial.println("biegnaca dioda");
}
