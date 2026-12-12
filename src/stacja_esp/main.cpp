// ===================================================================
//  SYSTEM RÓWNOWAGI KLASY – STACJA (ESP32-S3 DevKitC)
//  Wszystkie przewody idą tutaj (męskie szpilki = kable żeńsko-żeńskie).
//  - POWIETRZE: DHT11/DHT22 (+ opcjonalnie gaz, deszcz, serwo okna)
//  - GWAR: czujnik dźwięku LM393 (3 piny, wyjście cyfrowe) + listwa 8×WS2812
//  - RUCH: opaski Nano 33 BLE odbierane przez Bluetooth (do 2 sztuk)
//  Co sekundę wysyła wszystko przez Wi-Fi (UDP) do UNO R4 WiFi z ekranem.
// ===================================================================
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <DHT.h>
#include <Adafruit_NeoPixel.h>
#include <NimBLEDevice.h>
#include "config.h"
#include "opaska_ble.h"

// ----------------------------- PINY --------------------------------
// Podłączone teraz:
#define PIN_DHT        4    // DATA czujnika temperatury i wilgotności
#define PIN_DZWIEK     5    // OUT czujnika dźwięku LM393 (zasilanie 3V3!)
#define PIN_LED        7    // DIN listwy CJMCU-2812-8
// Opcjonalne: -1 = nie podłączone. Po podłączeniu wpisz numer pinu.
#define PIN_GAZ        -1   // np. 1 (ADC). Czujnik gazu daje do 5 V: DZIELNIK 220 Ω + 330 Ω!
#define PIN_DESZCZ     -1   // np. 2 (ADC). Czujnik deszczu zasilany z 3V3
#define PIN_OKNO       -1   // np. 15: serwo okna (sygnał), zasilanie serwa osobno, GND wspólne
#define PIN_WSKAZOWKA  -1   // np. 16: serwo wskazówki
#define PIN_BUZZER     -1   // np. 18

// ------------------- PROGI (stroić przez Serial!) -------------------
const float TEMP_ZIMNO  = 19.0;   // °C, poniżej: zamykamy okno
const float TEMP_DUSZNO = 25.0;   // °C, powyżej: otwieramy okno
const int   GAZ_OTWORZ  = 320;    // wzrost odczytu gazu (0–4095) ponad kalibrację
const int   GAZ_ZAMKNIJ = 160;
const int   DESZCZ_PROG = 2000;   // mokry czujnik daje NISKI odczyt (0–4095)

// Gwar z LM393: % czasu, w którym czujnik „słyszy” dźwięk ponad próg z potencjometru.
// Potencjometr na module ustaw tak, by dioda w ciszy NIE świeciła, a przy rozmowie mrugała.
const float GWAR_CISZA = 2.0;     // % ponad tło: poniżej = martwa cisza
const float GWAR_CHAOS = 25.0;    // % ponad tło: powyżej = chaos

const int OKNO_ZAMKNIETE = 0, OKNO_OTWARTE = 90;   // kąty serwa okna
const int JASNOSC_LED = 40;       // 0–255; mniej = mniejszy prąd z USB

// ---------------------------- OBIEKTY ------------------------------
DHT dht22(PIN_DHT, DHT22), dht11(PIN_DHT, DHT11);
DHT *dht = &dht22;
Adafruit_NeoPixel listwa(8, PIN_LED, NEO_GRB + NEO_KHZ800);
WiFiUDP udp;

// Serwo przez wbudowany PWM (LEDC): 50 Hz, impuls 0,5–2,5 ms = 0–180°.
// Rdzeń ESP32 3.x adresuje PWM numerem pinu, 2.x (PlatformIO espressif32 6.x) numerem kanału.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void serwoStart(int pin) { if (pin >= 0) ledcAttach(pin, 50, 14); }
void serwoPwm(int pin, uint32_t wypelnienie) { ledcWrite(pin, wypelnienie); }
#else
int kanalSerwa(int pin) { return pin == PIN_OKNO ? 0 : 1; }
void serwoStart(int pin) {
  if (pin < 0) return;
  ledcSetup(kanalSerwa(pin), 50, 14);
  ledcAttachPin(pin, kanalSerwa(pin));
}
void serwoPwm(int pin, uint32_t wypelnienie) { ledcWrite(kanalSerwa(pin), wypelnienie); }
#endif
void serwoUstaw(int pin, int kat) {
  if (pin < 0) return;
  uint32_t us = 500 + (uint32_t)constrain(kat, 0, 180) * 2000 / 180;
  serwoPwm(pin, us * 16384 / 20000);
}

// ----------------------------- STAN --------------------------------
float temperatura = NAN, wilgotnosc = NAN;
int gazBaza = 0, gazWzrost = 0, deszcz = 4095;
bool oknoOtwarte = false;
const char *powodOkna = "start";
int wagaPowietrze = 0, wagaGwar = 0;

int dzwiekSpoczynek = HIGH;       // stan wyjścia LM393 w ciszy (ustalany przy kalibracji)
float gwarTlo = 0, gwarProc = 0, gwarGladki = 0;
float katWskazowki = 90;

// ----------------------------- OPASKI ------------------------------
const int MAKS_OPASEK = 2;
struct Opaska {
  NimBLEClient *klient = nullptr;
  PakietOpaski dane = {};
  volatile unsigned long czas = 0;   // millis() ostatniego pakietu
};
Opaska opaski[MAKS_OPASEK];
const NimBLEAdvertisedDevice *doPolaczenia = nullptr;
portMUX_TYPE blokada = portMUX_INITIALIZER_UNLOCKED;

bool opaskaAktywna(const Opaska &o) { return o.czas && millis() - o.czas < 5000; }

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
  // Stan spoczynkowy wyjścia: ten, który przeważa w ciszy.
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
  Serial.printf("Kalibracja: LM393 w ciszy=%s, tlo=%.1f%%, gazBaza=%d\n",
                dzwiekSpoczynek ? "HIGH" : "LOW", gwarTlo, gazBaza);
  if (PIN_BUZZER >= 0) tone(PIN_BUZZER, 1500, 150);
}

void wagaGwaru() {
  gwarProc = max(0.0f, procentDzwieku() - gwarTlo);
  gwarGladki = 0.9f * gwarGladki + 0.1f * gwarProc;   // wygładzenie (~kilka sekund)

  float d = gwarGladki, srodek = (GWAR_CISZA + GWAR_CHAOS) / 2;
  if (d < GWAR_CISZA)      wagaGwar = -constrain((int)((GWAR_CISZA - d) / GWAR_CISZA * 100), 0, 100);
  else if (d > GWAR_CHAOS) wagaGwar = constrain((int)((d - GWAR_CHAOS) * 3 + 50), 0, 100);
  else                     wagaGwar = (int)((d - srodek) / (GWAR_CHAOS - srodek) * 50);

  // Listwa: liczba diod = głośność, kolor = strefa.
  int ile = constrain((int)(d / (GWAR_CHAOS * 1.3f) * 8 + 0.5f), 1, 8);
  uint32_t kolor = d < GWAR_CISZA ? listwa.Color(0, 0, 255)    // niebieski: cisza
                 : d > GWAR_CHAOS ? listwa.Color(255, 0, 0)    // czerwony: chaos
                                  : listwa.Color(0, 255, 0);   // zielony: praca
  listwa.clear();
  for (int i = 0; i < ile; i++) listwa.setPixelColor(i, kolor);
  listwa.show();
}

// ===================================================================
//  POWIETRZE (-100 duszno ... 0 dobrze ... +100 zimno/deszcz)
// ===================================================================
void czytajDht() {
  float t = dht->readTemperature(), h = dht->readHumidity();
  if (isnan(t) && dht == &dht22) {           // może to DHT11? spróbuj drugiego typu
    dht = &dht11;
    dht->begin();
    return;
  }
  if (isnan(t) && dht == &dht11) { dht = &dht22; dht->begin(); return; }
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
  serwoUstaw(PIN_OKNO, oknoOtwarte ? OKNO_OTWARTE : OKNO_ZAMKNIETE);

  int duchota = constrain((int)map(gazWzrost, 0, GAZ_OTWORZ * 2, 0, 100), 0, 100);
  duchota = max(duchota, (int)constrain((t - 22) * 20, 0, 100));
  int zewn = max(pada ? 100 : 0, (int)constrain((21 - t) * 25, 0, 100));
  wagaPowietrze = constrain(zewn - duchota, -100, 100);
}

// ===================================================================
//  BLUETOOTH: szukanie i odbiór opasek
// ===================================================================
void przyPakiecie(NimBLERemoteCharacteristic *ch, uint8_t *dane, size_t dl, bool) {
  if (dl != sizeof(PakietOpaski)) return;
  NimBLEClient *k = ch->getClient();
  for (auto &o : opaski) {
    if (o.klient == k) {
      portENTER_CRITICAL(&blokada);
      memcpy(&o.dane, dane, dl);
      o.czas = millis();
      portEXIT_CRITICAL(&blokada);
    }
  }
}

class Skaner : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice *d) override {
    if (!doPolaczenia && d->isAdvertisingService(NimBLEUUID(OPASKA_UUID_USLUGI))) {
      doPolaczenia = d;
      NimBLEDevice::getScan()->stop();
    }
  }
  void onScanEnd(const NimBLEScanResults &, int) override {}
};
Skaner skaner;

void polaczOpaske() {
  const NimBLEAdvertisedDevice *d = doPolaczenia;
  doPolaczenia = nullptr;
  int wolne = -1;
  for (int i = 0; i < MAKS_OPASEK; i++)
    if (!opaski[i].klient || !opaski[i].klient->isConnected()) { wolne = i; break; }
  if (wolne < 0) return;

  Opaska &o = opaski[wolne];
  if (!o.klient) {
    o.klient = NimBLEDevice::createClient();
    o.klient->setConnectTimeout(5000);   // domyślnie 30 s: tyle stałaby pętla, gdy opaska zniknie
  }
  Serial.printf("Lacze z %s...\n", d->getName().c_str());
  if (!o.klient->connect(d)) { Serial.println("  nie udalo sie"); return; }
  NimBLERemoteService *s = o.klient->getService(OPASKA_UUID_USLUGI);
  NimBLERemoteCharacteristic *c = s ? s->getCharacteristic(OPASKA_UUID_DANYCH) : nullptr;
  if (!c || !c->canNotify() || !c->subscribe(true, przyPakiecie)) {
    Serial.println("  brak danych opaski, rozlaczam");
    o.klient->disconnect();
    return;
  }
  o.czas = millis();
  Serial.println("  polaczono");
}

void obsluzBluetooth() {
  if (doPolaczenia) polaczOpaske();
  for (auto &o : opaski) {             // połączona, ale milczy: zrywamy, żeby opaska ogłosiła się od nowa
    if (o.klient && o.klient->isConnected() && millis() - o.czas > 8000) {
      Serial.println("Opaska milczy od 8 s, rozlaczam");
      o.klient->disconnect();
    }
  }
  int polaczone = 0;
  for (auto &o : opaski) if (o.klient && o.klient->isConnected()) polaczone++;
  NimBLEScan *scan = NimBLEDevice::getScan();
  if (polaczone < MAKS_OPASEK && !scan->isScanning() && !doPolaczenia) scan->start(0, false, true);
}

// ===================================================================
//  Wysyłka do UNO R4 (ekran) i log na Serial
// ===================================================================
void wyslijUdp(const char *linia) {
  if (WiFi.status() != WL_CONNECTED) return;
  udp.beginPacket(HUB_IP, UDP_PORT);
  udp.print(linia);
  udp.endPacket();
}

void raport() {
  char linia[120];
  // S,temp×10,wilgotnosc,gwar%×10,wagaPowietrze,wagaGwar,okno(0/1),powod
  snprintf(linia, sizeof(linia), "S,%d,%d,%d,%d,%d,%d,%s",
           isnan(temperatura) ? -999 : (int)lroundf(temperatura * 10),
           isnan(wilgotnosc) ? -1 : (int)lroundf(wilgotnosc),
           (int)lroundf(gwarGladki * 10), wagaPowietrze, wagaGwar, oknoOtwarte, powodOkna);
  wyslijUdp(linia);
  Serial.println(linia);

  for (auto &o : opaski) {
    if (!opaskaAktywna(o)) continue;
    PakietOpaski p;
    portENTER_CRITICAL(&blokada);
    p = o.dane;
    portEXIT_CRITICAL(&blokada);
    // O,id,waga,aktywnosc%,bezruch_s,kroki,kroki_na_min,dystans_cm (jak odbiornik_ble)
    snprintf(linia, sizeof(linia), "O,%u,%d,%u,%u,%lu,%u,%lu", p.id, p.waga, p.aktywnosc,
             p.bezruch_s, (unsigned long)p.kroki, p.kadencja, (unsigned long)p.dystans_cm);
    wyslijUdp(linia);
    Serial.println(linia);
  }
  int bleOk = 0;
  for (auto &o : opaski) if (o.klient && o.klient->isConnected()) bleOk++;
  Serial.printf("  [DHT%s, gwar teraz %.1f%%, Wi-Fi %s, opaski BLE: %d]\n", dht == &dht22 ? "22" : "11",
                gwarProc, WiFi.status() == WL_CONNECTED ? "OK" : "brak (czy UNO wlaczone?)", bleOk);
}

int wagaRuchu() {   // do wskazówki: pierwsza aktywna opaska
  for (auto &o : opaski) if (opaskaAktywna(o)) return o.dane.waga;
  return 0;
}

// ===================================================================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_DZWIEK, INPUT);
  analogReadResolution(12);
  dht->begin();
  listwa.begin();
  listwa.setBrightness(JASNOSC_LED);
  listwa.fill(listwa.Color(255, 255, 255));   // krótki test: wszystkie diody białe
  listwa.show();
  serwoStart(PIN_OKNO);      serwoUstaw(PIN_OKNO, OKNO_ZAMKNIETE);
  serwoStart(PIN_WSKAZOWKA); serwoUstaw(PIN_WSKAZOWKA, 90);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);      // sieć tworzy UNO R4; łączy się w tle

  NimBLEDevice::init("Stacja");
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&skaner, false);
  scan->setActiveScan(true);

  delay(800);
  kalibracja();
}

void loop() {
  static unsigned long tPowietrze = 0, tRaport = 0;
  wagaGwaru();                           // ok. 50 ms: nadaje rytm pętli
  obsluzBluetooth();

  if (millis() - tPowietrze > 2000) { tPowietrze = millis(); wagaPowietrza(); }
  if (millis() - tRaport > 1000) { tRaport = millis(); raport(); }

  if (PIN_WSKAZOWKA >= 0) {              // wskazówka pokazuje wagę ruchu, gdy jest opaska
    float cel = 90 + wagaRuchu() * 0.7f;
    katWskazowki += (cel - katWskazowki) * 0.15f;
    serwoUstaw(PIN_WSKAZOWKA, (int)katWskazowki);
  }
}
