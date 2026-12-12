// ===================================================================
//  SYSTEM RÓWNOWAGI KLASY – CENTRALA (Arduino UNO R4 WiFi)
//  Trzy wagi: POWIETRZE, GWAR, RUCH (z opaski na ESP32-S3)
//  Każda waga daje liczbę od -100 do +100: 0 = złoty środek,
//  -100 = skrajność 1 (lewa strona tarczy), +100 = skrajność 2 (prawa).
// ===================================================================
#include <Arduino.h>
#include <WiFiS3.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <Servo.h>
#include <Adafruit_NeoPixel.h>
#include "config.h"

// ----------------------------- PINY --------------------------------
#define PIN_DHT        2    // DHT22 (dokładniejszy niż DHT11)
#define PIN_PRZYCISK   3    // drugi pin przycisku do GND
#define PIN_LED        6    // listwa RGB 8 diod (WS2812), wejście DIN
#define PIN_BUZZER     7    // buzzer bez generatora
#define PIN_OKNO       9    // serwo MG995 – okno
#define PIN_WSKAZOWKA  10   // serwo SG90 – wskazówka „wagi”
#define PIN_MIKROFON   A0   // wyjście ANALOGOWE (AO) modułu mikrofonu
#define PIN_GAZ        A1   // czujnik gazu – wyjście analogowe
#define PIN_SMOG       A2   // czujnik smogu – wyjście analogowe
#define PIN_DESZCZ     A3   // czujnik deszczu – wyjście analogowe (AO)
// LCD 2x16 I2C: SDA/SCL (piny obok AREF)

// ------------------- PROGI (stroić przez Serial!) -------------------
const float TEMP_ZIMNO   = 19.0;  // °C, poniżej: zamykamy okno
const float TEMP_DUSZNO  = 25.0;  // °C, powyżej: otwieramy okno
const float GRZEJ_WYL    = 20.5;  // °C: nagrzewnica wyłącza się powyżej (włącza poniżej TEMP_ZIMNO)
const int   GAZ_OTWORZ   = 80;    // wzrost odczytu gazu ponad poziom z kalibracji
const int   GAZ_ZAMKNIJ  = 40;    // histereza: zamykamy, gdy spadnie poniżej
const int   SMOG_PROG    = 600;   // surowy odczyt czujnika smogu (0–1023)
const int   DESZCZ_PROG  = 500;   // mokry czujnik daje NISKI odczyt

const float GWAR_CISZA   = 4.0;   // dB ponad tło z kalibracji: poniżej = martwa cisza
const float GWAR_CHAOS   = 18.0;  // dB ponad tło: powyżej = chaos

const int OKNO_ZAMKNIETE = 0;     // kąty serwa okna
const int OKNO_OTWARTE   = 90;

// ---------------------------- OBIEKTY ------------------------------
LiquidCrystal_I2C lcd(0x27, 16, 2);     // jeśli ekran pusty, spróbuj 0x3F
DHT dht(PIN_DHT, DHT22);
Servo okno, wskazowka;
Adafruit_NeoPixel listwa(8, PIN_LED, NEO_GRB + NEO_KHZ800);
WiFiUDP udp;

// ----------------------------- STAN --------------------------------
enum Tryb { POWIETRZE, GWAR, RUCH };
Tryb tryb = POWIETRZE;
const char* NAZWY[] = {"POWIETRZE", "GWAR", "RUCH"};

float temperatura = 21, wilgotnosc = 40;
int gazBaza = 0, gazWzrost = 0, smog = 0, deszcz = 1023;
bool oknoOtwarte = false;
bool grzanie = false;       // nagrzewnica na wykonawcy (ESP8266)
unsigned long ostatniWykonawca = 0;
const char* powodOkna = "start";

float gwarTlo = 5;          // amplituda tła z kalibracji
float gwarDb = 0, gwarDbGladki = 0;

int ruchWaga = 0, ruchAktywnosc = 0, ruchBezruchS = 0;
unsigned long ostatniPakiet = 0;

int wagaPowietrze = 0, wagaGwar = 0;
float katWskazowki = 90;

// ===================================================================
// Pomiar mikrofonu: amplituda (szczyt-szczyt) w oknie 50 ms.
// Nic nie jest nagrywane ani zapisywane – liczymy tylko JEDNĄ liczbę.
// ===================================================================
int amplitudaMikrofonu() {
  int mn = 1023, mx = 0;
  unsigned long start = millis();
  while (millis() - start < 50) {
    int v = analogRead(PIN_MIKROFON);
    if (v < mn) mn = v;
    if (v > mx) mx = v;
  }
  return mx - mn;
}

void kalibracja() {
  lcd.clear();
  lcd.print("Kalibracja 5 s");
  lcd.setCursor(0, 1);
  lcd.print("Prosze o cisze..");
  long sumaGaz = 0, sumaMic = 0;
  const int N = 50;
  for (int i = 0; i < N; i++) {
    sumaGaz += analogRead(PIN_GAZ);
    sumaMic += amplitudaMikrofonu();   // 50 x 50 ms = 2,5 s
    delay(50);
  }
  gazBaza = sumaGaz / N;
  gwarTlo = max(2.0f, (float)sumaMic / N);
  Serial.print("Kalibracja: gazBaza="); Serial.print(gazBaza);
  Serial.print(" gwarTlo="); Serial.println(gwarTlo);
  tone(PIN_BUZZER, 1500, 150);
  lcd.clear();
}

// ===================================================================
// WAGA 1: POWIETRZE (-100 duszno ... 0 dobrze ... +100 smog/zimno)
// ===================================================================
void wagaPowietrza() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (!isnan(t)) { temperatura = t; wilgotnosc = h; }
  gazWzrost = analogRead(PIN_GAZ) - gazBaza;
  smog = analogRead(PIN_SMOG);
  deszcz = analogRead(PIN_DESZCZ);

  bool pada = deszcz < DESZCZ_PROG;
  bool smogNaZewnatrz = smog > SMOG_PROG;
  bool zimno = temperatura < TEMP_ZIMNO;
  bool duszno = gazWzrost > GAZ_OTWORZ || temperatura > TEMP_DUSZNO;
  bool czysto = gazWzrost < GAZ_ZAMKNIJ && temperatura < TEMP_DUSZNO - 1;

  // Zasady w kolejności pierwszeństwa: deszcz > smog > zimno > duszno.
  if (pada)                { oknoOtwarte = false; powodOkna = "deszcz"; }
  else if (smogNaZewnatrz) { oknoOtwarte = false; powodOkna = "smog";   }
  else if (zimno)          { oknoOtwarte = false; powodOkna = "zimno";  }
  else if (duszno)         { oknoOtwarte = true;  powodOkna = "duszno"; }
  else if (czysto)         { oknoOtwarte = false; powodOkna = "OK";     }
  // w strefie histerezy okno zostaje, jak było

  // Duszno i smog naraz: okno zamknięte, ale ostrzegamy dźwiękiem.
  if (duszno && smogNaZewnatrz) tone(PIN_BUZZER, 800, 100);

  okno.write(oknoOtwarte ? OKNO_OTWARTE : OKNO_ZAMKNIETE);

  // Nagrzewnica z histerezą; nigdy nie grzejemy przy otwartym oknie.
  if (temperatura < TEMP_ZIMNO)     grzanie = true;
  else if (temperatura > GRZEJ_WYL) grzanie = false;
  if (oknoOtwarte) grzanie = false;

  // Liczba dla wskazówki: co przeważa, duchota czy „złe powietrze z zewnątrz”.
  int stopienDuchoty = constrain(map(gazWzrost, 0, GAZ_OTWORZ * 2, 0, 100), 0, 100);
  stopienDuchoty = max(stopienDuchoty,
                       (int)constrain((temperatura - 22) * 20, 0, 100));
  int stopienZewn = smogNaZewnatrz ? 100
                    : constrain(map(smog, 0, SMOG_PROG, 0, 60), 0, 60);
  stopienZewn = max(stopienZewn, (int)constrain((21 - temperatura) * 25, 0, 100));
  wagaPowietrze = constrain(stopienZewn - stopienDuchoty, -100, 100);
}

// ===================================================================
// WAGA 2: GWAR (-100 martwa cisza ... 0 żywa praca ... +100 chaos)
// ===================================================================
void wagaGwaru() {
  int a = amplitudaMikrofonu();
  gwarDb = 20.0 * log10(max(1, a) / gwarTlo);       // dB ponad tło
  gwarDbGladki = 0.9 * gwarDbGladki + 0.1 * gwarDb; // wygładzanie (~kilka s)

  float d = gwarDbGladki;
  float srodek = (GWAR_CISZA + GWAR_CHAOS) / 2;
  if (d < GWAR_CISZA)      wagaGwar = -constrain((GWAR_CISZA - d) * 25, 0, 100);
  else if (d > GWAR_CHAOS) wagaGwar =  constrain((d - GWAR_CHAOS) * 15 + 50, 0, 100);
  else                     wagaGwar = (d - srodek) / (GWAR_CHAOS - srodek) * 50;

  // Listwa LED: liczba diod = głośność, kolor = strefa.
  int ile = constrain((int)(d / (GWAR_CHAOS + 6) * 8 + 0.5), 1, 8);
  uint32_t kolor = d < GWAR_CISZA ? listwa.Color(0, 0, 60)     // niebieski: cisza
                 : d > GWAR_CHAOS ? listwa.Color(80, 0, 0)     // czerwony: chaos
                                  : listwa.Color(0, 60, 0);    // zielony: praca
  listwa.clear();
  for (int i = 0; i < ile; i++) listwa.setPixelColor(i, kolor);
  listwa.show();
}

// ===================================================================
// WAGA 3: RUCH – dane przychodzą z opaski przez UDP
// Format pakietu: "R,<waga>,<aktywnosc%>,<sekundy_bezruchu>"
// Wykonawca (ESP8266) pyta "E", odpowiadamy "K,<grzanie>,<okno>".
// ===================================================================
void odbierzOpaske() {
  int n = udp.parsePacket();
  if (n <= 0) return;
  char buf[48];
  int len = udp.read(buf, sizeof(buf) - 1);
  if (len <= 0) return;
  buf[len] = 0;
  if (buf[0] == 'E') {
    char odp[16];
    snprintf(odp, sizeof(odp), "K,%d,%d", grzanie ? 1 : 0, oknoOtwarte ? 1 : 0);
    udp.beginPacket(udp.remoteIP(), udp.remotePort());
    udp.print(odp);
    udp.endPacket();
    ostatniWykonawca = millis();
    return;
  }
  int w, akt, bez;
  if (sscanf(buf, "R,%d,%d,%d", &w, &akt, &bez) == 3) {
    ruchWaga = constrain(w, -100, 100);
    ruchAktywnosc = akt;
    ruchBezruchS = bez;
    ostatniPakiet = millis();
  }
}

bool opaskaPolaczona() { return ostatniPakiet && millis() - ostatniPakiet < 5000; }

// ===================================================================
// Wskazówka i LCD
// ===================================================================
int biezacaWaga() {
  if (tryb == POWIETRZE) return wagaPowietrze;
  if (tryb == GWAR) return wagaGwar;
  return opaskaPolaczona() ? ruchWaga : 0;
}

void ustawWskazowke() {
  // -100 -> 20°, 0 -> 90°, +100 -> 160°; płynny ruch bez drgań
  float cel = 90 + biezacaWaga() * 0.7;
  katWskazowki += (cel - katWskazowki) * 0.15;
  wskazowka.write((int)katWskazowki);
}

void pokazLCD() {
  char l1[17], l2[17];
  int w = biezacaWaga();
  const char* stan = w < -35 ? "<<" : w > 35 ? ">>" : "OK";
  snprintf(l1, sizeof(l1), "%-10s %4s", NAZWY[tryb], stan);

  if (tryb == POWIETRZE)
    snprintf(l2, sizeof(l2), "%2dC gaz%+4d %s", (int)temperatura, gazWzrost,
             oknoOtwarte ? "OTW" : "ZAM");
  else if (tryb == GWAR)
    snprintf(l2, sizeof(l2), "%+3d dB ponad tlo", (int)round(gwarDbGladki));
  else if (opaskaPolaczona())
    snprintf(l2, sizeof(l2), "akt%3d%% bez%4ds", ruchAktywnosc, ruchBezruchS);
  else
    snprintf(l2, sizeof(l2), "brak opaski     ");

  lcd.setCursor(0, 0); lcd.print(l1);
  lcd.setCursor(0, 1); lcd.print(l2);
}

// ===================================================================
// Przycisk: krótko = następna waga, przytrzymanie 2 s = kalibracja
// ===================================================================
void obsluzPrzycisk() {
  static bool poprzedni = HIGH;
  static unsigned long wcisniety = 0;
  bool teraz = digitalRead(PIN_PRZYCISK);
  if (poprzedni == HIGH && teraz == LOW) wcisniety = millis();
  if (poprzedni == LOW && teraz == HIGH) {
    unsigned long czas = millis() - wcisniety;
    if (czas > 2000) kalibracja();
    else if (czas > 30) {
      tryb = (Tryb)((tryb + 1) % 3);
      tone(PIN_BUZZER, 2000, 40);
      lcd.clear();
    }
  }
  poprzedni = teraz;
}

void logSerial() {
  Serial.print("T="); Serial.print(temperatura, 1);
  Serial.print(" H="); Serial.print(wilgotnosc, 0);
  Serial.print(" gaz+="); Serial.print(gazWzrost);
  Serial.print(" smog="); Serial.print(smog);
  Serial.print(" deszcz="); Serial.print(deszcz);
  Serial.print(" okno="); Serial.print(oknoOtwarte ? "OTW(" : "ZAM(");
  Serial.print(powodOkna); Serial.print(")");
  Serial.print(" grzanie="); Serial.print(grzanie ? "TAK" : "nie");
  Serial.print(ostatniWykonawca && millis() - ostatniWykonawca < 5000 ? "" : "(brak ESP)");
  Serial.print(" | gwar dB="); Serial.print(gwarDbGladki, 1);
  Serial.print(" | ruch="); Serial.print(opaskaPolaczona() ? ruchWaga : 999);
  Serial.print(" | wagi P/G/R="); Serial.print(wagaPowietrze);
  Serial.print("/"); Serial.print(wagaGwar);
  Serial.print("/"); Serial.println(ruchWaga);
}

// ===================================================================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_PRZYCISK, INPUT_PULLUP);
  lcd.init();
  lcd.backlight();
  dht.begin();
  okno.attach(PIN_OKNO);
  wskazowka.attach(PIN_WSKAZOWKA);
  okno.write(OKNO_ZAMKNIETE);
  wskazowka.write(90);
  listwa.begin();
  listwa.setBrightness(80);
  listwa.show();

  lcd.print("Rownowaga Klasy");
  if (WiFi.beginAP(WIFI_SSID, WIFI_PASS) != WL_AP_LISTENING)
    Serial.println("Nie udalo sie uruchomic Wi-Fi (opaska nie bedzie dzialac)");
  udp.begin(UDP_PORT);
  Serial.print("Siec: "); Serial.print(WIFI_SSID);
  Serial.print("  IP: "); Serial.println(WiFi.localIP());

  delay(1500);
  kalibracja();
}

void loop() {
  static unsigned long tPowietrze = 0, tLcd = 0;
  obsluzPrzycisk();
  odbierzOpaske();
  wagaGwaru();                         // ok. 50 ms – to nadaje rytm pętli

  if (millis() - tPowietrze > 2000) {  // DHT22 nie lubi częstszych odczytów
    tPowietrze = millis();
    wagaPowietrza();
    logSerial();
  }
  ustawWskazowke();
  if (millis() - tLcd > 300) { tLcd = millis(); pokazLCD(); }
}
