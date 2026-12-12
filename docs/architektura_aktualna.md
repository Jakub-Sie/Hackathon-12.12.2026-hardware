# Architektura: stan faktyczny (12.12.2026, wieczór)

> Ten plik opisuje to, co **naprawdę działa i jest wgrane** na płytkach.
> Starsze plany w `system_rownowagi.md` (centrala z czujnikami na UNO R4, opaska na ESP32-S3)
> i w `api_dla_zespolu_web.md` (komunikacja z serwerem) **nie odpowiadają już stanowi sprzętu**.
> Szczegóły testów, usterek i napotkanych błędów: `raport_testow_sprzetu.md`.

## Komunikacja z serwerem: NIC się teraz nie komunikuje

**Żadna płytka nie łączy się dziś z serwerem zespołu web.** W kodzie (`src/`) nie ma ani jednego
zapytania HTTP. Endpointy `POST /api/pomiary` i `GET /api/zewnatrz` z `api_dla_zespolu_web.md`
są tylko propozycją i **nie zostały zaimplementowane** po stronie sprzętu.

Dlaczego to nie działa „przy okazji”:
- Sieć Wi-Fi `RownowagaKlasy` tworzy UNO R4 (tryb punktu dostępowego, adres `192.168.4.1`).
  Ta sieć **nie ma internetu**, a laptop z serwerem nie jest w niej domyślnie.
- Most ESP8266 wysyła pakiety UDP **tylko do UNO** (`192.168.4.1:4210`), nie do serwera.

Jeśli serwer ma dostawać dane, trzeba dopisać (nie zrobione):
1. laptop z serwerem łączy się z siecią `RownowagaKlasy` (hasło w `include/config.h`),
2. most ESP8266 wysyła każdą linię także na adres rozgłoszeniowy `192.168.4.255:4210`
   (albo na IP laptopa), a serwer nasłuchuje UDP na porcie `4210` i parsuje linie z sekcji „Format danych”.
   Druga droga: most wysyła `POST /api/pomiary` po HTTP (wtedy trzeba ustalić IP i port serwera).

## Jak płyną dane (to działa)

```
[Opaska: Nano 33 BLE]  --Bluetooth LE-->  [Stacja: Nano 33 BLE]  --przewód UART-->  [Most: NodeMCU ESP8266]  --Wi-Fi UDP-->  [Ekran: UNO R4 WiFi + TFT 2,4"]
  akcelerometr BMI270                       DHT11, czujnik dźwięku                    tylko przekazuje               tworzy sieć RownowagaKlasy,
  kroki, aktywność, bezruch                 łączy się z opaską                        linie dalej                    pokazuje wszystko na ekranie
```

| Płytka | Rola | Kod | Środowisko PlatformIO |
|---|---|---|---|
| Nano 33 BLE Sense Rev2 | **opaska** (ogłasza się jako `Opaska-1`) | `src/opaska_nano/` | `nano33ble` |
| Nano 33 BLE Sense Rev2 | **stacja**: czujniki + odbiór opaski przez BLE | `src/stacja_nano/` | `nano33ble_stacja` |
| NodeMCU ESP8266 | **most**: przewód → Wi-Fi | `src/most_8266/` | `esp8266_most` |
| UNO R4 WiFi + nakładka TFT 2,4" (ILI9340) | **ekran** i punkt dostępowy Wi-Fi | `src/ekran/` | `uno_r4_ekran` |

Wgrywanie: `pio run -e <środowisko> -t upload --upload-port COMxx`.

## Połączenia

**Stacja (Nano 33 BLE)**: wszystkie piny 3,3 V, **nie podawać 5 V**.

| Element | Pin elementu | Nano 33 BLE |
|---|---|---|
| Czujnik temp./wilgotności (DHT11, Grove) | SIG / VCC / GND / NC | D2 / 3V3 / GND / — |
| Czujnik dźwięku LM393 | OUT / VCC / GND | D3 / 3V3 / GND |
| Most NodeMCU | D5 / G | TX (D1) / GND |
| (listwa WS2812, obecnie nieużywana: uszkodzona) | DIN | D6 |

**Most (NodeMCU ESP8266)**: D5 ← TX stacji, G ← GND stacji, zasilanie USB.

**Ekran (UNO R4 WiFi)**: nakładka TFT włożona w UNO (zajmuje wszystkie piny), zasilanie USB.

**Opaska**: zasilanie USB / powerbank, nic nie trzeba podłączać.

## Format danych

### Opaska → stacja (Bluetooth LE)
- Usługa `4f9a0000-3c2b-4e1a-9d6b-7a5c2e8f1b00`, charakterystyka `4f9a0001-3c2b-4e1a-9d6b-7a5c2e8f1b00`
  (Read + Notify), 14 bajtów, struktura `PakietOpaski` z `include/opaska_ble.h`.
- Stacja czyta charakterystykę co sekundę (powiadomienia w ArduinoBLE-centrali były zawodne).

### Stacja → most → ekran (tekst, jedna linia = jeden komunikat, co 5 s: `RAPORT_MS` w stacji)
- Przewód: UART **9600** bodów, 8N1, linie zakończone `\r\n`. Na końcu linii suma kontrolna `*HH`
  (XOR znaków przed `*`, szesnastkowo, jak w NMEA), np. `S,243,41,12,0,0,0,OK*78`.
  Most sprawdza sumę i budowę linii (`include/linia.h`) i przekłamane linie odrzuca.
- Wi-Fi: każda linia to jeden pakiet UDP na `192.168.4.1:4210`, **bez** sumy kontrolnej.
- Stacja, most i ekran muszą mieć wgrany kod z tej samej wersji (prędkość przewodu 9600 w stacji i moście).

```
S,<temp×10>,<wilgotność %>,<gwar % ×10>,<waga powietrza>,<waga gwaru>,<okno 0/1>,<powód>
O,<id opaski>,<waga ruchu>,<aktywność %>,<sekundy bezruchu>,<kroki>,<kroki/min>,<dystans cm>
```

Przykład: `S,242,39,15,-44,-25,0,OK` = 24,2 °C, 39 %, gwar 1,5 %, wagi -44 i -25, okno zamknięte.
`O,1,-100,0,95,0,0,0` = opaska 1, waga -100 (95 s bez ruchu).
Wagi: od -100 do +100, 0 = złoty środek (patrz `system_rownowagi.md`).
Temperatura `-999` / wilgotność `-1` = brak odczytu czujnika.

## Zabezpieczenia połączenia Bluetooth (dopisane w trakcie testów)
- Stacja: przy jednej opasce nie skanuje dalej (skanowanie przy połączeniu gubiło połączenie),
  opaskę milczącą 8 s rozłącza.
- Stacja skanuje bez przerwy (bez odświeżania co 10 s): każde `stopScan()` czeka ok. 1 s na radio
  i wcześniej dawało przerwy 2–4 s w danych na ekranie.
- Stacja nie wyłącza Bluetooth (`BLE.end()` + `BLE.begin()` na Nano 33 BLE się nie udaje).
  Po nieudanym łączeniu zaczyna skan od nowa; po 2 nieudanych z rzędu robi restart całej płytki
  (ok. 1,6 s przerwy), a kalibracja szumu przetrwa go w rejestrze `GPREGRET2`.
  Test restartu: w monitorze portu stacji wpisać `RESTART` + Enter.
- **ArduinoBLE 1.3.7 na sztywno** (`platformio.ini`): z 1.5.0 stacja w ogóle nie znajdowała opaski.
- Opaska: gdy nie jest połączona, ponawia ogłaszanie co 3 s (**ta poprawka jest w kodzie, ale nie
  została jeszcze wgrana na opaskę**).

## Stan testów
- Działa: czujniki DHT11 i dźwięku na stacji, opaska (kroki, aktywność, bezruch),
  połączenie opaska → stacja (stabilne po poprawkach), most → ekran przez Wi-Fi.
- W trakcie: ekran chwilami pokazuje „brak stac.” mimo działającego mostu. Poprawki z gałęzi
  `poprawki-komunikacji` (do sprawdzenia na sprzęcie): most bez usypiania radia, 9600 bodów z sumą
  kontrolną, ponowne łączenie Wi-Fi po 15 s, ekran czeka 15 s i pokazuje wiek danych.

## Diagnostyka most → ekran
- **Most** (Serial 115200, co 5 s): `[Wi-Fi OK -60 dBm | z przewodu: dobre N, odrzucone N | UDP: wyslane N, bledy N, bez Wi-Fi N]`.
  Dioda na NodeMCU: świeci ciągle = brak Wi-Fi, miga = wysyła linie, zgaszona = nic nie przychodzi przewodem.
- **Ekran** (Serial 115200, co 3 s): `[diag] pakiety=N odrzucone=N ostatni_s_temu=N najdluzsza_przerwa_ms=N ...`.
  W nagłówku TFT: `stacja OK` (dane < 3 s), żółte `dane 7s` (starsze, ale jeszcze ważne), czerwone `brak 20s`.
- Gdzie giną dane: rośnie „dobre” w moście, a nie rośnie „pakiety” w ekranie = Wi-Fi/UDP;
  nie rośnie „dobre” = przewód TX (D1) → D5 albo brak wspólnego GND.
- Test samego ekranu bez mostu: laptop w sieci `RownowagaKlasy`, potem
  `echo "S,240,40,10,0,0,0,test" | nc -u -w1 192.168.4.1 4210`; ekran powinien pokazać 24,0 °C.
- **Watchdog w ekranie:** gdy pętla UNO stanie na 5 s (np. zawieszony moduł Wi-Fi), UNO samo się
  restartuje; dane wracają po ok. 12 s. W `[diag]` widać `dziala_s=` (czas od startu) i `(po_watchdogu)`,
  jeśli był taki restart. Test: w monitorze portu ekranu wpisać `ZAWIES` + Enter.
- UNO R4 z tego zestawu ma firmware Wi-Fi **0.4.1**, a biblioteka oczekuje **0.6.0**: podejrzana
  przyczyna zawieszeń, do aktualizacji.
- Na starcie ekran wypisuje wersję firmware modułu Wi-Fi; starszą niż najnowsza zaktualizować
  (Arduino IDE → Narzędzia → Firmware Updater). Kanał sieci: `WIFI_KANAL` w `include/config.h`.
- Nie działa: listwa LED WS2812 (nie świeci na żadnej płytce, prawdopodobnie uszkodzona),
  ESP32-S3 nr 1 (nie odpowiada), ESP32-S3 nr 2 (odlutowane USB).

## Programy pomocnicze
`test_wifi_ble` (radio ESP32-S3), `test_led` / `test_led_8266` (listwa), `test_ekran` (ID i kolory TFT),
`stacja_esp` (stacja na ESP32-S3, gdyby wróciło sprawne ESP32-S3).
Biblioteka `lib/MCUFRIEND_kbv`: kopia v3.1.0-Beta z dopisaną obsługą UNO R4 WiFi
(blok `ARDUINO_UNOR4_WIFI` w `utility/mcufriend_shield.h`); oryginał nie obsługuje UNO R4.
