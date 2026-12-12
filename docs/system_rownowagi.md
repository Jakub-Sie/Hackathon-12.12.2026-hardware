# ⚖️ System Równowagi Klasy

> „Klasa w równowadze: powietrze, gwar i ruch. Mierzymy, porównujemy, korygujemy, jak termostat, ale dla ludzi.”

| Waga | Skrajność 1 (lewo) | Złoty środek | Skrajność 2 (prawo) | Czujnik | Korekta |
|---|---|---|---|---|---|
| **Powietrze** | duszno | świeże i czyste | smog, zimno | gaz, DHT22, smog, deszcz | serwo okna |
| **Gwar** | martwa cisza | żywa praca | chaos | mikrofon | listwa LED (niebieski / zielony / czerwony) |
| **Ruch** | za długo bez ruchu | praca z przerwami | ciągły chaos | opaska: akcelerometr | wibracja na nadgarstku |

Wskazówka na serwie pokazuje wybraną wagę (od -100 do +100, środek tarczy = złoty środek).
**Przycisk:** krótko = następna waga, przytrzymanie 2 s = ponowna kalibracja (cisza, czyste powietrze).

## Dwie płytki

| Płytka | Rola | Folder z kodem | Środowisko PlatformIO |
|---|---|---|---|
| Arduino UNO R4 WiFi | centrala, tworzy sieć `RownowagaKlasy` | `src/centrala/` | `uno_r4_wifi` |
| ESP32-S3 | opaska na rękę | `src/opaska/` | `esp32_s3` |
| ESP8266 (NodeMCU) | wykonawca: nagrzewnica + silnik okna | `src/wykonawca/` | `esp8266` |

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

## Podłączenie: wykonawca (ESP8266 NodeMCU)

Sam nic nie mierzy. Co sekundę pyta centralę (UDP `E`), a centrala odpowiada `K,<grzanie>,<okno>`.
**Gdy centrala milczy 10 s, wykonawca wyłącza nagrzewnicę i zatrzymuje silnik.**

| Element | Pin |
|---|---|
| Przekaźnik nagrzewnicy (IN) | D1 |
| Przekaźnik 1 silnika: prawo = otwieranie (IN) | D2 |
| Przekaźnik 2 silnika: lewo = zamykanie (IN) | D3 |
| Moduły przekaźników VCC / GND | **VU** (5 V z USB, lewa strona obok A0) / GND |

Silnik do przekaźników: schemat w `docs/schemat_przekazniki_silnik.svg` (COM do silnika, NO do plusa, NC do minusa).
Silnik ma osobną baterię, a jej minus łączymy z GND NodeMCU.

- Nagrzewnica włącza się poniżej `TEMP_ZIMNO` (19 °C), wyłącza powyżej `GRZEJ_WYL` (20,5 °C) i **nigdy przy otwartym oknie**.
- Tryb AUTO: silnik nie ma czujnika krańcowego, kręci przez `CZAS_RUCHU_MS` (4 s) i staje. Dostroić na modelu okna.
- Na płytce LoLin V3 (układ USB CH340) pin **VIN nie daje 5 V z USB**. 5 V z USB jest na pinie **VU**.
- Wentylator ma w środku diodę, więc kręci się tylko w jedną stronę. Dlatego `JEDEN_KIERUNEK = true`: oba kierunki włączają przekaźnik na **D3** (`PIN_DZIALAJACY`), a zmiana kierunku to postój na `PRZERWA_MS` (5 s) i ponowny start. Zwykły silnik bez diody: `JEDEN_KIERUNEK = false`.

### Sterowanie ręczne (monitor portu, 115200)

`pio device monitor -e esp8266`, potem jedna litera (bez Entera):

| Litera | Działanie |
|---|---|
| `p` / `l` | silnik w prawo / w lewo, kręci aż do `s` |
| `s` | stop silnika |
| `d` | demo: lewo 5 s, stop 5 s, prawo 5 s, stop 5 s... (inna litera kończy) |
| `g` / `n` | nagrzewnica włącz / wyłącz |
| `a` | powrót do trybu AUTO (centrala) |
| `?` | pomoc, stan i stan pinów D1–D3 |

Przed wgrywaniem zamknij monitor (ikona kosza) albo wgrywaj przyciskiem Upload w PlatformIO.
- ⚠️ Moduł przekaźników na 5 V, a ESP daje 3,3 V: jeśli przekaźnik **nie chce się wyłączyć**, zdjąć zworkę JD-VCC, podłączyć VCC do 3V3, a JD-VCC do VU.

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
