# ⚖️ System Równowagi Klasy

> „Klasa w równowadze: powietrze, gwar i ruch. Mierzymy, porównujemy, korygujemy, jak termostat, ale dla ludzi.”

| Waga | Skrajność 1 (lewo) | Złoty środek | Skrajność 2 (prawo) | Czujnik | Korekta |
|---|---|---|---|---|---|
| **Powietrze** | duszno | świeże i czyste | smog, zimno | gaz, DHT22, smog, deszcz | serwo okna |
| **Gwar** | martwa cisza | żywa praca | chaos | mikrofon | listwa LED (niebieski / zielony / czerwony) |
| **Ruch** | za długo bez ruchu | praca z przerwami | ciągły chaos | opaska: akcelerometr | wibracja na nadgarstku |

Wskazówka na serwie pokazuje wybraną wagę (od -100 do +100, środek tarczy = złoty środek).
**Przycisk:** krótko = następna waga, przytrzymanie 2 s = ponowna kalibracja (cisza, czyste powietrze).

> ⚠️ **Sprzęt zmienił się w trakcie hackathonu.** Aktualne płytki, połączenia i przepływ danych
> (w tym: co komunikuje się z serwerem) są w `docs/architektura_aktualna.md`. Poniżej pierwotny plan.

## Dwie płytki

| Płytka | Rola | Folder z kodem | Środowisko PlatformIO |
|---|---|---|---|
| Arduino UNO R4 WiFi | centrala, tworzy sieć `RownowagaKlasy` | `src/centrala/` | `uno_r4_wifi` |
| ESP32-S3 | opaska na rękę | `src/opaska/` | `esp32_s3` |

Wgrywanie: `pio run -e uno_r4_wifi -t upload` oraz `pio run -e esp32_s3 -t upload`.
Ustawienia wspólne (nazwa sieci, `TRYB_DEMO`): `include/config.h`.

## Podłączenie: centrala (UNO R4 WiFi)

| Element | Pin |
|---|---|
| DHT22 (DATA) | D2 |
| Przycisk (drugi styk do GND) | D3 |
| Listwa RGB 8 diod (DIN) | D6 |
| Buzzer | D7 |
| Serwo okna MG995 (sygnał) | D9 |
| Serwo wskazówki SG90 (sygnał) | D10 |
| Mikrofon, wyjście **analogowe AO** | A0 |
| Czujnik gazu (AO) | A1 |
| Czujnik smogu (AO) | A2 |
| Czujnik deszczu (AO) | A3 |
| LCD 2x16 I2C | SDA, SCL |

⚠️ **Serwa zasilajcie z osobnego źródła 5 V** (np. koszyczek 4×AA), GND połączone z GND Arduino. MG995 z pinu 5V płytki potrafi ją zresetować.

## Podłączenie: opaska (ESP32-S3)

| Element | Pin |
|---|---|
| MPU-6050 SDA / SCL | GPIO 8 / GPIO 9 |
| MPU-6050 VCC / GND | 3V3 / GND |
| Silniczek wibracyjny | GPIO 4 **przez tranzystor** |

⚠️ Silniczek pobiera więcej prądu, niż wytrzyma pin. Jeśli to goły silniczek (nie moduł), potrzebny jest tranzystor NPN (np. BC547 / 2N2222) z rezystorem ok. 1 kΩ na bazie i diodą równolegle do silnika. Zasilanie opaski: najprościej mały powerbank przez USB-C.

## Opaska w wersji Arduino Nano 33 BLE Sense Rev2 (Bluetooth)

Akcelerometr BMI270 jest na płytce, więc nic nie trzeba podłączać. Kod: `src/opaska_nano/`, wgrywanie: `pio run -e nano33ble -t upload`.

- Liczy **aktywność** (% sekund z ruchem), **kroki**, **kroki na minutę** i **dystans** (kroki × `DLUGOSC_KROKU_M`, domyślnie 0,65 m).
- Krok liczy się dopiero w serii co najmniej 4 kroków w rytmie chodu, żeby gesty przy biurku nie nabijały licznika.
- Co sekundę wysyła przez Bluetooth LE pakiet `PakietOpaski` (`include/opaska_ble.h`). Nazwa w Bluetooth: `Opaska-1`. Druga opaska: zmienić `OPASKA_ID` na 2.
- Dioda L świeci, gdy odbiornik jest połączony.
- Monitor portu (115200): `R,waga,aktywnosc%,bezruch_s,kroki,kroki_na_min,dystans_m`.
- Silniczek wibracyjny (opcjonalny): D2 → 2×330 Ω → baza NPN, silnik między 3.3V a kolektorem, emiter do GND, dioda równolegle do silnika.

**Odbiornik:** `src/odbiornik_ble/` na UNO R4 WiFi (`pio run -e uno_r4_ble -t upload`). Pokazuje dane w monitorze portu i wysyła je linią `O,id,waga,aktywnosc,bezruch_s,kroki,kroki_na_min,dystans_cm` na pin D1 (TX).

⚠️ UNO R4 WiFi ma jeden moduł radiowy (ESP32-S3) na Wi-Fi i Bluetooth. Nie wiadomo, czy centrala utrzyma jednocześnie sieć Wi-Fi i połączenie z opaską. Jeśli nie, to drugie UNO R4 robi za „most”: odbiera opaskę przez Bluetooth i podaje dane centrali przewodem (D1 mostu → D0 centrali, GND–GND).

## Kalibracja i strojenie
1. Po starcie centrala przez 5 s mierzy **tło** (hałas i gaz). Wtedy cisza i czujnik gazu w czystym powietrzu. W hali przytrzymajcie przycisk 2 s, żeby skalibrować na miejscu.
2. Otwórzcie monitor portu szeregowego (115200). Co 2 s widać surowe odczyty: według nich ustawcie progi na górze `src/centrala/main.cpp` (`SMOG_PROG`, `DESZCZ_PROG`, `GAZ_OTWORZ`, `GWAR_CISZA`, `GWAR_CHAOS`).
3. `TRYB_DEMO 1`: bezruch po 30 s zamiast 20 minut. Przed oddaniem „na serio” ustawcie `0`.

## Pomysły na pokaz dla jury
- **Powietrze:** chuchnięcie lub marker przy czujniku gazu otwiera okno, mokry wacik na czujniku deszczu je zamyka (deszcz ma pierwszeństwo).
- **Gwar:** cisza daje niebieski, rozmowa zielony, klaskanie czerwony.
- **Ruch:** ręka z opaską leży na stole, wskazówka powoli idzie w lewo, po 30 s opaska wibruje. Ręka się porusza i wskazówka wraca na środek.

## Prywatność (argument dla jury)
- Mikrofon: Arduino liczy jedną liczbę (amplitudę) co 50 ms. Nic nie jest nagrywane ani zapisywane, płytka nie ma na to nawet pamięci.
- Opaska: wysyła tylko procent aktywności i liczbę sekund bezruchu. Bez lokalizacji, bez imienia.
- System nie ocenia uczniów. Jest lustrem dla klasy i przypomnieniem o przerwie.

## Założenia do sprawdzenia rano
- Akcelerometr to **MPU-6050** (I2C, adres 0x68). Inny model wymaga zmiany funkcji `mpuPrzyspieszenie()`.
- Mikrofon ma **wyjście analogowe** (AO). Sam cyfrowy DO nie wystarczy.
- Listwa RGB to diody adresowalne **WS2812** (3 przewody: 5V, GND, DIN).
- LCD ma adres 0x27 (jeśli ekran jest pusty, zmieńcie na 0x3F).
