// ===================================================================
//  SYSTEM RÓWNOWAGI KLASY – STACJA na Arduino Nano 33 BLE (zamiast ESP32-S3)
//  - POWIETRZE: DHT11/DHT22 (+ opcjonalnie gaz, deszcz)
//  - GWAR: czujnik dźwięku LM393 (wyjście cyfrowe) + listwa 8×WS2812
//  - RUCH: opaski Nano 33 BLE odbierane przez Bluetooth (do 2 sztuk)
//  Co RAPORT_MS (5 s) wysyła linie S,... i O,... przewodem (Serial1, pin TX, 9600, z sumą "*HH") do mostu ESP8266.
//  Nano 33 BLE: wszystkie piny 3,3 V, NIE są odporne na 5 V!
//  Wgranie: pio run -e nano33ble_stacja -t upload
// ===================================================================
#include <Arduino.h>
#include <ArduinoBLE.h>
#include <DHT.h>
#include <Adafruit_NeoPixel.h>
#include "opaska_ble.h"
#include "linia.h"

// Wywołanie Bluetooth dłuższe niż 300 ms trafia do logu: stopScan() czeka ok. 1 s na odpowiedź
// radia (a w ArduinoBLE 1.5 także scanForUuid() 2 s), a w tym czasie stacja nie wysyła danych.
// Używamy ArduinoBLE 1.3.7 (platformio.ini): z 1.5.0 skanowanie w ogóle nie znajdowało opaski.
#define WOLNE_BLE(x) do { unsigned long _t = millis(); x; unsigned long _d = millis() - _t; \
  if (_d > 300) { Serial.print("[wolne BLE] " #x ": "); Serial.print(_d); Serial.println(" ms"); } } while (0)

// ----------------------------- PINY --------------------------------
#define PIN_DHT        2    // SIG czujnika temperatury i wilgotności (zasilanie 3V3)
#define PIN_DZWIEK     3    // OUT czujnika dźwięku LM393 (zasilanie 3V3)
#define PIN_LISTWA     6    // DIN listwy 8×WS2812 (nie PIN_LED: ta nazwa to dioda L płytki)
// Opcjonalne: -1 = nie podłączone.
#define PIN_GAZ        -1   // np. A0. Czujnik gazu daje do 5 V: DZIELNIK 220 Ω + 330 Ω!
#define PIN_DESZCZ     -1   // np. A1. Czujnik deszczu zasilany z 3V3
// Do ekranu: TX (D1) -> konwerter poziomów -> D0 (RX) w UNO R4, GND wspólne.

// ------------------- PROGI (stroić przez Serial!) -------------------
const float TEMP_ZIMNO  = 19.0;   // °C, poniżej: zamykamy okno
const float TEMP_DUSZNO = 25.0;   // °C, powyżej: otwieramy okno
const int   GAZ_OTWORZ  = 320;    // wzrost odczytu gazu (0–4095) ponad kalibrację
const int   GAZ_ZAMKNIJ = 160;
const int   DESZCZ_PROG = 2000;   // mokry czujnik daje NISKI odczyt (0–4095)
const float GWAR_CISZA  = 2.0;    // % ponad tło: poniżej = martwa cisza
const float GWAR_CHAOS  = 25.0;   // % ponad tło: powyżej = chaos
const int   JASNOSC_LED = 40;

// ---------------------------- OBIEKTY ------------------------------
DHT dht22(PIN_DHT, DHT22), dht11(PIN_DHT, DHT11);
DHT *dht = &dht22;
Adafruit_NeoPixel listwa(8, PIN_LISTWA, NEO_GRB + NEO_KHZ800);

// ----------------------------- STAN --------------------------------
float temperatura = NAN, wilgotnosc = NAN;
int gazBaza = 0, gazWzrost = 0, deszcz = 4095;
bool oknoOtwarte = false;
const char *powodOkna = "start";
int wagaPowietrze = 0, wagaGwar = 0;
int dzwiekSpoczynek = HIGH;
float gwarTlo = 0, gwarProc = 0, gwarGladki = 0;

// ----------------------------- OPASKI ------------------------------
const int MAKS_OPASEK = 1;   // jedna opaska: przy połączonej nie skanujemy dalej (ArduinoBLE gubi wtedy połączenie)
struct Opaska {
  BLEDevice urzadzenie;
  BLECharacteristic dane;
  PakietOpaski pakiet = {};
  unsigned long czas = 0;   // millis() ostatniego pakietu (0 = wolne miejsce)
  unsigned long tOdczyt = 0;
  bool zajeta = false;
};
Opaska opaski[MAKS_OPASEK];

bool opaskaAktywna(const Opaska &o) { return o.zajeta && o.czas && millis() - o.czas < 5000; }

// ===================================================================
//  GWAR: % czasu z dźwiękiem w oknie 50 ms. Nic nie jest nagrywane.
// ===================================================================
float procentDzwieku() {
  int aktywne = 0, wszystkie = 0;
  unsigned long start = millis();
  while (millis() - start < 50) {
    if (digitalRead(PIN_DZWIEK) != dzwiekSpoczynek) aktywne++;
    wszystkie++;
    delayMicroseconds(200);
  }
  return wszystkie ? aktywne * 100.0f / wszystkie : 0;
}

void kalibracja() {
  Serial.println("Kalibracja 3 s: prosze o cisze...");
  int wysokie = 0;
  for (int i = 0; i < 500; i++) { wysokie += digitalRead(PIN_DZWIEK); delay(1); }
  dzwiekSpoczynek = wysokie > 250 ? HIGH : LOW;
  float suma = 0;
  long sumaGaz = 0;
  for (int i = 0; i < 40; i++) {
    suma += procentDzwieku();
    if (PIN_GAZ >= 0) sumaGaz += analogRead(PIN_GAZ);
    delay(25);
  }
  gwarTlo = suma / 40;
  gazBaza = PIN_GAZ >= 0 ? sumaGaz / 40 : 0;
  Serial.print("Kalibracja: LM393 w ciszy="); Serial.print(dzwiekSpoczynek ? "HIGH" : "LOW");
  Serial.print(", tlo="); Serial.print(gwarTlo, 1); Serial.print("%, gazBaza="); Serial.println(gazBaza);
}

void wagaGwaru() {
  gwarProc = max(0.0f, procentDzwieku() - gwarTlo);
  gwarGladki = 0.9f * gwarGladki + 0.1f * gwarProc;

  float d = gwarGladki, srodek = (GWAR_CISZA + GWAR_CHAOS) / 2;
  if (d < GWAR_CISZA)      wagaGwar = -constrain((int)((GWAR_CISZA - d) / GWAR_CISZA * 100), 0, 100);
  else if (d > GWAR_CHAOS) wagaGwar = constrain((int)((d - GWAR_CHAOS) * 3 + 50), 0, 100);
  else                     wagaGwar = (int)((d - srodek) / (GWAR_CHAOS - srodek) * 50);

  int ile = constrain((int)(d / (GWAR_CHAOS * 1.3f) * 8 + 0.5f), 1, 8);
  uint32_t kolor = d < GWAR_CISZA ? listwa.Color(0, 0, 255)
                 : d > GWAR_CHAOS ? listwa.Color(255, 0, 0)
                                  : listwa.Color(0, 255, 0);
  listwa.clear();
  for (int i = 0; i < ile; i++) listwa.setPixelColor(i, kolor);
  listwa.show();
}

// ===================================================================
//  POWIETRZE (-100 duszno ... 0 dobrze ... +100 zimno/deszcz)
// ===================================================================
void czytajDht() {
  float t = dht->readTemperature(), h = dht->readHumidity();
  if (isnan(t)) {                      // może to drugi typ czujnika? przełącz i spróbuj następnym razem
    dht = (dht == &dht22) ? &dht11 : &dht22;
    dht->begin();
    return;
  }
  temperatura = t;
  wilgotnosc = h;
}

void wagaPowietrza() {
  czytajDht();
  if (PIN_GAZ >= 0) gazWzrost = analogRead(PIN_GAZ) - gazBaza;
  if (PIN_DESZCZ >= 0) deszcz = analogRead(PIN_DESZCZ);
  float t = isnan(temperatura) ? 21 : temperatura;

  bool pada = PIN_DESZCZ >= 0 && deszcz < DESZCZ_PROG;
  bool zimno = t < TEMP_ZIMNO;
  bool duszno = gazWzrost > GAZ_OTWORZ || t > TEMP_DUSZNO;
  bool czysto = gazWzrost < GAZ_ZAMKNIJ && t < TEMP_DUSZNO - 1;

  if (pada)        { oknoOtwarte = false; powodOkna = "deszcz"; }
  else if (zimno)  { oknoOtwarte = false; powodOkna = "zimno";  }
  else if (duszno) { oknoOtwarte = true;  powodOkna = "duszno"; }
  else if (czysto) { oknoOtwarte = false; powodOkna = "OK";     }

  int duchota = constrain((int)map(gazWzrost, 0, GAZ_OTWORZ * 2, 0, 100), 0, 100);
  duchota = max(duchota, (int)constrain((t - 22) * 20, 0, 100));
  int zewn = max(pada ? 100 : 0, (int)constrain((21 - t) * 25, 0, 100));
  wagaPowietrze = constrain(zewn - duchota, -100, 100);
}

// ===================================================================
//  BLUETOOTH: szukanie, łączenie i odbiór opasek (Nano = centrala BLE)
// ===================================================================
bool skanuje = false;
bool bleDziala = false;                // false: BLE.begin() się nie udał, nie dotykamy Bluetooth
unsigned long tOstatniaOpaska = 0;     // kiedy ostatnio jakaś opaska była połączona / znaleziona
int nieudaneLaczenia = 0;              // z rzędu; zerowane po udanym połączeniu

// UWAGA: na Nano 33 BLE BLE.end() + BLE.begin() NIE działa (begin zwraca błąd, sprawdzone
// z ArduinoBLE 1.5.0), a każde późniejsze wywołanie Bluetooth czeka 1 s na odpowiedź, co blokowało
// wysyłkę danych na 2–4 s. Dlatego nie wyłączamy Bluetooth: zwykle wystarczy zacząć skanowanie od nowa,
// a gdy Bluetooth naprawdę utknie, restartujemy całą stację z zachowaną kalibracją.

// Kalibracja przetrwa programowy restart w rejestrze GPREGRET2 procesora nRF52840: rejestr
// zachowuje wartość przy restarcie (także przez bootloader, który używa tylko GPREGRET),
// a po włączeniu zasilania ma 0, więc wtedy stacja kalibruje się normalnie.
// Bity: 7 = zapisane, 6 = stan czujnika dźwięku w ciszy, 0–5 = tło gwaru co 0,5 % (0–31,5 %).
// (Zmienna w RAM .noinit nie działa: bootloader zamazuje RAM, sprawdzone na sprzęcie.)
void zapiszKalibracje() {
  uint32_t tlo = constrain((int)lroundf(gwarTlo * 2), 0, 63);
  NRF_POWER->GPREGRET2 = 0x80 | (dzwiekSpoczynek == HIGH ? 0x40 : 0) | tlo;
}

bool wczytajKalibracje() {
  uint32_t r = NRF_POWER->GPREGRET2 & 0xFF;
  NRF_POWER->GPREGRET2 = 0;            // jednorazowo: następny zwykły start kalibruje normalnie
  if (!(r & 0x80)) return false;
  dzwiekSpoczynek = (r & 0x40) ? HIGH : LOW;
  gwarTlo = (r & 0x3F) / 2.0f;
  if (PIN_GAZ >= 0) {                  // czujnik gazu nie wymaga ciszy: szybki pomiar bazy
    long suma = 0;
    for (int i = 0; i < 40; i++) suma += analogRead(PIN_GAZ);
    gazBaza = suma / 40;
  }
  return true;
}

void restartStacji(const char *powod) {
  Serial.print("Bluetooth utknal ("); Serial.print(powod);
  Serial.println("): restart stacji, kalibracja zostaje");
  zapiszKalibracje();
  delay(50);                           // niech log i ostatnia linia wyjdą z buforów
  NVIC_SystemReset();
}

int ilePolaczonych() {
  int n = 0;
  for (auto &o : opaski) if (o.zajeta) n++;
  return n;
}

// Rozłącza opaski i zaczyna skanowanie od nowa, bez wyłączania Bluetooth.
void restartSkanu(const char *powod) {
  Serial.print("Bluetooth: skanuje od nowa ("); Serial.print(powod); Serial.println(")");
  if (skanuje) WOLNE_BLE(BLE.stopScan());
  for (auto &o : opaski) {
    if (o.zajeta) o.urzadzenie.disconnect();
    o.zajeta = false;
  }
  skanuje = false;
  tOstatniaOpaska = millis();
}

void polacz(BLEDevice d) {
  int wolne = -1;
  for (int i = 0; i < MAKS_OPASEK; i++) if (!opaski[i].zajeta) { wolne = i; break; }
  if (wolne < 0) return;

  Serial.print("Lacze z "); Serial.print(d.localName()); Serial.println("...");
  tOstatniaOpaska = millis();
  if (!d.connect()) {
    nieudaneLaczenia++;
    Serial.print("  nie udalo sie ("); Serial.print(nieudaneLaczenia); Serial.println(". raz z rzedu)");
    if (ilePolaczonych() == 0) {
      // ArduinoBLE po nieudanym łączeniu potrafi przestać znajdować opaskę: najpierw nowy skan,
      // a jeśli to nie pomogło i znów się nie udało, restart całej stacji.
      if (nieudaneLaczenia >= 2) restartStacji("2 nieudane laczenia");
      else restartSkanu("nieudane laczenie");
    }
    return;
  }
  nieudaneLaczenia = 0;
  if (!d.discoverAttributes()) { Serial.println("  brak uslug, rozlaczam"); d.disconnect(); return; }
  BLECharacteristic c = d.characteristic(OPASKA_UUID_DANYCH);
  if (!c || !c.canSubscribe() || !c.subscribe()) {
    Serial.println("  brak danych opaski, rozlaczam");
    d.disconnect();
    return;
  }
  Opaska &o = opaski[wolne];
  o.urzadzenie = d;
  o.dane = c;
  o.czas = millis();
  o.zajeta = true;
  Serial.println("  polaczono");
}

void obsluzBluetooth() {
  if (!bleDziala) return;              // bez działającego Bluetooth każde wywołanie blokuje na 1 s
  WOLNE_BLE(BLE.poll());               // obsługa zdarzeń Bluetooth (powiadomienia, rozłączenia)
  int zajete = 0;
  for (auto &o : opaski) {
    if (!o.zajeta) continue;
    if (!o.urzadzenie.connected()) {
      Serial.println("Opaska rozlaczona");
      o.zajeta = false;
      continue;
    }
    if (millis() - o.czas > 8000) {    // połączona, ale milczy: zrywamy
      Serial.println("Opaska milczy od 8 s, rozlaczam");
      o.urzadzenie.disconnect();
      o.zajeta = false;
      continue;
    }
    bool nowe = o.dane.valueUpdated();   // powiadomienie (w ArduinoBLE-centrali bywa zawodne)
    if (!nowe && millis() - o.tOdczyt >= 1000) {   // więc dodatkowo czytamy sami co sekundę
      o.tOdczyt = millis();
      nowe = o.dane.read();
    }
    if (nowe && o.dane.valueLength() == sizeof(PakietOpaski)) {
      memcpy(&o.pakiet, o.dane.value(), sizeof(PakietOpaski));
      o.czas = millis();
    }
    zajete++;
  }

  if (zajete > 0) tOstatniaOpaska = millis();

  // Skanujemy bez przerwy (true = zgłaszaj każde ogłoszenie, także po rozłączeniu opaski).
  // Bez okresowego zatrzymywania i wznawiania skanu: każde takie wznowienie blokowało stację
  // na ok. 3 s (stopScan 1 s + scanForUuid 2 s, zmierzone), a co 10 s dawało przerwy na ekranie.
  if (zajete < MAKS_OPASEK) {
    if (!skanuje) {
      WOLNE_BLE(BLE.scanForUuid(OPASKA_UUID_USLUGI, true));
      skanuje = true;
    }
    BLEDevice d = BLE.available();
    if (d) {
      bool juz = false;                // ta sama opaska już połączona?
      for (auto &o : opaski) if (o.zajeta && o.urzadzenie.address() == d.address()) juz = true;
      if (!juz) {
        WOLNE_BLE(BLE.stopScan());
        skanuje = false;
        polacz(d);
      }
    }
  } else if (skanuje) {
    WOLNE_BLE(BLE.stopScan());
    skanuje = false;
  }
}

// ===================================================================
//  Wysyłka do UNO R4 (ekran) przewodem + log na USB
// ===================================================================
// Na przewód idzie linia z sumą kontrolną "*HH" (include/linia.h): most odrzuci przekłamane.
const unsigned long RAPORT_MS = 5000;   // co tyle wysyłamy dane na ekran (opaskę czytamy co 1 s)
const long PREDKOSC_PRZEWODU = 9600;   // ta sama w moście ESP8266; wolniej = mniej przekłamań

void wyslij(const char *linia) {
  char zSuma[128];
  strncpy(zSuma, linia, sizeof(zSuma) - 4);
  zSuma[sizeof(zSuma) - 4] = 0;
  dopiszSume(zSuma, sizeof(zSuma));
  Serial1.println(zSuma);
  Serial.println(linia);
}

void raport() {
  char linia[120];
  // S,temp×10,wilgotnosc,gwar%×10,wagaPowietrze,wagaGwar,okno(0/1),powod
  snprintf(linia, sizeof(linia), "S,%d,%d,%d,%d,%d,%d,%s",
           isnan(temperatura) ? -999 : (int)lroundf(temperatura * 10),
           isnan(wilgotnosc) ? -1 : (int)lroundf(wilgotnosc),
           (int)lroundf(gwarGladki * 10), wagaPowietrze, wagaGwar, oknoOtwarte, powodOkna);
  wyslij(linia);

  int ile = 0;
  for (auto &o : opaski) {
    if (!opaskaAktywna(o)) continue;
    ile++;
    PakietOpaski &p = o.pakiet;
    if (p.id == 0) continue;           // pusty pakiet tuż po połączeniu
    // O,id,waga,aktywnosc%,bezruch_s,kroki,kroki_na_min,dystans_cm
    snprintf(linia, sizeof(linia), "O,%u,%d,%u,%u,%lu,%u,%lu", p.id, p.waga, p.aktywnosc,
             p.bezruch_s, (unsigned long)p.kroki, p.kadencja, (unsigned long)p.dystans_cm);
    wyslij(linia);
  }
  Serial.print("  [DHT"); Serial.print(dht == &dht22 ? "22" : "11");
  Serial.print(", gwar teraz "); Serial.print(gwarProc, 1);
  Serial.print("%, opaski BLE: "); Serial.print(ile); Serial.println("]");
}

// ===================================================================
void setup() {
  Serial.begin(115200);                // USB: log (nie czekamy na komputer)
  Serial1.begin(PREDKOSC_PRZEWODU);    // TX (D1): do mostu ESP8266 (D5)
  pinMode(PIN_DZWIEK, INPUT);
  pinMode(LED_BUILTIN, OUTPUT);
  analogReadResolution(12);
  dht->begin();
  listwa.begin();
  listwa.setBrightness(JASNOSC_LED);
  listwa.fill(listwa.Color(255, 255, 255));   // krótki test: wszystkie diody białe
  listwa.show();

  bleDziala = BLE.begin();
  if (!bleDziala) Serial.println("Blad startu Bluetooth! (opaski nie beda dzialac, czujniki tak)");

  if (wczytajKalibracje()) {
    Serial.print("Start po restarcie: kalibracja zachowana, LM393 w ciszy=");
    Serial.print(dzwiekSpoczynek ? "HIGH" : "LOW");
    Serial.print(", tlo="); Serial.print(gwarTlo, 1); Serial.println("%");
  } else {
    delay(800);
    kalibracja();
  }
  // Pierwszy odczyt temperatury od razu, żeby pierwsze linie nie miały -999 (ekran pokazałby kreski).
  // Pierwsza próba może trafić w zły typ czujnika (DHT22/DHT11): czytajDht() wtedy przełącza typ.
  czytajDht();
  if (isnan(temperatura)) czytajDht();
  if (!isnan(temperatura)) wagaPowietrza();
  tOstatniaOpaska = millis();
}

void loop() {
  static unsigned long tPowietrze = 0, tRaport = 0;
  wagaGwaru();                         // ok. 50 ms: nadaje rytm pętli
  obsluzBluetooth();
  bool jakas = false;
  for (auto &o : opaski) if (opaskaAktywna(o)) jakas = true;
  digitalWrite(LED_BUILTIN, jakas);

  if (millis() - tPowietrze > 2000) { tPowietrze = millis(); wagaPowietrza(); }
  if (millis() - tRaport >= RAPORT_MS) { tRaport = millis(); raport(); }

  // Diagnostyka: słowo RESTART + Enter w monitorze portu = ten sam restart co przy zawieszonym
  // Bluetooth (sprawdzenie, że stacja wraca z zachowaną kalibracją). Całe słowo, a nie jedna
  // litera, żeby przypadkowe bajty (np. sondowanie portu przez system) nie restartowały stacji.
  static char polecenie[12];
  static int dl = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      polecenie[dl] = 0;
      if (strcmp(polecenie, "RESTART") == 0) restartStacji("polecenie RESTART z USB");
      dl = 0;
    } else if (dl < (int)sizeof(polecenie) - 1) {
      polecenie[dl++] = c;
    } else {
      dl = 0;
    }
  }
}
