// ===================================================================
//  SYSTEM RÓWNOWAGI KLASY – STACJA na Arduino Nano 33 BLE (zamiast ESP32-S3)
//  - POWIETRZE: DHT11/DHT22 (+ opcjonalnie gaz, deszcz)
//  - GWAR: czujnik dźwięku LM393 (wyjście cyfrowe) + listwa 8×WS2812
//  - RUCH: opaski Nano 33 BLE odbierane przez Bluetooth (do 2 sztuk)
//  Co sekundę wysyła linie S,... i O,... przewodem (Serial1, pin TX, 9600, z sumą "*HH") do mostu ESP8266.
//  Nano 33 BLE: wszystkie piny 3,3 V, NIE są odporne na 5 V!
//  Wgranie: pio run -e nano33ble_stacja -t upload
// ===================================================================
#include <Arduino.h>
#include <ArduinoBLE.h>
#include <DHT.h>
#include <Adafruit_NeoPixel.h>
#include "opaska_ble.h"
#include "linia.h"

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
unsigned long tOstatniaOpaska = 0;     // kiedy ostatnio jakaś opaska była połączona / znaleziona

int ilePolaczonych() {
  int n = 0;
  for (auto &o : opaski) if (o.zajeta) n++;
  return n;
}

// ArduinoBLE po nieudanym łączeniu potrafi przestać skanować do restartu: restartujemy sam Bluetooth.
void restartBle(const char *powod) {
  Serial.print("Restart Bluetooth: "); Serial.println(powod);
  BLE.stopScan();
  for (auto &o : opaski) {
    if (o.zajeta) o.urzadzenie.disconnect();
    o.zajeta = false;
  }
  BLE.end();
  delay(200);
  if (!BLE.begin()) Serial.println("Blad startu Bluetooth!");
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
    Serial.println("  nie udalo sie");
    if (ilePolaczonych() == 0) restartBle("nieudane laczenie");
    return;
  }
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
  BLE.poll();                          // obsługa zdarzeń Bluetooth (powiadomienia, rozłączenia)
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
  else if (millis() - tOstatniaOpaska > 30000) { restartBle("30 s bez opaski"); return; }

  if (zajete < MAKS_OPASEK) {
    static unsigned long tSkan = 0;
    if (skanuje && millis() - tSkan > 10000) { BLE.stopScan(); skanuje = false; }   // świeży skan co 10 s
    if (!skanuje) {
      BLE.scanForUuid(OPASKA_UUID_USLUGI, true);   // true: zgłaszaj każde ogłoszenie (także po rozłączeniu)
      skanuje = true;
      tSkan = millis();
    }
    BLEDevice d = BLE.available();
    if (d) {
      bool juz = false;                // ta sama opaska już połączona?
      for (auto &o : opaski) if (o.zajeta && o.urzadzenie.address() == d.address()) juz = true;
      if (!juz) {
        BLE.stopScan();
        skanuje = false;
        polacz(d);
      }
    }
  } else if (skanuje) {
    BLE.stopScan();
    skanuje = false;
  }
}

// ===================================================================
//  Wysyłka do UNO R4 (ekran) przewodem + log na USB
// ===================================================================
// Na przewód idzie linia z sumą kontrolną "*HH" (include/linia.h): most odrzuci przekłamane.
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

  if (!BLE.begin()) Serial.println("Blad startu Bluetooth! (opaski nie beda dzialac)");

  delay(800);
  kalibracja();
}

void loop() {
  static unsigned long tPowietrze = 0, tRaport = 0;
  wagaGwaru();                         // ok. 50 ms: nadaje rytm pętli
  obsluzBluetooth();
  bool jakas = false;
  for (auto &o : opaski) if (opaskaAktywna(o)) jakas = true;
  digitalWrite(LED_BUILTIN, jakas);

  if (millis() - tPowietrze > 2000) { tPowietrze = millis(); wagaPowietrza(); }
  if (millis() - tRaport > 1000) { tRaport = millis(); raport(); }
}
