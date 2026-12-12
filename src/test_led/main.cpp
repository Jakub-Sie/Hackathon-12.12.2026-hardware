// TEST LISTWY WS2812 NA ESP32-S3: miga listwą (GPIO 7) i diodą RGB na płytce (GPIO 48 lub 38).
// Wgranie: pio run -e esp32_s3_test_led -t upload
#include <Arduino.h>
#include <Adafruit_NeoPixel.h>

#if ESP_ARDUINO_VERSION_MAJOR < 3
#define rgbLedWrite neopixelWrite   // w rdzeniu ESP32 2.x ta sama funkcja ma starą nazwę
#endif

#define PIN_LISTWA 7
#define TRYB_WBUDOWANY 1   // 1 = funkcja wbudowana ESP (1. dioda), 0 = biblioteka Adafruit (cała listwa)
Adafruit_NeoPixel listwa(8, PIN_LISTWA, NEO_GRB + NEO_KHZ800);

const char *nazwy[] = {"CZERWONY", "ZIELONY", "NIEBIESKI", "BIALY"};
const uint8_t kolory[][3] = {{60, 0, 0}, {0, 60, 0}, {0, 0, 60}, {40, 40, 40}};

void setup() {
  Serial.begin(115200);
  delay(1000);
  if (!TRYB_WBUDOWANY) listwa.begin();
  Serial.println("TEST LED: listwa GPIO 7 + dioda na plytce GPIO 48/38");
}

void loop() {
  for (int k = 0; k < 4; k++) {
    const uint8_t *c = kolory[k];
    if (TRYB_WBUDOWANY) {
      rgbLedWrite(PIN_LISTWA, c[0], c[1], c[2]);   // tylko 1. dioda listwy, bez biblioteki
    } else {
      listwa.fill(listwa.Color(c[0], c[1], c[2]));
      listwa.show();
    }
    rgbLedWrite(48, c[0], c[1], c[2]);   // dioda na płytce DevKitC-1 v1.0
    rgbLedWrite(38, c[0], c[1], c[2]);   // dioda na płytce DevKitC-1 v1.1
    Serial.printf("kolor: %s\n", nazwy[k]);
    delay(1000);
  }
}
