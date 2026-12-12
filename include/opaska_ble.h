// Wspólne ustawienia Bluetooth dla opaski (Nano 33 BLE) i odbiornika (UNO R4 WiFi).
// Zmiana tutaj = trzeba wgrać program na OBIE płytki.
#pragma once
#include <stdint.h>

#define OPASKA_UUID_USLUGI "4f9a0000-3c2b-4e1a-9d6b-7a5c2e8f1b00"
#define OPASKA_UUID_DANYCH "4f9a0001-3c2b-4e1a-9d6b-7a5c2e8f1b00"

// Jeden pakiet co sekundę. Bez imion i bez lokalizacji: tylko liczby o ruchu.
// Obie płytki (nRF52840 i RA4M1) są little-endian, więc struktura przechodzi 1:1.
struct __attribute__((packed)) PakietOpaski {
  uint8_t  id;           // numer opaski (1, 2, ...)
  int8_t   waga;         // -100 za długo bez ruchu ... 0 złoty środek ... +100 ciągły ruch
  uint8_t  aktywnosc;    // % sekund z ruchem w ostatnim oknie
  uint8_t  kadencja;     // kroki na minutę (ostatnie 60 s)
  uint16_t bezruch_s;    // od ilu sekund nie było ruchu
  uint32_t kroki;        // kroki od włączenia opaski
  uint32_t dystans_cm;   // kroki × długość kroku
};
