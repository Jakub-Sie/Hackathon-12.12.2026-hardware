// ===================================================================
//  MOST ESP8266 (NodeMCU): przewód od stacji Nano 33 BLE -> Wi-Fi -> ekran UNO R4
//  Nano TX (D1) -> D5 w NodeMCU, GND -> GND. Oba na 3,3 V: bez konwertera.
//  Każdą linię (S,... / O,...) z przewodu wysyła przez UDP do UNO R4 (sieć z config.h).
//  Wgranie: pio run -e esp8266_most -t upload
// ===================================================================
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <SoftwareSerial.h>
#include "config.h"

const long PREDKOSC_PRZEWODU = 38400;   // ta sama co Serial1 w stacji Nano
SoftwareSerial przewod(D5, D6);         // RX = D5 (GPIO14); TX nieużywany
WiFiUDP udp;

void setup() {
  Serial.begin(115200);
  przewod.begin(PREDKOSC_PRZEWODU);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.println("\nMOST ESP8266: przewod D5 -> Wi-Fi " WIFI_SSID);
}

void loop() {
  static char buf[128];
  static int len = 0;
  static unsigned long tStatus = 0, linie = 0;

  while (przewod.available()) {
    char c = przewod.read();
    if (c == '\r') continue;
    if (c == '\n') {
      buf[len] = 0;
      if (len > 0 && (buf[0] == 'S' || buf[0] == 'O')) {
        linie++;
        if (WiFi.status() == WL_CONNECTED) {
          udp.beginPacket(HUB_IP, UDP_PORT);
          udp.print(buf);
          udp.endPacket();
        }
        Serial.println(buf);
      }
      len = 0;
    } else if (len < (int)sizeof(buf) - 1) {
      buf[len++] = c;
    } else {
      len = 0;
    }
  }

  if (millis() - tStatus > 5000) {
    tStatus = millis();
    Serial.printf("  [Wi-Fi %s, linii z przewodu: %lu]\n",
                  WiFi.status() == WL_CONNECTED ? "OK" : "brak (czy UNO wlaczone?)", linie);
  }
}
