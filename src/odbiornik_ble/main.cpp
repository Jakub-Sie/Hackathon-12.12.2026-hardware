// ===================================================================
//  ODBIORNIK OPASKI (Arduino UNO R4 WiFi) – Bluetooth LE
//  Szuka opaski Nano 33 BLE, łączy się i odbiera pakiet co sekundę.
//  1) Monitor portu (USB, 115200): czytelny podgląd danych.
//  2) Serial1 (piny D0/D1, 115200): linia tekstowa dla centrali, gdyby
//     centrala nie mogła jednocześnie używać Wi-Fi i Bluetooth:
//     "O,<id>,<waga>,<aktywnosc%>,<bezruch_s>,<kroki>,<kroki_na_min>,<dystans_cm>"
//     Połączenie: D1 (TX) odbiornika -> D0 (RX) centrali, GND z GND.
// ===================================================================
#include <Arduino.h>
#include <ArduinoBLE.h>
#include "opaska_ble.h"

BLEDevice opaska;
BLECharacteristic dane;
unsigned long tOstatniPakiet = 0;

void szukaj() {
  Serial.println("Szukam opaski...");
  BLE.scanForUuid(OPASKA_UUID_USLUGI);
}

bool polacz(BLEDevice urz) {
  BLE.stopScan();
  Serial.print("Znaleziono: "); Serial.println(urz.localName());
  if (!urz.connect())            { Serial.println("  nie udalo sie polaczyc"); return false; }
  if (!urz.discoverAttributes()) { Serial.println("  brak uslug"); urz.disconnect(); return false; }
  BLECharacteristic c = urz.characteristic(OPASKA_UUID_DANYCH);
  if (!c || !c.canSubscribe() || !c.subscribe()) {
    Serial.println("  nie mozna subskrybowac danych"); urz.disconnect(); return false;
  }
  opaska = urz;
  dane = c;
  tOstatniPakiet = millis();
  Serial.println("  polaczono");
  return true;
}

void odbierz() {
  PakietOpaski p;
  if (dane.valueLength() != sizeof(p)) return;
  dane.readValue((uint8_t *)&p, sizeof(p));
  tOstatniPakiet = millis();

  char linia[80];
  snprintf(linia, sizeof(linia), "O,%u,%d,%u,%u,%lu,%u,%lu",
           p.id, p.waga, p.aktywnosc, p.bezruch_s,
           (unsigned long)p.kroki, p.kadencja, (unsigned long)p.dystans_cm);
  Serial1.println(linia);
  Serial.println(linia);   // ta sama linia przez USB: czyta ją narzedzia/podglad_opaski.py

  Serial.print("Opaska "); Serial.print(p.id);
  Serial.print(" | waga "); Serial.print(p.waga);
  Serial.print(" | aktywnosc "); Serial.print(p.aktywnosc); Serial.print("%");
  Serial.print(" | bezruch "); Serial.print(p.bezruch_s); Serial.print(" s");
  Serial.print(" | kroki "); Serial.print(p.kroki);
  Serial.print(" | "); Serial.print(p.kadencja); Serial.print(" kr/min");
  Serial.print(" | dystans "); Serial.print(p.dystans_cm / 100.0, 1); Serial.println(" m");
}

void setup() {
  Serial.begin(115200);
  Serial1.begin(115200);
  delay(1500);
  if (!BLE.begin()) {
    Serial.println("Blad startu Bluetooth (zaktualizuj firmware modulu radiowego UNO R4)!");
    while (true) delay(1000);
  }
  szukaj();
}

void loop() {
  BLE.poll();
  if (opaska && opaska.connected()) {
    if (dane.valueUpdated()) odbierz();
    if (millis() - tOstatniPakiet > 5000) {          // opaska milczy: zerwij i szukaj od nowa
      Serial.println("Brak danych 5 s, rozlaczam");
      opaska.disconnect();
    }
    return;
  }
  if (opaska) {                                      // właśnie się rozłączyła
    Serial.println("Opaska rozlaczona");
    opaska = BLEDevice();
    szukaj();
  }
  static unsigned long tKomunikat = 0;
  if (millis() - tKomunikat > 5000) {                // co 5 s: znak, że odbiornik żyje
    tKomunikat = millis();
    Serial.println("Szukam opaski... (czy Nano ma zasilanie?)");
  }
  BLEDevice znalezione = BLE.available();
  if (znalezione && !polacz(znalezione)) szukaj();
}
