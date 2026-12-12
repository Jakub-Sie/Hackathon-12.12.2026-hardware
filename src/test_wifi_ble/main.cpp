// TEST RADIA ESP32-S3: skan sieci Wi-Fi + Bluetooth LE (skan urządzeń i ogłaszanie się).
// Wgranie: pio run -e esp32_s3_test -t upload   (port UART / COM na DevKitC)
// Na telefonie w nRF Connect powinno być widać urządzenie "ESP32S3-TEST".
#include <Arduino.h>
#include <WiFi.h>
#include <NimBLEDevice.h>

static const char *NAZWA_BLE = "ESP32S3-TEST";

void testWifi() {
  Serial.println("\n=== Wi-Fi: skanowanie sieci ===");
  int n = WiFi.scanNetworks();
  if (n < 0) {
    Serial.printf("WIFI_BLAD: scanNetworks zwrocil %d\n", n);
    return;
  }
  Serial.printf("WIFI_OK: znaleziono sieci: %d\n", n);
  for (int i = 0; i < n && i < 15; i++) {
    Serial.printf("  %2d. %-32s  %4d dBm  kanal %2d\n", i + 1, WiFi.SSID(i).c_str(),
                  WiFi.RSSI(i), WiFi.channel(i));
  }
  WiFi.scanDelete();
}

void testBle() {
  Serial.println("\n=== BLE: skanowanie urzadzen (5 s) ===");
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  NimBLEScanResults wyniki = scan->getResults(5000, false);
  int n = wyniki.getCount();
  Serial.printf("BLE_OK: znaleziono urzadzen BLE: %d\n", n);
  for (int i = 0; i < n && i < 15; i++) {
    const NimBLEAdvertisedDevice *d = wyniki.getDevice(i);
    Serial.printf("  %2d. %s  %4d dBm  %s\n", i + 1, d->getAddress().toString().c_str(),
                  d->getRSSI(), d->haveName() ? d->getName().c_str() : "(bez nazwy)");
  }
  scan->clearResults();
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\n##### TEST RADIA ESP32-S3 #####");
  Serial.printf("Chip: %s rev %d, rdzenie: %d, MAC Wi-Fi: %s\n", ESP.getChipModel(),
                ESP.getChipRevision(), ESP.getChipCores(), WiFi.macAddress().c_str());

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);

  NimBLEDevice::init(NAZWA_BLE);
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->setName(NAZWA_BLE);
  bool ok = adv->start();
  Serial.printf("BLE_REKLAMA: %s (nazwa \"%s\", adres %s)\n", ok ? "OK" : "BLAD", NAZWA_BLE,
                NimBLEDevice::getAddress().toString().c_str());
}

void loop() {
  testWifi();
  testBle();
  if (!NimBLEDevice::getAdvertising()->isAdvertising()) NimBLEDevice::getAdvertising()->start();
  Serial.println("\n--- powtorka za 10 s ---");
  delay(10000);
}
