// ===================================================================
//  SYSTEM RÓWNOWAGI KLASY – OPASKA NA RĘKĘ (ESP32-S3)
//  Akcelerometr MPU-6050 (I2C) + silniczek wibracyjny.
//  Liczy tylko, ILE ręka się rusza – bez lokalizacji, bez zapisu.
//  Waga RUCH: -100 za długo bez ruchu ... 0 rytm ... +100 ciągły chaos
// ===================================================================
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>
#include "config.h"

// ----------------------------- PINY --------------------------------
#define PIN_SDA      8    // MPU-6050 SDA
#define PIN_SCL      9    // MPU-6050 SCL
#define PIN_WIBRACJA 4    // przez tranzystor! (patrz dokumentacja)
#define MPU_ADDR     0x68 // 0x69, jeśli pin AD0 jest podłączony do 3,3 V

// ----------------------------- CZASY -------------------------------
#if TRYB_DEMO
const int OKNO_S        = 60;   // z ilu ostatnich sekund liczymy aktywność
const int LIMIT_BEZRUCHU = 30;  // po tylu sekundach bezruchu: wibracja
#else
const int OKNO_S        = 600;        // 10 minut
const int LIMIT_BEZRUCHU = 20 * 60;   // 20 minut
#endif
const float PROG_RUCHU   = 0.08;  // g: odchyłka od 1 g uznawana za ruch
const int   AKT_CHAOS    = 60;    // % sekund z ruchem: powyżej = chaos

WiFiUDP udp;
bool ruchWSekundzie[OKNO_S];      // historia: czy w danej sekundzie był ruch
int indeks = 0;
int sekundyBezruchu = 0;
float maksOdchylka = 0;           // największa odchyłka w bieżącej sekundzie
unsigned long ostatniaWibracja = 0;

// ------------------------- MPU-6050 --------------------------------
void mpuZapisz(uint8_t rej, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(rej);
  Wire.write(val);
  Wire.endTransmission();
}

bool mpuStart() {
  Wire.beginTransmission(MPU_ADDR);
  if (Wire.endTransmission() != 0) return false;
  mpuZapisz(0x6B, 0x00);  // wybudzenie
  mpuZapisz(0x1C, 0x00);  // zakres ±2 g
  return true;
}

// Zwraca długość wektora przyspieszenia w g (w spoczynku ok. 1,0).
float mpuPrzyspieszenie() {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x3B);
  Wire.endTransmission(false);
  if (Wire.requestFrom(MPU_ADDR, 6) != 6) return 1.0;
  int16_t ax = (Wire.read() << 8) | Wire.read();
  int16_t ay = (Wire.read() << 8) | Wire.read();
  int16_t az = (Wire.read() << 8) | Wire.read();
  float x = ax / 16384.0, y = ay / 16384.0, z = az / 16384.0;
  return sqrtf(x * x + y * y + z * z);
}

// --------------------------- WIBRACJA ------------------------------
void wibruj(int razy) {
  for (int i = 0; i < razy; i++) {
    digitalWrite(PIN_WIBRACJA, HIGH); delay(250);
    digitalWrite(PIN_WIBRACJA, LOW);  delay(200);
  }
}

// --------------------- OBLICZANIE WAGI RUCHU -----------------------
int aktywnoscProcent() {
  int ile = 0;
  for (int i = 0; i < OKNO_S; i++) ile += ruchWSekundzie[i];
  return ile * 100 / OKNO_S;
}

int wagaRuchu(int akt) {
  // Za długo bez ruchu: wskazówka idzie w lewo, im dłużej, tym mocniej.
  if (sekundyBezruchu > LIMIT_BEZRUCHU / 3) {
    return -constrain(sekundyBezruchu * 100 / LIMIT_BEZRUCHU, 0, 100);
  }
  // Ciągły ruch: wskazówka w prawo.
  if (akt > AKT_CHAOS) return constrain((akt - AKT_CHAOS) * 100 / (100 - AKT_CHAOS), 0, 100);
  return 0;  // złoty środek: praca z przerwami na ruch
}

void koniecSekundy() {
  bool ruch = maksOdchylka > PROG_RUCHU;
  maksOdchylka = 0;
  ruchWSekundzie[indeks] = ruch;
  indeks = (indeks + 1) % OKNO_S;
  sekundyBezruchu = ruch ? 0 : sekundyBezruchu + 1;

  int akt = aktywnoscProcent();
  int waga = wagaRuchu(akt);

  // Korekta: przypomnienie na nadgarstku, potem co minutę, dopóki bezruch trwa.
  if (sekundyBezruchu >= LIMIT_BEZRUCHU && millis() - ostatniaWibracja > 60000) {
    wibruj(3);
    ostatniaWibracja = millis();
  }

  char pakiet[40];
  snprintf(pakiet, sizeof(pakiet), "R,%d,%d,%d", waga, akt, sekundyBezruchu);
  if (WiFi.status() == WL_CONNECTED) {
    udp.beginPacket(HUB_IP, UDP_PORT);
    udp.print(pakiet);
    udp.endPacket();
  }
  Serial.println(pakiet);
}

// ===================================================================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_WIBRACJA, OUTPUT);
  Wire.begin(PIN_SDA, PIN_SCL);
  if (!mpuStart()) Serial.println("Brak MPU-6050! Sprawdz SDA/SCL i adres.");

  // Na start połowa okna „z ruchem”, żeby opaska nie zaczynała od skrajności.
  for (int i = 0; i < OKNO_S; i++) ruchWSekundzie[i] = (i % 3 == 0);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);   // łączy się sama w tle
  wibruj(1);                          // sygnał: opaska działa
}

void loop() {
  static unsigned long tPomiar = 0, tSekunda = 0;
  if (millis() - tPomiar >= 20) {      // 50 pomiarów na sekundę
    tPomiar = millis();
    float odchylka = fabsf(mpuPrzyspieszenie() - 1.0);
    if (odchylka > maksOdchylka) maksOdchylka = odchylka;
  }
  if (millis() - tSekunda >= 1000) {
    tSekunda = millis();
    koniecSekundy();
  }
}
