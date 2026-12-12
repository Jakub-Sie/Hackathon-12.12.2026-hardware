# System Równowagi Klasy: lista części (stan na 12.12.2026)

✅ mamy  ·  ❓ mamy, ale trzeba sprawdzić  ·  ❌ brakuje

## 1. Stacja bazowa

| Rola | Część | Stan | Uwagi |
|---|---|---|---|
| Mózg stacji, Wi-Fi | Arduino UNO R4 WiFi (mamy 3) | ✅ | 1 w stacji, 2 jako zapas |
| Temperatura i wilgotność w sali | czujnik temp./wilgotności, DHT11 | ✅ | jeśli „czujnik temperatury i wilgotności” to DHT22, bierzemy go (dokładniejszy). Przy DHT11 zmienić w kodzie `DHT22` na `DHT11` |
| **Duchota w sali** | **czujnik gazu** | ❌ | **bez niego okno nie otworzy się z powodu duchoty.** Wziąć z zestawu (wsr-05520) |
| Smog za oknem | dane z serwera (`GET /api/zewnatrz`) | ✅ | lokalny czujnik smogu tylko jako zapas, gdy serwer padnie (opcjonalny) |
| Deszcz | MH sensor „flying-fish” | ❓ | sprawdzić, czy to czujnik deszczu (płytka z paskami) |
| Gwar | 2 mikrofony analogowe, czujnik głośności MOD-06765 | ✅ | wystarczy jeden; wybrać ten z wyjściem analogowym (AO) i najlepszą czułością |
| Pasek gwaru | WS2812B / listwa 8× WS2812 | ✅ | |
| Wskazówka „wagi” | serwo SG90-HV | ✅ | |
| Wyświetlacz | wyświetlacz LCD lub OLED 0,96" | ❓ | sprawdzić, czy LCD ma moduł I2C (4 piny: GND, VCC, SDA, SCL). Jeśli nie, użyć OLED-a (też I2C, wymaga zmiany kodu). **TFT-nakładki na UNO nie używać**: zajmuje prawie wszystkie piny |
| Przycisk (zmiana wagi, kalibracja) | czujnik dotyku | ✅ | dotyk wygląda lepiej niż przycisk; działa w kodzie tak samo |
| Sygnały dźwiękowe | buzzer (mamy 3) | ✅ | |

## 2. Okno (model obok stacji)

| Rola | Część | Stan | Uwagi |
|---|---|---|---|
| Otwieranie okna | serwo MG995 (mamy 2) | ✅ | do kartonu wystarczy też SG90-HV |
| Potwierdzenie, że okno jest zamknięte | kontaktron | ✅ | magnes na skrzydle okna, kontaktron na ramie |
| Zasilanie serw | baterie | ✅ | potrzebny ❓ **koszyczek 4×AA** (jest w zestawie). GND serw połączyć z GND Arduino |
| Konstrukcja okna | karton, taśma, klej | ❌ | przynieść |

## 3. Opaska na rękę (× 2)

| Rola | Część | Stan | Uwagi |
|---|---|---|---|
| Mózg opaski i akcelerometr | Arduino Nano 33 (mamy 2) | ❓ | ma akcelerometr na płytce. **Sprawdzić wersję:** IoT (Wi-Fi) czy BLE (Bluetooth): od tego zależy kod |
| Wibracja | mini silnik wibracyjny (mamy 2) | ✅ | |
| Sterowanie silnikiem | „bcc5515410” | ❓ | jeśli to tranzystor BC547, to pasuje. Inaczej potrzebny tranzystor NPN |
| Rezystor na bazę tranzystora | rezystory 330 Ω | ✅ | **dwa szeregowo (660 Ω)**, żeby nie przeciążyć pinu Nano 33 |
| Ochrona przed skokiem napięcia | dioda (1N4148 lub 1N4007) | ❌ | równolegle do silnika; zapytać organizatora |
| Zasilanie | baterie | ✅ | 3–4×AA do pinu VIN Nano 33 albo powerbank przez USB |
| Pasek | rzep / gumka | ❌ | przynieść |

Plan B, gdyby Nano 33 nie zadziałało: ESP32-S3 (mamy 2), ale wtedy potrzebny **akcelerometr MPU-6050** ❌. HMC5883L to kompas, nie akcelerometr: do opaski się nie nadaje.

## 4. Wspólne

| Część | Stan | Uwagi |
|---|---|---|
| **Płytka stykowa** | ❌ | zapytać organizatora albo przynieść |
| Przewody M-M, M-Ż, Ż-Ż | ❓ | z zestawu |
| Telefon z hotspotem i internetem | ❌ | przynieść |
| Laptop z serwerem (zespół web) i laptop do wgrywania | ❌ | przynieść |

## 5. Mamy, ale nie potrzebujemy (zapas lub dodatki)

| Część | Ewentualny dodatek, jeśli zostanie czas |
|---|---|
| Przekaźnik | włącza prawdziwy wentylator, gdy jest duszno: druga „korekta” obok okna |
| Czujnik obecności | gdy w sali nikogo nie ma, stacja nie otwiera okna i oszczędza ciepło |
| Czytnik kart SD | zapis pomiarów, gdy serwer nie działa |
| Ekran OLED 0,96" | jeśli LCD okaże się bez I2C |
| 2× ESP32-S3, 2× ESP8266, akcelerometry HMC5883L | plan B opaski / zapas |
| 2× moduł SIM7000E | niepotrzebny (sieć daje hotspot) |
| Num pad, moduł RFID | niepotrzebne |
| Głośnik 8 Ω 0,5 W | buzzery wystarczą; głośnik wymagałby tranzystora |
| Konwerter poziomów logicznych, USB-UART | niepotrzebne przy Nano 33 |
| TFT-nakładka na UNO | nie używać w stacji (zajmuje piny czujników) |

## ❌ Czego brakuje: do zdobycia rano

1. **Czujnik gazu.** Bez niego nie działa główna funkcja okna. Najważniejsze!
2. **Płytka stykowa.**
3. **Dioda** do silniczków wibracyjnych (2 szt.).
4. **Koszyczek na 4×AA** do serw.
5. Do przyniesienia: karton, pasek na opaskę, hotspot, laptopy.

## ❓ Do sprawdzenia

1. **Nano 33: IoT czy BLE?** (napis na płytce).
2. **„bcc5515410”**: co jest napisane na obudowie (czy to tranzystor BC547)?
3. **„flying-fish”**: czy to czujnik deszczu?
4. **Wyświetlacz LCD**: czy ma moduł I2C z tyłu?
5. **Czujnik temperatury i wilgotności**: DHT22 czy inny?
