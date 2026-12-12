// ===================================================================
//  SYSTEM RÓWNOWAGI KLASY – OPASKA NA RĘKĘ (Arduino Nano 33 BLE Sense Rev2)
//  Akcelerometr BMI270 na płytce + (opcjonalnie) silniczek wibracyjny.
//  Liczy: aktywność (% sekund z ruchem), kroki, kadencję, dystans.
//  Wysyła co sekundę przez Bluetooth LE do UNO R4 WiFi.
//  Bez lokalizacji, bez imion, bez zapisu: tylko liczby o ruchu.
// ===================================================================
#include <Arduino.h>
#include <ArduinoBLE.h>
#include <Arduino_BMI270_BMM150.h>
#include "config.h"
#include "opaska_ble.h"

// ----------------------------- USTAWIENIA --------------------------
#define OPASKA_ID      1      // druga opaska: 2
#define PIN_WIBRACJA   2      // D2 -> rezystor 660 Ω -> baza tranzystora NPN
const float DLUGOSC_KROKU_M = 0.65;  // ok. 0,41 × wzrost; dziecko ok. 0,5–0,6 m

// --- czasy (TRYB_DEMO z config.h skraca je do pokazu) ---
#if TRYB_DEMO
const int OKNO_S         = 60;        // z ilu ostatnich sekund liczymy aktywność
const int LIMIT_BEZRUCHU = 30;        // po tylu sekundach bezruchu: wibracja
#else
const int OKNO_S         = 600;       // 10 minut
const int LIMIT_BEZRUCHU = 20 * 60;   // 20 minut
#endif
const float PROG_RUCHU = 0.08;        // g: odchyłka od 1 g uznawana za ruch
const int   AKT_CHAOS  = 60;          // % sekund z ruchem: powyżej = chaos

// --- wykrywanie kroków (stroić według monitora portu) ---
const float PROG_KROKU_GORA = 0.12;   // g ponad średnią: początek uderzenia kroku
const float PROG_KROKU_DOL  = 0.03;   // g: sygnał musi opaść poniżej, by liczyć następny
const unsigned long KROK_MIN_MS = 250;   // szybciej niż 4 kroki/s = drgania, nie kroki
const unsigned long KROK_MAX_MS = 2000;  // dłuższa przerwa = koniec serii
const int KROKI_DO_POTWIERDZENIA = 4;    // tyle kroków w rytmie, zanim zaczniemy liczyć
                                         // (gesty przy biurku nie tworzą serii)

// ----------------------------- STAN --------------------------------
BLEService usluga(OPASKA_UUID_USLUGI);
BLECharacteristic dane(OPASKA_UUID_DANYCH, BLERead | BLENotify, sizeof(PakietOpaski), true);
char nazwaBle[16];

bool  ruchWSekundzie[OKNO_S];
uint8_t krokiWSekundzie[60];
int   indeks = 0, indeks60 = 0;
int   sekundyBezruchu = 0;
float maksOdchylka = 0;
unsigned long ostatniaWibracja = 0;

float filtr = 1.0, srednia = 1.0;     // wygładzony sygnał i wolna średnia (|a| w g)
bool  wGorze = false;
unsigned long tOstatniKandydat = 0;
int   seria = 0;                      // ile kroków z rzędu w rytmie
uint32_t kroki = 0;
uint8_t  krokiTejSekundy = 0;

// --------------------------- WIBRACJA ------------------------------
void wibruj(int razy) {
  for (int i = 0; i < razy; i++) {
    digitalWrite(PIN_WIBRACJA, HIGH); delay(250);
    digitalWrite(PIN_WIBRACJA, LOW);  delay(200);
  }
}

// ---------------------------- KROKI --------------------------------
void dodajKroki(int ile) {
  kroki += ile;
  krokiTejSekundy += ile;
}

void kandydatNaKrok() {
  unsigned long teraz = millis();
  unsigned long dt = teraz - tOstatniKandydat;
  if (dt < KROK_MIN_MS) return;            // drganie tego samego uderzenia
  tOstatniKandydat = teraz;

  if (dt > KROK_MAX_MS) { seria = 1; return; }   // pierwszy krok nowej serii
  seria++;
  if (seria == KROKI_DO_POTWIERDZENIA) dodajKroki(KROKI_DO_POTWIERDZENIA);  // seria potwierdzona
  else if (seria > KROKI_DO_POTWIERDZENIA) dodajKroki(1);
}

void probka(float ax, float ay, float az) {
  float a = sqrtf(ax * ax + ay * ay + az * az);   // w spoczynku ok. 1,0 g

  // aktywność: największa odchyłka od 1 g w tej sekundzie
  float odchylka = fabsf(a - 1.0);
  if (odchylka > maksOdchylka) maksOdchylka = odchylka;

  // kroki: wygładzenie, odjęcie wolnej średniej, próg z histerezą
  filtr   += 0.35 * (a - filtr);
  srednia += 0.02 * (a - srednia);
  float d = filtr - srednia;
  if (!wGorze && d > PROG_KROKU_GORA) { wGorze = true; kandydatNaKrok(); }
  else if (wGorze && d < PROG_KROKU_DOL) wGorze = false;
}

// --------------------- OBLICZANIE WAGI RUCHU -----------------------
int aktywnoscProcent() {
  int ile = 0;
  for (int i = 0; i < OKNO_S; i++) ile += ruchWSekundzie[i];
  return ile * 100 / OKNO_S;
}

int kadencja() {
  int ile = 0;
  for (int i = 0; i < 60; i++) ile += krokiWSekundzie[i];
  return min(ile, 255);
}

int wagaRuchu(int akt) {
  if (sekundyBezruchu > LIMIT_BEZRUCHU / 3)
    return -constrain(sekundyBezruchu * 100 / LIMIT_BEZRUCHU, 0, 100);
  if (akt > AKT_CHAOS) return constrain((akt - AKT_CHAOS) * 100 / (100 - AKT_CHAOS), 0, 100);
  return 0;
}

void koniecSekundy() {
  bool ruch = maksOdchylka > PROG_RUCHU || krokiTejSekundy > 0;
  maksOdchylka = 0;
  ruchWSekundzie[indeks] = ruch;
  indeks = (indeks + 1) % OKNO_S;
  krokiWSekundzie[indeks60] = krokiTejSekundy;
  indeks60 = (indeks60 + 1) % 60;
  krokiTejSekundy = 0;
  sekundyBezruchu = ruch ? 0 : sekundyBezruchu + 1;

  PakietOpaski p;
  p.id         = OPASKA_ID;
  p.aktywnosc  = aktywnoscProcent();
  p.waga       = wagaRuchu(p.aktywnosc);
  p.kadencja   = kadencja();
  p.bezruch_s  = min(sekundyBezruchu, 65535);
  p.kroki      = kroki;
  p.dystans_cm = (uint32_t)(kroki * DLUGOSC_KROKU_M * 100.0f);
  dane.writeValue((uint8_t *)&p, sizeof(p));   // odbiornik dostaje powiadomienie

  // Korekta: przypomnienie na nadgarstku, potem co minutę, dopóki bezruch trwa.
  if (sekundyBezruchu >= LIMIT_BEZRUCHU && millis() - ostatniaWibracja > 60000) {
    wibruj(3);
    ostatniaWibracja = millis();
  }

  // R,waga,aktywnosc%,sekundy_bezruchu,kroki,kroki_na_min,dystans_m
  char linia[64];
  snprintf(linia, sizeof(linia), "R,%d,%d,%d,%lu,%d,%lu.%lu%s",
           p.waga, p.aktywnosc, p.bezruch_s, (unsigned long)p.kroki, p.kadencja,
           (unsigned long)(p.dystans_cm / 100), (unsigned long)(p.dystans_cm % 100 / 10),
           BLE.connected() ? "" : "  (brak polaczenia BLE)");
  Serial.println(linia);
}

// ===================================================================
void setup() {
  Serial.begin(115200);               // nie czekamy na USB: opaska działa też z baterii
  pinMode(PIN_WIBRACJA, OUTPUT);
  pinMode(LED_BUILTIN, OUTPUT);

  if (!IMU.begin()) {
    // Bez akcelerometru opaska nie ma sensu: miga szybko diodą.
    while (true) {
      Serial.println("Brak akcelerometru BMI270!");
      digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
      delay(150);
    }
  }

  for (int i = 0; i < OKNO_S; i++) ruchWSekundzie[i] = (i % 3 == 0);  // start ze środka wagi

  if (!BLE.begin()) {
    Serial.println("Blad startu Bluetooth!");
  } else {
    snprintf(nazwaBle, sizeof(nazwaBle), "Opaska-%d", OPASKA_ID);
    BLE.setLocalName(nazwaBle);
    BLE.setDeviceName(nazwaBle);
    BLE.setAdvertisedService(usluga);
    usluga.addCharacteristic(dane);
    BLE.addService(usluga);
    PakietOpaski p = {};
    p.id = OPASKA_ID;
    dane.writeValue((uint8_t *)&p, sizeof(p));
    BLE.advertise();
  }
  wibruj(1);                          // sygnał: opaska działa
}

void loop() {
  static unsigned long tPomiar = 0, tSekunda = 0;
  static bool bylaPolaczona = false;
  BLE.poll();
  bool polaczona = BLE.connected();
  digitalWrite(LED_BUILTIN, polaczona);         // dioda świeci = połączona z odbiornikiem
  if (polaczona != bylaPolaczona) {
    bylaPolaczona = polaczona;
    Serial.println(polaczona ? "BLE: polaczono" : "BLE: rozlaczono, ogłaszam się ponownie");
    if (!polaczona) BLE.advertise();            // po zerwaniu od razu wracamy do ogłaszania
  }
  // Bezpiecznik: nieudane łączenie potrafi wyłączyć ogłaszanie bez zmiany stanu "połączona".
  static unsigned long tOgloszenie = 0;
  if (!polaczona && millis() - tOgloszenie > 3000) {
    tOgloszenie = millis();
    BLE.advertise();
  }

  if (millis() - tPomiar >= 20) {      // 50 pomiarów na sekundę
    tPomiar = millis();
    float x, y, z;
    if (IMU.accelerationAvailable() && IMU.readAcceleration(x, y, z)) probka(x, y, z);
  }
  if (millis() - tSekunda >= 1000) {
    tSekunda = millis();
    koniecSekundy();
  }
}
