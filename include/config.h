// Wspólna konfiguracja centrali (UNO R4 WiFi) i opaski (ESP32-S3).
#pragma once

// Sieć tworzy sama centrala (punkt dostępowy), nie trzeba hotspotu ani Wi-Fi szkoły.
#define WIFI_SSID "RownowagaKlasy"
#define WIFI_PASS "rownowaga123"   // min. 8 znaków
#define HUB_IP    "192.168.4.1"    // domyślny adres UNO R4 WiFi w trybie AP
#define UDP_PORT  4210

// TRYB_DEMO = 1: czasy skrócone do pokazu dla jury (sekundy zamiast minut).
#define TRYB_DEMO 1
