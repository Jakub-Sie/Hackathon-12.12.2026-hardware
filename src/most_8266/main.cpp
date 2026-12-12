// ===================================================================
//  MOST ESP8266 (NodeMCU): przewód od stacji Nano 33 BLE -> Wi-Fi -> ekran UNO R4
//  Nano TX (D1) -> D5 w NodeMCU, GND -> GND. Oba na 3,3 V: bez konwertera.
//  Każdą poprawną linię (S,... / O,...) z przewodu wysyła przez UDP do UNO R4 (sieć z config.h).
//  Wgranie: pio run -e esp8266_most -t upload
//
//  Dioda na płytce (niebieska, przy antenie):
//    świeci ciągle  = brak Wi-Fi (UNO wyłączone albo most jeszcze się łączy)
//    krótko mignie  = wysłano linię do ekranu
//    zgaszona       = Wi-Fi jest, ale ze stacji nic nie przychodzi (sprawdź przewód D5 i GND)
// ===================================================================
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <SoftwareSerial.h>
#include "config.h"
#include "linia.h"

const long PREDKOSC_PRZEWODU = 9600;          // ta sama co Serial1 w stacji Nano
const unsigned long PONOW_WIFI_MS = 15000;    // tyle bez Wi-Fi: łączymy od nowa
const unsigned long STATUS_MS = 5000;         // co tyle log na USB

SoftwareSerial przewod;
WiFiUDP udp;
IPAddress ekranIp;

// Liczniki do logu: pokazują, na którym odcinku giną dane.
unsigned long linieOk = 0, linieZle = 0, udpOk = 0, udpBlad = 0, bezWifi = 0;
bool wymagajSumy = false;                     // po pierwszej linii z sumą: linie bez sumy to śmieci
unsigned long tMigniecie = 0, tOstatniaLinia = 0;

void polaczWifi() {
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
}

void wyslijDoEkranu(const char *linia) {
  if (WiFi.status() != WL_CONNECTED) { bezWifi++; return; }
  bool ok = udp.beginPacket(ekranIp, UDP_PORT) == 1;
  if (ok) {
    udp.print(linia);
    ok = udp.endPacket() == 1;
  }
  if (ok) {
    udpOk++;
    digitalWrite(LED_BUILTIN, LOW);           // dioda na NodeMCU świeci przy LOW
    tMigniecie = millis();
  } else {
    udpBlad++;
  }
}

void obsluzLinie(char *linia) {
  if (linia[0] != 'S' && linia[0] != 'O') return;   // szum na przewodzie po podłączeniu
  if (maSume(linia)) wymagajSumy = true;
  if (!sprawdzIObetnijSume(linia, wymagajSumy) || !liniaPoprawna(linia)) {
    linieZle++;
    Serial.print("  odrzucona (przeklamana): ");
    Serial.println(linia);
    return;
  }
  linieOk++;
  tOstatniaLinia = millis();
  wyslijDoEkranu(linia);
  Serial.println(linia);
}

void odbierzPrzewod() {
  static char buf[128];
  static int len = 0;
  while (przewod.available()) {
    char c = przewod.read();
    if (c == '\r') continue;
    if (c == '\n') {
      buf[len] = 0;
      if (len > 0) obsluzLinie(buf);
      len = 0;
    } else if (len < (int)sizeof(buf) - 1) {
      buf[len++] = c;
    } else {
      len = 0;                                // za długa linia: śmieci, zaczynamy od nowa
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);
  // Bufor 256 B: przy 9600 bodów to ok. 250 ms zapasu, gdy Wi-Fi na chwilę zajmie procesor.
  przewod.begin(PREDKOSC_PRZEWODU, SWSERIAL_8N1, D5, -1, false, 256);
  ekranIp.fromString(HUB_IP);

  WiFi.persistent(false);                     // nie zapisuj ustawień do pamięci flash przy każdym starcie
  WiFi.mode(WIFI_STA);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);         // bez usypiania radia: domyślne gubi i opóźnia pakiety
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.println("\nMOST ESP8266: przewod D5 (" + String(PREDKOSC_PRZEWODU) + " bod) -> Wi-Fi "
                 WIFI_SSID " -> " HUB_IP);
}

void loop() {
  static unsigned long tStatus = 0, tBrakWifi = 0;
  static bool bylo = false;

  odbierzPrzewod();

  bool jest = WiFi.status() == WL_CONNECTED;
  if (jest != bylo) {
    bylo = jest;
    if (jest) {
      Serial.print("Wi-Fi polaczone, IP "); Serial.print(WiFi.localIP());
      Serial.print(", sygnal "); Serial.print(WiFi.RSSI()); Serial.println(" dBm");
    } else {
      Serial.println("Wi-Fi rozlaczone (UNO zresetowane albo wylaczone?)");
    }
    tBrakWifi = millis();
  }
  // Automatyczne ponawianie ESP8266 potrafi utknąć po restarcie punktu dostępowego w UNO.
  if (!jest && millis() - tBrakWifi > PONOW_WIFI_MS) {
    tBrakWifi = millis();
    Serial.println("Wi-Fi: lacze od nowa...");
    polaczWifi();
  }

  // Dioda: ciągle przy braku Wi-Fi, mignięcie 30 ms po każdej wysłanej linii.
  if (!jest) digitalWrite(LED_BUILTIN, LOW);
  else if (millis() - tMigniecie > 30) digitalWrite(LED_BUILTIN, HIGH);

  if (millis() - tStatus > STATUS_MS) {
    tStatus = millis();
    Serial.printf("  [Wi-Fi %s", jest ? "OK" : "BRAK (czy UNO wlaczone?)");
    if (jest) Serial.printf(" %d dBm", WiFi.RSSI());
    Serial.printf(" | z przewodu: dobre %lu, odrzucone %lu", linieOk, linieZle);
    Serial.printf(" | UDP: wyslane %lu, bledy %lu, bez Wi-Fi %lu", udpOk, udpBlad, bezWifi);
    if (przewod.overflow()) Serial.print(" | PRZEPELNIENIE bufora przewodu");
    if (tOstatniaLinia == 0 || millis() - tOstatniaLinia > 7000)   // stacja nadaje co 5 s
      Serial.print(" | ZE STACJI NIC NIE PRZYCHODZI (przewod TX->D5, GND?)");
    Serial.println("]");
  }
}
