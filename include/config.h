// Wspólna konfiguracja: ekran/centrala (UNO R4 WiFi), most ESP8266, stacja i opaska ESP32-S3.
#pragma once

// Sieć tworzy sama centrala (punkt dostępowy), nie trzeba hotspotu ani Wi-Fi szkoły.
#define WIFI_SSID "RownowagaKlasy"
#define WIFI_PASS "rownowaga123"   // min. 8 znaków
#define HUB_IP    "192.168.4.1"    // domyślny adres UNO R4 WiFi w trybie AP
#define UDP_PORT  4210
// Kanał sieci tworzonej przez UNO R4 (1–13). Gdy na sali jest dużo sieci na tym samym kanale
// (sprawdź telefonem/laptopem), zmień na 6 albo 11 i wgraj ponownie ekran (most sam znajdzie kanał).
#define WIFI_KANAL 1

// TRYB_DEMO = 1: czasy skrócone do pokazu dla jury (sekundy zamiast minut).
#define TRYB_DEMO 1
