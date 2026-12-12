// ===================================================================
//  SYSTEM RÓWNOWAGI KLASY – WYKONAWCA (Arduino Nano 33 BLE lub ESP8266)
//  Nagrzewnica + silnik okna (lewo/prawo) na modułach przekaźników.
//  Sterowanie RĘCZNE z monitora portu (115200): wpisz "?".
//  Tylko ESP8266 (ma Wi-Fi): tryb AUTO, co sekundę pyta ekran UNO R4 (UDP "E"), co ma
//  robić, i dostaje "K,<grzanie>,<okno>[,<wentylator>,<przerwa>]"; gdy UNO milczy dłużej
//  niż 10 s, wszystko WYŁĄCZA. Wi-Fi jak w moście (poprawki-komunikacji): bez usypiania radia,
//  ponowne łączenie po 15 s bez sieci.
//  Wgranie: pio run -e esp8266_wykonawca -t upload
// ===================================================================
#include <Arduino.h>
#include "config.h"

#if defined(ESP8266)
  #define MA_WIFI 1
  #include <ESP8266WiFi.h>
  #include <WiFiUdp.h>
#else
  #define MA_WIFI 0           // Nano 33 BLE: bez Wi-Fi, tylko port szeregowy
#endif

// ----------------------------- PINY --------------------------------
#define PIN_NAGRZEWNICA D1   // przekaźnik nagrzewnicy
#define PIN_OTWORZ      D2   // przekaźnik 1: silnik w PRAWO = otwieranie okna
#define PIN_ZAMKNIJ     D3   // przekaźnik 2: silnik w LEWO  = zamykanie okna
// ESP8266: D3 to GPIO0, przy starcie musi być w stanie wysokim. Przy module
// aktywnym stanem niskim (jak niżej) to nie przeszkadza.
// Nano 33 BLE: piny dają 3,3 V i NIE znoszą 5 V (patrz dokumentacja).

// Większość modułów przekaźników włącza się stanem NISKIM.
// Jeśli u Was jest odwrotnie (przekaźniki włączone po starcie), zamień.
const uint8_t WLACZ  = LOW;
const uint8_t WYLACZ = HIGH;

// ------------------------------ CZASY -------------------------------
const unsigned long CZAS_RUCHU_MS    = 4000;  // ile silnik kręci, żeby otworzyć/zamknąć okno: DOSTROIĆ
const unsigned long PRZERWA_MS       = 5000;  // przerwa przed zmianą kierunku (wentylator ma wyhamować)
const unsigned long DEMO_RUCH_MS     = 5000;  // demo (litera d): tyle kręci w każdą stronę

// Wentylator z diodą kręci się tylko przy jednej polaryzacji. Wtedy oba kierunki
// włączają TEN SAM przekaźnik, a zmiana kierunku to tylko zatrzymanie i ponowny start.
// Jeśli wentylator kręci tylko na D3, wpisz PIN_ZAMKNIJ. Silnik bez diody: false.
const bool    JEDEN_KIERUNEK  = true;
const uint8_t PIN_DZIALAJACY  = PIN_ZAMKNIJ;  // D3
const unsigned long PYTANIE_CO_MS    = 1000;  // jak często pytamy centralę
const unsigned long BRAK_CENTRALI_MS = 10000; // po tylu ms ciszy: wszystko stop

const uint16_t PORT_WYKONAWCY = UDP_PORT + 1; // nasz port (centrala odpowiada na niego)
const unsigned long PONOW_WIFI_MS = 15000;    // tyle bez Wi-Fi: łączymy od nowa
const unsigned long STATUS_MS     = 5000;     // co tyle log na USB

// ----------------------------- STAN --------------------------------
#if MA_WIFI
WiFiUDP udp;
IPAddress hubIp;
unsigned long pytania = 0, odpowiedzi = 0, bledyUdp = 0;
#endif

enum Ruch { STOJ, OTWIERA, ZAMYKA };
Ruch ruch = STOJ;
unsigned long ruchStart = 0, ruchKoniec = 0;

int oknoCel = -1;       // co chce centrala: 1 otwarte, 0 zamknięte, -1 brak polecenia
int oknoPozycja = -1;   // gdzie okno jest po ostatnim pełnym ruchu, -1 = nie wiadomo
bool grzanie = false;
unsigned long ostatniaOdpowiedz = 0;
bool reczny = !MA_WIFI; // true = polecenia z portu szeregowego, centrala ignorowana
bool demo = false;      // true = automatycznie lewo / stop / prawo / stop ...

// ===================================================================
void ustawPrzekazniki(bool otworz, bool zamknij) {
  // Przy połączeniu ze schematu (NO do plusa, NC do minusa) nawet oba
  // włączone naraz nie robią zwarcia, ale i tak nigdy tego nie robimy.
  if (JEDEN_KIERUNEK) {
    uint8_t drugi = (PIN_DZIALAJACY == PIN_OTWORZ) ? PIN_ZAMKNIJ : PIN_OTWORZ;
    digitalWrite(drugi, WYLACZ);
    digitalWrite(PIN_DZIALAJACY, (otworz || zamknij) ? WLACZ : WYLACZ);
    return;
  }
  digitalWrite(PIN_OTWORZ,  otworz  ? WLACZ : WYLACZ);
  digitalWrite(PIN_ZAMKNIJ, zamknij ? WLACZ : WYLACZ);
}

void zatrzymajSilnik() {
  if (ruch != STOJ) ruchKoniec = millis();
  ruch = STOJ;
  ustawPrzekazniki(false, false);
}

// Tryb AUTO (okno): silnik nie ma krańcówki, kręci przez CZAS_RUCHU_MS i staje.
// Tryb RĘCZNY (mostek H): kręci się, dopóki nie wpiszesz s albo innego kierunku.
void obsluzSilnik() {
  if (ruch == STOJ) {
    bool trzebaRuszyc = oknoCel >= 0 && oknoCel != oknoPozycja;
    if (trzebaRuszyc && millis() - ruchKoniec >= PRZERWA_MS) {
      ruch = oknoCel ? OTWIERA : ZAMYKA;
      ruchStart = millis();
      ustawPrzekazniki(ruch == OTWIERA, ruch == ZAMYKA);
      Serial.println(ruch == OTWIERA ? "Silnik: PRAWO" : "Silnik: LEWO");
    }
    return;
  }

  int celRuchu = (ruch == OTWIERA) ? 1 : 0;
  if (demo && millis() - ruchStart >= DEMO_RUCH_MS) {
    oknoCel = 1 - celRuchu;    // demo: zmiana kierunku (niżej stop, przerwa, start)
    oknoPozycja = -1;
  }
  if (oknoCel != celRuchu) {
    // Polecenie zmieniło się w trakcie ruchu (albo brak centrali): stop.
    zatrzymajSilnik();
    oknoPozycja = -1;          // okno zostało gdzieś w połowie
    Serial.println("Silnik: STOP (zmiana polecenia)");
  } else if (!reczny && millis() - ruchStart >= CZAS_RUCHU_MS) {
    zatrzymajSilnik();
    oknoPozycja = oknoCel;
    Serial.println("Silnik: STOP (koniec ruchu)");
  }
}

void ustawGrzanie(bool wl) {
  if (wl != grzanie) Serial.println(wl ? "Nagrzewnica: WLACZONA" : "Nagrzewnica: WYLACZONA");
  grzanie = wl;
  digitalWrite(PIN_NAGRZEWNICA, grzanie ? WLACZ : WYLACZ);
}

#if MA_WIFI
// ===================================================================
// Rozmowa z centralą (UDP):
//   my wysyłamy:        "E"
//   centrala odpowiada: "K,<grzanie 0/1>,<okno 0/1>"
// ===================================================================
void zapytajCentrale() {
  static unsigned long tPytanie = 0;
  if (reczny || WiFi.status() != WL_CONNECTED || millis() - tPytanie < PYTANIE_CO_MS) return;
  tPytanie = millis();
  bool ok = udp.beginPacket(hubIp, UDP_PORT) == 1;
  if (ok) {
    udp.print("E");
    ok = udp.endPacket() == 1;
  }
  if (ok) pytania++; else bledyUdp++;
}

void odbierzPolecenie() {
  int n = udp.parsePacket();
  if (n <= 0) return;
  char buf[32];
  int len = udp.read(buf, sizeof(buf) - 1);
  if (len <= 0) return;
  buf[len] = 0;
  int g, o;
  if (!reczny && sscanf(buf, "K,%d,%d", &g, &o) == 2) {   // dalsze pola (wentylator, przerwa) pomijamy
    if ((g != 0 && g != 1) || (o != 0 && o != 1)) return;   // przekłamany pakiet
    odpowiedzi++;
    ostatniaOdpowiedz = millis();
    ustawGrzanie(g == 1);
    oknoCel = (o == 1) ? 1 : 0;
  }
}

void sprawdzCentrale() {
  if (reczny) return;
  bool cisza = ostatniaOdpowiedz == 0 || millis() - ostatniaOdpowiedz > BRAK_CENTRALI_MS;
  if (cisza && (grzanie || oknoCel != -1)) {
    Serial.println("Brak centrali: wszystko WYLACZAM");
    ustawGrzanie(false);
    oknoCel = -1;              // silnik stanie w obsluzSilnik()
  }
}
#endif

// ===================================================================
// Sterowanie ręczne z monitora portu szeregowego (jedna litera)
// ===================================================================
void pokazPomoc() {
  Serial.println(F("--- Sterowanie reczne ---"));
  Serial.println(F(" p = silnik w PRAWO, kreci az do s"));
  Serial.println(F(" l = silnik w LEWO,  kreci az do s"));
  Serial.println(F(" s = STOP silnika"));
  Serial.println(F(" d = DEMO: lewo / stop / prawo / stop ... (inna litera konczy)"));
  Serial.println(F(" g = nagrzewnica WLACZ"));
  Serial.println(F(" n = nagrzewnica WYLACZ"));
#if MA_WIFI
  Serial.println(F(" a = powrot do trybu AUTO (polecenia z centrali)"));
#endif
  Serial.println(F(" ? = pomoc i stan"));
}

void pokazStan() {
  Serial.print(F("Tryb: ")); Serial.print(reczny ? F("RECZNY") : F("AUTO (centrala)"));
  Serial.print(F(" | silnik: "));
  Serial.print(ruch == OTWIERA ? F("PRAWO") : ruch == ZAMYKA ? F("LEWO") : F("stoi"));
  if (demo) Serial.print(F(" (DEMO)"));
  Serial.print(F(" | nagrzewnica: ")); Serial.println(grzanie ? F("WL") : F("wyl"));
  // Faktyczny stan pinów (LOW = przekaźnik / wejście mostka WŁĄCZONE)
  Serial.print(F("Piny: D1=")); Serial.print(digitalRead(PIN_NAGRZEWNICA) ? F("HIGH") : F("LOW"));
  Serial.print(F(" D2=")); Serial.print(digitalRead(PIN_OTWORZ) ? F("HIGH") : F("LOW"));
  Serial.print(F(" D3=")); Serial.println(digitalRead(PIN_ZAMKNIJ) ? F("HIGH") : F("LOW"));
}

void wejdzWRecznyTryb() {
  if (!reczny) Serial.println(F("Tryb RECZNY: centrala jest ignorowana (powrot: a)"));
  reczny = true;
}

void obsluzPortSzeregowy() {
  while (Serial.available()) {
    char c = tolower(Serial.read());
    if (demo && c != '?' && isalpha(c)) { demo = false; Serial.println(F("Demo: KONIEC")); }
    switch (c) {
      case 'd': wejdzWRecznyTryb(); demo = true; oknoCel = 0; oknoPozycja = -1;
                Serial.println(F("Demo: START")); break;
      case 'p': wejdzWRecznyTryb(); oknoCel = 1; oknoPozycja = -1; break;
      case 'l': wejdzWRecznyTryb(); oknoCel = 0; oknoPozycja = -1; break;
      case 's': wejdzWRecznyTryb(); oknoCel = -1; break;
      case 'g': wejdzWRecznyTryb(); ustawGrzanie(true);  break;
      case 'n': wejdzWRecznyTryb(); ustawGrzanie(false); break;
#if MA_WIFI
      case 'a':
        reczny = false;
        oknoCel = -1;                // do pierwszego polecenia centrali nic nie rusza
        ustawGrzanie(false);
        ostatniaOdpowiedz = 0;
        Serial.println(F("Tryb AUTO: czekam na centrale"));
        break;
#endif
      case '?': pokazPomoc(); pokazStan(); break;
      default: continue;             // Enter, spacje itp.
    }
  }
}

// ===================================================================
void setup() {
  // Najpierw stan WYŁĄCZONY, dopiero potem wyjście: przekaźnik nie kliknie przy starcie.
  digitalWrite(PIN_NAGRZEWNICA, WYLACZ);
  digitalWrite(PIN_OTWORZ, WYLACZ);
  digitalWrite(PIN_ZAMKNIJ, WYLACZ);
  pinMode(PIN_NAGRZEWNICA, OUTPUT);
  pinMode(PIN_OTWORZ, OUTPUT);
  pinMode(PIN_ZAMKNIJ, OUTPUT);

  Serial.begin(115200);
#if MA_WIFI
  Serial.println("\nWykonawca: nagrzewnica + silnik okna");
  Serial.print("Przyczyna restartu: ");
  Serial.println(ESP.getResetReason());
  hubIp.fromString(HUB_IP);
  WiFi.persistent(false);             // nie zapisuj ustawień do flash przy każdym starcie
  WiFi.mode(WIFI_STA);
  WiFi.setSleepMode(WIFI_NONE_SLEEP); // bez usypiania radia: domyślne gubi i opóźnia pakiety
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);   // sieć tworzy UNO R4 (ekran)
  udp.begin(PORT_WYKONAWCY);
#else
  // Nano 33 BLE ma USB w samym procesorze: chwilę czekamy na otwarcie monitora.
  while (!Serial && millis() < 3000) {}
  Serial.println("\nWykonawca (Nano 33 BLE): nagrzewnica + silnik okna");
#endif
  pokazPomoc();
}

void loop() {
#if MA_WIFI
  static bool bylPolaczony = false;
  static unsigned long tBrakWifi = 0, tStatus = 0;
  bool polaczony = WiFi.status() == WL_CONNECTED;
  if (polaczony != bylPolaczony) {
    Serial.print(polaczony ? "Wi-Fi OK, IP: " : "Wi-Fi rozlaczone\n");
    if (polaczony) Serial.println(WiFi.localIP());
    bylPolaczony = polaczony;
    tBrakWifi = millis();
  }
  // Automatyczne ponawianie ESP8266 potrafi utknąć po restarcie punktu dostępowego w UNO.
  if (!polaczony && millis() - tBrakWifi > PONOW_WIFI_MS) {
    tBrakWifi = millis();
    Serial.println("Wi-Fi: lacze od nowa...");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
  if (millis() - tStatus > STATUS_MS) {
    tStatus = millis();
    Serial.printf("  [Wi-Fi %s | pytania %lu, odpowiedzi %lu, bledy UDP %lu | %s]\n",
                  polaczony ? "OK" : "BRAK (czy UNO wlaczone?)", pytania, odpowiedzi, bledyUdp,
                  reczny ? "RECZNY" : (ostatniaOdpowiedz && millis() - ostatniaOdpowiedz < BRAK_CENTRALI_MS
                                        ? "AUTO, UNO odpowiada" : "AUTO, UNO NIE ODPOWIADA (czy ekran ma obsluge E?)"));
  }

  zapytajCentrale();
  odbierzPolecenie();
  sprawdzCentrale();
#endif
  obsluzPortSzeregowy();
  obsluzSilnik();
}
