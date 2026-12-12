// ===================================================================
//  SYSTEM RÓWNOWAGI KLASY – EKRAN (UNO R4 WiFi + nakładka TFT 2,4" ILI9340/9341)
//  - tworzy sieć Wi-Fi WIFI_SSID (config.h), most ESP8266 (albo stacja ESP32-S3) łączy się do niej
//  - odbiera linie ze stacji przez UDP (opcjonalnie też przewodem na D0, patrz ODBIOR_PRZEWODEM):
//      S,temp×10,wilgotnosc,gwar%×10,wagaPowietrze,wagaGwar,okno(0/1),powod
//      O,id,waga,aktywnosc%,bezruch_s,kroki,kroki_na_min,dystans_cm
//  - pokazuje wszystko na ekranie (odświeża tylko to, co się zmieniło)
//  Wgranie: pio run -e uno_r4_ekran -t upload
//  Biblioteka ekranu: lib/MCUFRIEND_kbv (kopia z dopisaną obsługą UNO R4).
// ===================================================================
#include <Arduino.h>
#include <WiFiS3.h>
#include <WDT.h>
#include <Adafruit_GFX.h>
#include <MCUFRIEND_kbv.h>
#include "config.h"
#include "linia.h"

// 1 = czytaj też przewód na D0 (Serial1). Nakładka TFT zakrywa D0, więc dane idą przez most
// ESP8266 i Wi-Fi; niepodłączony D0 łapie zakłócenia i zapycha pętlę śmieciami. Domyślnie 0.
#define ODBIOR_PRZEWODEM 0
// 1 = co 3 s linia [diag] na USB (liczniki pakietów, przerwy). Przed pokazem można dać 0.
#define DIAG 1

MCUFRIEND_kbv tft;
WiFiUDP udp;

// Stacja wysyła dane co 5 s. Po TIMEOUT_MS bez danych (3 zgubione z rzędu): "brak".
const unsigned long CO_ILE_DANE_S = 5;
const unsigned long TIMEOUT_MS = 20000;
const int MAKS_OPASEK = 2;

// Liczniki diagnostyczne: ile przyszło, ile odrzucono, najdłuższa przerwa między pakietami.
unsigned long pakiety = 0, odrzucone = 0, tOstatniPakiet = 0, najdluzszaPrzerwa = 0;
uint16_t idOdczytane = 0, idUzyte = 0;
bool startPoWatchdogu = false;           // true: poprzednio program się zawiesił i watchdog zrestartował UNO

// Watchdog: gdy pętla nie ruszy się przez 5 s (np. zawieszony moduł Wi-Fi), UNO samo się zrestartuje
// i za kilkanaście sekund znów pokaże dane, zamiast wisieć z zamrożonym ekranem.
const uint32_t WATCHDOG_MS = 5000;       // maks. w UNO R4 to ok. 5,6 s
// Moduł Wi-Fi pytamy o pakiety co 10 ms, a nie w każdym obrocie pętli: każde pytanie to komenda
// przez UART do modułu ESP32-S3, a zalewanie go komendami grozi zawieszeniem biblioteki WiFiS3.
const unsigned long ODPYTUJ_UDP_MS = 10;   // sterownik ekranu: odczytany z nakładki i ten, którego używamy

// ----------------------------- DANE --------------------------------
struct Stacja {
  int temp10 = -999, wilg = -1, gwar10 = 0, wagaP = 0, wagaG = 0, okno = 0;
  char powod[12] = "";
  unsigned long czas = 0;
} stacja;

struct Opaska {
  int id = 0, waga = 0, akt = 0, bezruch = 0, kadencja = 0;
  unsigned long kroki = 0, dystansCm = 0, czas = 0;
} opaski[MAKS_OPASEK];

bool aktywna(unsigned long czas) { return czas && millis() - czas < TIMEOUT_MS; }

// ------------------- WYKONAWCA (ESP8266) I SERWER ---------------------
// Wykonawca pyta "E" (UDP), odpowiadamy "K,<grzanie>,<okno>,<wentylator>,<przerwa>".
// Polecenia z serwera (opcjonalnie: scripts/most.mjs w repo web) przychodzą jako "K,..." przez USB
// albo UDP. Gdy serwer milczy > 15 s (albo go nie ma), decyzja lokalna jak w centrali.
const unsigned long SERWER_TIMEOUT_MS = 15000;
const float TEMP_ZIMNO = 19.0;                   // lokalnie: grzanie poniżej
const float GRZEJ_WYL  = 20.5;                   // lokalnie: grzanie wyłączone powyżej

struct Polecenie {
  int grzanie = 0, okno = 0, wentylator = 0, przerwa = 0;
  unsigned long czas = 0;
} serwer;
bool grzanieLokalne = false;
unsigned long pytaniaWykonawcy = 0;

bool serwerAktywny() { return serwer.czas && millis() - serwer.czas < SERWER_TIMEOUT_MS; }

bool przetworzPolecenie(const char *linia) {
  Polecenie p;
  if (sscanf(linia, "K,%d,%d,%d,%d", &p.grzanie, &p.okno, &p.wentylator, &p.przerwa) < 2) return false;
  p.czas = millis();
  serwer = p;
  return true;
}

Polecenie biezacePolecenie() {
  if (serwerAktywny()) return serwer;
  Polecenie p;
  bool jest = aktywna(stacja.czas) && stacja.temp10 != -999;
  p.okno = jest ? stacja.okno : 0;
  if (!jest || p.okno) grzanieLokalne = false;
  else if (stacja.temp10 < TEMP_ZIMNO * 10) grzanieLokalne = true;
  else if (stacja.temp10 > GRZEJ_WYL * 10) grzanieLokalne = false;
  p.grzanie = grzanieLokalne;
  return p;
}

void odpowiedzWykonawcy() {
  Polecenie p = biezacePolecenie();
  char odp[24];
  snprintf(odp, sizeof(odp), "K,%d,%d,%d,%d", p.grzanie, p.okno, p.wentylator, p.przerwa);
  udp.beginPacket(udp.remoteIP(), udp.remotePort());
  udp.print(odp);
  udp.endPacket();
  pytaniaWykonawcy++;
}

// "K,..." z serwera przez USB
void odbierzUsb() {
  static char buf[32];
  static int len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      buf[len] = 0;
      if (len > 0) przetworzPolecenie(buf);
      len = 0;
    } else if (len < (int)sizeof(buf) - 1) {
      buf[len++] = c;
    } else {
      len = 0;
    }
  }
}

// ----------------------------- ODBIÓR ------------------------------
void przetworzLinie(char *linia) {
  // Suma "*HH" jest tylko na przewodzie; UDP z mostu przychodzi już bez niej i sprawdzone.
  if (!sprawdzIObetnijSume(linia) || !liniaPoprawna(linia)) {
    odrzucone++;
    Serial.print("odrzucona: "); Serial.println(linia);
    return;
  }
  if (linia[0] == 'S') {
    Stacja s;
    char powod[12] = "";
    if (sscanf(linia, "S,%d,%d,%d,%d,%d,%d,%11s", &s.temp10, &s.wilg, &s.gwar10, &s.wagaP,
               &s.wagaG, &s.okno, powod) >= 6) {
      strncpy(s.powod, powod, sizeof(s.powod) - 1);
      s.czas = millis();
      stacja = s;
    }
  } else if (linia[0] == 'O') {
    Opaska o;
    if (sscanf(linia, "O,%d,%d,%d,%d,%lu,%d,%lu", &o.id, &o.waga, &o.akt, &o.bezruch, &o.kroki,
               &o.kadencja, &o.dystansCm) == 7 && o.id > 0) {   // id 0 = pusty pakiet tuż po połączeniu
      o.czas = millis();
      int slot = -1;
      for (int i = 0; i < MAKS_OPASEK; i++) if (opaski[i].id == o.id) slot = i;
      if (slot < 0) for (int i = 0; i < MAKS_OPASEK; i++)
        if (!aktywna(opaski[i].czas)) { slot = i; break; }
      if (slot >= 0) opaski[slot] = o;
    }
  }
}

// Te same linie mogą przyjść przewodem: stacja Nano 33 BLE, jej TX -> D0 (Serial1) w UNO R4.
// Uwaga: Nano daje 3,3 V, a UNO R4 pracuje na 5 V i może tego nie czytać pewnie.
#if ODBIOR_PRZEWODEM
void odbierzPrzewod() {
  static char buf[128];
  static int len = 0;
  while (Serial1.available()) {
    char c = Serial1.read();
    if (c == '\r') continue;
    if (c == '\n') {
      buf[len] = 0;
      if (len > 0) { Serial.println(buf); przetworzLinie(buf); }
      len = 0;
    } else if (len < (int)sizeof(buf) - 1) {
      buf[len++] = c;
    } else {
      len = 0;                         // za długa linia: śmieci na przewodzie, zaczynamy od nowa
    }
  }
}
#endif

void odbierz() {
  odbierzUsb();
#if ODBIOR_PRZEWODEM
  odbierzPrzewod();
#endif
  static unsigned long tUdp = 0;
  if (millis() - tUdp < ODPYTUJ_UDP_MS) return;
  tUdp = millis();
  int n, ile = 0;
  while (ile++ < 8 && (n = udp.parsePacket()) > 0) {   // maks. 8 naraz, żeby ekran też się odświeżał
    char buf[128];
    int len = udp.read(buf, sizeof(buf) - 1);
    if (len <= 0) continue;
    buf[len] = 0;
    while (len > 0 && (buf[len - 1] == '\r' || buf[len - 1] == '\n')) buf[--len] = 0;
    if (buf[0] == 'E' && buf[1] == 0) { odpowiedzWykonawcy(); continue; }   // pytanie wykonawcy
    if (buf[0] == 'K') { przetworzPolecenie(buf); continue; }             // serwer przez UDP
    unsigned long teraz = millis();
    if (tOstatniPakiet && teraz - tOstatniPakiet > najdluzszaPrzerwa)
      najdluzszaPrzerwa = teraz - tOstatniPakiet;
    tOstatniPakiet = teraz;
    pakiety++;
    Serial.println(buf);
    przetworzLinie(buf);
  }
}

// ----------------------------- RYSOWANIE ---------------------------
// Układ 320×240 (poziomo). Tekst rozmiar 2 = 12×16 px na znak.
const int Y_NAGLOWEK = 0, Y_POW = 32, Y_GWAR = 104, Y_RUCH = 148;
const int PASEK_X = 50, PASEK_W = 220, PASEK_H = 12;
const uint16_t KOLOR_TLA = TFT_BLACK, KOLOR_TYTULU = TFT_CYAN;

void tekst(int x, int y, const char *s, uint16_t kolor, uint8_t rozmiar = 2) {
  tft.setTextSize(rozmiar);
  tft.setTextColor(kolor, KOLOR_TLA);   // z tłem: nadpisuje stary tekst bez migania
  tft.setCursor(x, y);
  tft.print(s);
}

uint16_t kolorWagi(int w) {
  int a = abs(w);
  return a < 34 ? TFT_GREEN : a < 67 ? TFT_YELLOW : TFT_RED;
}

// Pasek "wagi": -100 (lewo) ... 0 (środek, złoty środek) ... +100 (prawo)
void pasek(int y, int waga, bool jest, const char *lewo, const char *prawo) {
  tekst(0, y + 2, lewo, TFT_LIGHTGREY, 1);
  tekst(PASEK_X + PASEK_W + 6, y + 2, prawo, TFT_LIGHTGREY, 1);
  int srodek = PASEK_X + PASEK_W / 2;
  tft.fillRect(PASEK_X, y, PASEK_W, PASEK_H, TFT_DARKGREY);
  if (jest) {
    int dl = constrain(waga, -100, 100) * (PASEK_W / 2) / 100;
    if (dl > 0) tft.fillRect(srodek, y, dl, PASEK_H, kolorWagi(waga));
    else if (dl < 0) tft.fillRect(srodek + dl, y, -dl, PASEK_H, kolorWagi(waga));
  }
  tft.drawFastVLine(srodek, y - 2, PASEK_H + 4, TFT_WHITE);
}

void rysujStale() {
  tft.fillScreen(KOLOR_TLA);
  tft.fillRect(0, Y_NAGLOWEK, 320, 26, TFT_NAVY);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, TFT_NAVY);
  tft.setCursor(6, 5);
  tft.print("Rownowaga Klasy");
  tekst(0, Y_POW, "POWIETRZE", KOLOR_TYTULU);
  tekst(0, Y_GWAR, "GWAR", KOLOR_TYTULU);
  tekst(0, Y_RUCH, "RUCH", KOLOR_TYTULU);
}

// Zapamiętane stany, żeby rysować tylko zmiany.
char pStan[12] = "";
int pStacja = -1, pTemp = -2000, pWilg = -2, pOkno = -1, pWagaP = 999, pGwar = -1, pWagaG = 999;
char pPowod[12] = "?";
int pOpJest[MAKS_OPASEK] = {-1, -1}, pOpWaga[MAKS_OPASEK] = {999, 999};
unsigned long pOpKroki[MAKS_OPASEK] = {~0UL, ~0UL};
int pOpBez[MAKS_OPASEK] = {-1, -1}, pOpAkt[MAKS_OPASEK] = {-1, -1};

void odswiez() {
  char s[40];
  bool jest = aktywna(stacja.czas);

  // Nagłówek: świeże dane = "stacja OK", starsze = ile sekund temu przyszły.
  char stan[12];
  uint16_t kolorStanu;
  unsigned long wiek = stacja.czas ? (millis() - stacja.czas) / 1000 : 0;
  if (!stacja.czas)  { snprintf(stan, sizeof(stan), "brak stac."); kolorStanu = TFT_RED; }
  else if (wiek < CO_ILE_DANE_S + 2) { snprintf(stan, sizeof(stan), "stacja OK "); kolorStanu = TFT_GREEN; }
  else if (jest)     { snprintf(stan, sizeof(stan), "dane %2lus  ", wiek); kolorStanu = TFT_YELLOW; }
  else if (wiek < 1000) { snprintf(stan, sizeof(stan), "brak %3lus ", wiek); kolorStanu = TFT_RED; }
  else               { snprintf(stan, sizeof(stan), "brak stac."); kolorStanu = TFT_RED; }
  if (strcmp(stan, pStan) != 0) {
    strcpy(pStan, stan);
    tft.setTextSize(2);
    tft.setTextColor(kolorStanu, TFT_NAVY);
    tft.setCursor(200, 5);
    tft.print(stan);
  }
  if (jest != pStacja) {
    pStacja = jest;
    pTemp = -2000; pWilg = -2; pOkno = -1; pWagaP = 999; pGwar = -1; pWagaG = 999;   // przerysuj
  }

  // --- POWIETRZE ---
  if (stacja.temp10 != pTemp || stacja.wilg != pWilg) {
    pTemp = stacja.temp10; pWilg = stacja.wilg;
    if (!jest || pTemp == -999) snprintf(s, sizeof(s), "  --.- C  --%% ");
    else snprintf(s, sizeof(s), "%3d.%d C  %2d%% ", pTemp / 10, abs(pTemp % 10), pWilg);
    tekst(130, Y_POW, s, TFT_WHITE);
  }
  if (stacja.okno != pOkno || strcmp(stacja.powod, pPowod) != 0) {
    pOkno = stacja.okno;
    strncpy(pPowod, stacja.powod, sizeof(pPowod));
    snprintf(s, sizeof(s), "okno: %s (%s)          ", pOkno ? "OTWARTE" : "zamkniete", pPowod);
    s[26] = 0;
    tekst(0, Y_POW + 22, s, pOkno ? TFT_YELLOW : TFT_WHITE);
  }
  if (stacja.wagaP != pWagaP) {
    pWagaP = stacja.wagaP;
    pasek(Y_POW + 48, pWagaP, jest, "duszno", "zimno");
  }

  // --- GWAR ---
  if (stacja.gwar10 != pGwar) {
    pGwar = stacja.gwar10;
    const char *strefa = stacja.wagaG < -33 ? "cisza " : stacja.wagaG > 33 ? "chaos " : "praca ";
    if (jest) snprintf(s, sizeof(s), "%3d.%d%%  %s", pGwar / 10, pGwar % 10, strefa);
    else snprintf(s, sizeof(s), "  --.-%%        ");
    tekst(80, Y_GWAR, s, TFT_WHITE);
  }
  if (stacja.wagaG != pWagaG) {
    pWagaG = stacja.wagaG;
    pasek(Y_GWAR + 22, pWagaG, jest, "cisza", "chaos");
  }

  // --- RUCH: do 2 opasek, każda: linia tekstu + pasek ---
  for (int i = 0; i < MAKS_OPASEK; i++) {
    Opaska &o = opaski[i];
    int y = Y_RUCH + 20 + i * 36;
    bool op = aktywna(o.czas);
    if (op != pOpJest[i]) {
      pOpJest[i] = op;
      pOpKroki[i] = ~0UL; pOpWaga[i] = 999; pOpBez[i] = -1; pOpAkt[i] = -1;
      if (!op) {
        snprintf(s, sizeof(s), "opaska %d: brak         ", i + 1);
        tekst(0, y, s, TFT_DARKGREY);
        pasek(y + 18, 0, false, "bezruch", "chaos");
      }
    }
    if (!op) continue;
    if (o.kroki != pOpKroki[i] || o.bezruch != pOpBez[i] || o.akt != pOpAkt[i]) {
      pOpKroki[i] = o.kroki; pOpBez[i] = o.bezruch; pOpAkt[i] = o.akt;
      snprintf(s, sizeof(s), "O%d %5lu kr %3d%% %4ds ", o.id, o.kroki, o.akt, o.bezruch);
      tekst(0, y, s, o.bezruch >= 30 ? TFT_ORANGE : TFT_WHITE);
    }
    if (o.waga != pOpWaga[i]) {
      pOpWaga[i] = o.waga;
      pasek(y + 18, o.waga, true, "bezruch", "chaos");
    }
  }
}

// "0.6.0" -> 600, żeby porównać wersje liczbowo ("0.10.0" jest nowsze niż "0.6.0").
long wersjaFirmware(const char *w) {
  int a = 0, b = 0, c = 0;
  sscanf(w, "%d.%d.%d", &a, &b, &c);
  return a * 10000L + b * 100L + c;
}

// ===================================================================
void setup() {
  // Przyczyna ostatniego restartu: flaga WDTRF zostaje po resecie watchdoga; kasujemy ją zapisem 0.
  startPoWatchdogu = R_SYSTEM->RSTSR1_b.WDTRF;
  R_SYSTEM->RSTSR1 = 0;
  Serial.begin(115200);
  if (startPoWatchdogu) Serial.println("UWAGA: start po zawieszeniu (restart przez watchdog)");
#if ODBIOR_PRZEWODEM
  Serial1.begin(9600);                 // D0 (RX): ta sama prędkość co przewód stacji Nano
#endif
  uint16_t id = tft.readID();
  idOdczytane = id;
  if (id == 0xD3D3 || id == 0xFFFF || id == 0x0000) id = 0x9341;
  idUzyte = id;
  tft.begin(id);
  tft.setRotation(1);
  rysujStale();

  // Stary firmware modułu radiowego UNO R4 miał błędy w obsłudze UDP: warto mieć najnowszy
  // (Arduino IDE: Narzędzia -> Firmware Updater).
  Serial.print("Firmware modulu Wi-Fi: "); Serial.print(WiFi.firmwareVersion());
  Serial.print(" (najnowszy znany: "); Serial.print(WIFI_FIRMWARE_LATEST_VERSION); Serial.println(")");
  if (wersjaFirmware(WiFi.firmwareVersion()) < wersjaFirmware(WIFI_FIRMWARE_LATEST_VERSION))
    Serial.println("UWAGA: stary firmware Wi-Fi, zaktualizuj go (Firmware Updater)");

  if (WiFi.beginAP(WIFI_SSID, WIFI_PASS, WIFI_KANAL) != WL_AP_LISTENING) {
    Serial.println("Nie udalo sie uruchomic sieci Wi-Fi");
    tft.setTextSize(1);
    tft.setTextColor(TFT_RED, TFT_NAVY);
    tft.setCursor(200, 8);
    tft.print("BLAD SIECI Wi-Fi");
    while (true) delay(1000);
  }
  udp.begin(UDP_PORT);
  if (!WDT.begin(WATCHDOG_MS)) Serial.println("Watchdog nie wystartowal!");
  Serial.print("Ekran gotowy. Siec: "); Serial.print(WIFI_SSID);
  Serial.print("  IP: "); Serial.println(WiFi.localIP());
}

void loop() {
  WDT.refresh();                       // "żyję": bez tego po 5 s watchdog zrestartuje UNO
  // Test watchdoga: słowo ZAWIES + Enter w monitorze portu celowo zawiesza program.
  // Po ok. 5 s UNO powinno się samo zrestartować, a [diag] pokaże "(po_watchdogu)".
  static char polecenie[10];
  static int dl = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      polecenie[dl] = 0;
      if (strcmp(polecenie, "ZAWIES") == 0) { Serial.println("Test: zawieszam program"); while (true) {} }
      dl = 0;
    } else if (dl < (int)sizeof(polecenie) - 1) {
      polecenie[dl++] = c;
    } else {
      dl = 0;
    }
  }
  static unsigned long tEkran = 0;
  odbierz();
  if (millis() - tEkran > 250) { tEkran = millis(); odswiez(); }
#if DIAG
  static unsigned long tDiag = 0;      // diagnostyka: co ekran widzi z sieci
  if (millis() - tDiag > 3000) {
    tDiag = millis();
    Serial.print("[diag] dziala_s="); Serial.print(millis() / 1000);
    if (startPoWatchdogu) Serial.print(" (po_watchdogu)");
    Serial.print(" pakiety="); Serial.print(pakiety);
    Serial.print(" odrzucone="); Serial.print(odrzucone);
    Serial.print(" ostatni_s_temu=");
    if (tOstatniPakiet) Serial.print((millis() - tOstatniPakiet) / 1000); else Serial.print("-");
    Serial.print(" najdluzsza_przerwa_ms="); Serial.print(najdluzszaPrzerwa);
    Serial.print(" temp10="); Serial.print(stacja.temp10);
    Serial.print(" stacja="); Serial.print(aktywna(stacja.czas) ? "jest" : "brak");
    Serial.print(" wykonawca_pytania="); Serial.print(pytaniaWykonawcy);
    Serial.print(" serwer="); Serial.print(serwerAktywny() ? "jest" : "brak");
    Serial.print(" ekran_id=0x"); Serial.print(idOdczytane, HEX);
    Serial.print("->0x"); Serial.println(idUzyte, HEX);
  }
#endif
}
