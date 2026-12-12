# Raport z testów sprzętu: 12.12.2026

Co zostało zrobione, co działa, co nie działa i dlaczego (pewne przyczyny oraz hipotezy),
jakie błędy pojawiły się po drodze. Aktualna architektura i format danych: `architektura_aktualna.md`.

Oznaczenia: ✅ działa (sprawdzone w logu lub potwierdzone na sprzęcie) · ⚠️ działa częściowo · ❌ nie działa.

## 1. Podsumowanie

| Element | Stan | Uwagi |
|---|---|---|
| Opaska (Nano 33 BLE) | ✅ | kroki, aktywność, bezruch; ogłasza się jako `Opaska-1` |
| Stacja (Nano 33 BLE): DHT11, czujnik dźwięku | ✅ | ok. 24 °C, 37–41 %, gwar reaguje na klaskanie |
| Opaska → stacja (Bluetooth) | ⚠️ | działa po poprawkach; pierwsza próba łączenia często się nie udaje, stacja sama się ratuje |
| Stacja → most ESP8266 (przewód) | ✅ | ok. 1 linia/s, sporadycznie przekłamany znak |
| Most → ekran (Wi-Fi UDP) | ⚠️ | dane dochodzą, ale z przerwami do ~25 s |
| Ekran TFT na UNO R4 | ✅ / ⚠️ | wyświetlanie działa; przy obecnym układzie często pokazuje „brak stac.” |
| Komunikacja z serwerem | ❌ | **niezaimplementowana**: żadna płytka nie wysyła danych do serwera |
| Listwa LED WS2812 (8 diod) | ❌ | nie świeci na żadnej płytce |
| ESP32-S3 nr 1 | ❌ | nie odpowiada (prawdopodobnie uszkodzony) |
| ESP32-S3 nr 2 | ❌ | działał, potem odlutowało się gniazdo USB |

## 2. Co zostało zrobione (chronologicznie)

1. **Test radia ESP32-S3** (`src/test_wifi_ble`): skan Wi-Fi i BLE, ogłaszanie `ESP32S3-TEST`.
2. **Stacja na ESP32-S3** (`src/stacja_esp`): DHT11 (GPIO 4), dźwięk LM393 (GPIO 5), listwa (GPIO 7),
   odbiór opaski przez BLE (NimBLE), wysyłka UDP do UNO R4.
3. **Ekran na UNO R4 WiFi** (`src/ekran`): dopisana obsługa UNO R4 do biblioteki ekranu
   (`lib/MCUFRIEND_kbv`), punkt dostępowy `RownowagaKlasy`, odbiór UDP, panel: powietrze / gwar / ruch.
4. **Opaska** (`src/opaska_nano`) wgrana na Nano 33 BLE, potem poprawki ponownego ogłaszania BLE.
5. Po awarii ESP32-S3: **stacja przeniesiona na Nano 33 BLE** (`src/stacja_nano`, ArduinoBLE),
   wysyłka przewodem UART.
6. **Most ESP8266** (`src/most_8266`): przewód od stacji → Wi-Fi UDP do ekranu.
7. Testy listwy LED (`src/test_led`, `src/test_led_8266`), test ekranu (`src/test_ekran`).
8. Dokumentacja: `architektura_aktualna.md`, ostrzeżenia w `api_dla_zespolu_web.md` i `system_rownowagi.md`.

## 3. Co nie działa i dlaczego

### 3.1 Ekran pokazuje „brak stac.”, choć most wysyła dane ⚠️ (NIEROZWIĄZANE)

**Objaw:** ekran ma czerwone „brak stac.” i kreski zamiast liczb. Jednocześnie:
- stacja wysyła linię `S,...` co sekundę bez przerw (log Nano),
- most ma `Wi-Fi OK` i przekazuje ok. 1 linię/s (log ESP8266),
- log ekranu pokazuje, że linie **dochodzą z przerwami**: np. 25 s bez danych, potem kilka linii,
  potem znów przerwa. Ekran uznaje stację za obecną tylko, gdy dostał dane w ostatnich 5 s
  (`TIMEOUT_MS = 5000`), więc przez większość czasu pokazuje „brak stac.”.
- Rysowanie samo w sobie działa: przy stacji na ESP32-S3 ekran pokazywał wszystko poprawnie.

**Możliwe przyczyny (do sprawdzenia po kolei):**
1. **Restart UNO = restart sieci Wi-Fi.** UNO tworzy sieć; po każdym odłączeniu/przełożeniu kabla
   most musi połączyć się od nowa, co trwało ponad 20 s (log: `stacja.czas=0` przez pierwsze 21 s).
   W trakcie testów kable były przekładane bardzo często.
2. **Gubienie pakietów UDP między ESP8266 a punktem dostępowym UNO R4.** UNO R4 obsługuje Wi-Fi przez
   osobny moduł (ESP32-S3 na płytce) i komendy przez UART; odbiór UDP w trybie punktu dostępowego
   może gubić pakiety. Z ESP32-S3 jako stacją problemu nie było, z ESP8266 jest.
3. **Usypianie radia ESP8266** (domyślny tryb oszczędzania energii) może opóźniać lub gubić wysyłki.
4. **Szum na pinie D0 UNO.** Ekran czyta też linie z przewodu (D0), który jest niepodłączony;
   w logu pojawiają się śmieciowe linie `E`. Nie psują danych (parsowane są tylko linie `S`/`O`),
   ale niepotrzebnie zajmują pętlę.

**Co warto zrobić:**
- w `src/most_8266/main.cpp` dodać `WiFi.setSleepMode(WIFI_NONE_SLEEP);` i sprawdzać wynik `udp.endPacket()`
  (licznik nieudanych wysyłek w logu),
- w `src/ekran/main.cpp` wydłużyć `TIMEOUT_MS` do 15 s i wyłączyć `odbierzPrzewod()`, gdy używany jest most,
- na ekranie pokazywać „ostatnie dane X s temu” zamiast samego OK/brak,
- po wszystkich poprawkach: nie przekładać kabli przez kilka minut i obserwować `[diag]` w logu ekranu.

**Zrobione w gałęzi `poprawki-komunikacji` (skompilowane, jeszcze nie sprawdzone na sprzęcie):**
wszystkie punkty powyżej, a do tego przewód 9600 bodów z sumą kontrolną (koniec przekłamanych linii, błąd nr 14),
ponowne łączenie Wi-Fi w moście po 15 s, dioda mostu jako wskaźnik stanu, liczniki w logach mostu i ekranu,
ostrzeżenie o starym firmware Wi-Fi w UNO R4. Poprawiony też błąd w stacji: `#define PIN_LED 6` nadpisywał
diodę płytki (`LED_BUILTIN`), więc dioda „opaska połączona” nie działała, a pin 6 listwy był przełączany.

**Sprawdzone na sprzęcie (12.12.2026, popołudnie), cały tor opaska → stacja → most → ekran:**
- 120 s bez opasek: 116/116 linii doszło do ekranu, 0 odrzuconych, jedyna przerwa = celowy restart (2,1 s).
- Z opaską: połączenie po ok. 6 s, linie `O` co 1 s na ekranie, 0 odrzuconych; przerwa 3,2 s tylko
  w chwili łączenia (stacja przerywa skan).
- Przyczyny przerw, które znaleziono i usunięto: (1) ArduinoBLE 1.5.0 — po `BLE.end()` nie startował
  ponownie, a skan nie znajdował opaski → przypięta wersja 1.3.7; (2) odświeżanie skanu co 10 s
  blokowało stację na ok. 3 s (zmierzone: `stopScan` 1000 ms, `scanForUuid` 2002 ms).

### 3.2 Komunikacja z serwerem ❌ (NIEZROBIONE)
W kodzie nie ma żadnego zapytania HTTP. Plan z `api_dla_zespolu_web.md` (`POST /api/pomiary`,
`GET /api/zewnatrz`) nie został wdrożony. Dodatkowo sieć `RownowagaKlasy` tworzona przez UNO nie ma
internetu, a laptop z serwerem nie jest w tej sieci. Propozycja rozwiązania: `architektura_aktualna.md`.

### 3.3 Listwa LED WS2812 ❌
- Na początku dane były podłączone do **DOUT** zamiast **DIN** (błąd okablowania, poprawiony).
- Po poprawce listwa dalej nie świeciła. Sprawdzone:
  - ESP32-S3, GPIO 7, biblioteka Adafruit NeoPixel: ciemno,
  - ESP32-S3, funkcja wbudowana `rgbLedWrite` na GPIO 7: ciemno, a **ta sama funkcja zapala diodę RGB
    na płytce ESP** → sygnał z mikrokontrolera jest poprawny,
  - zasilanie listwy z 5V i z 3V3 ESP: ciemno,
  - ESP8266 NodeMCU, D4, osobny zasilacz 5V, GND wspólne: ciemno.
- **Wniosek:** uszkodzona listwa (najczęściej pierwsza dioda, która blokuje sygnał do kolejnych)
  albo zimny lut / przerwany przewód na DIN. Program jest w porządku.
- Moduł HW-159 (DIN/VCC/GND) nie został przetestowany: decyzja zespołu, że LED-ów nie robimy.

### 3.4 ESP32-S3 nr 1 ❌
Układ USB płytki (CP2102, port COM27) działa, ale sam ESP32-S3 nie wysyła ani bajtu: brak logu startowego
po RST, esptool: `Failed to connect ... No serial data received`, także po ręcznym BOOT + RST.
Najpewniej uszkodzony mikrokontroler albo przerwane połączenie między nim a układem USB.

### 3.5 ESP32-S3 nr 2 ❌ (po awarii mechanicznej)
Działał (stacja: czujniki, Wi-Fi, BLE), potem **odlutowało się gniazdo USB**. Ma wgrany najnowszy
`stacja_esp`. Uwaga: bardzo słaby odbiór radiowy (wszystkie sieci ok. −93 dBm); jeśli to wersja
z gniazdem na zewnętrzną antenę (oznaczenie modułu z „U”), potrzebuje anteny.

## 4. Błędy napotkane po drodze i jak je naprawiono lub obeszliśmy

| # | Błąd / objaw | Przyczyna | Co zrobiono |
|---|---|---|---|
| 1 | Biblioteka ekranu: `#error MCU unsupported` | MCUFRIEND_kbv nie obsługuje UNO R4 (Renesas RA4M1) | dopisany blok `ARDUINO_UNOR4_WIFI` w `lib/MCUFRIEND_kbv/utility/mcufriend_shield.h` (sterowanie rejestrami portów); ekran ILI9340, pełne zamalowanie 75 ms |
| 2 | Biały ekran po pierwszym teście | test wypisywał ID tylko raz na starcie, a port USB UNO R4 znika przy resecie | test powtarza diagnostykę co 3 s; potem ekran zadziałał |
| 3 | Kompilacja: `readReg32 is protected` | metoda prywatna w bibliotece | użyto publicznego `readReg(reg, index)` |
| 4 | Stacja ESP32-S3 stawała na ~30 s | NimBLE `connect()` czeka domyślnie 30 s, gdy opaska zniknie | `setConnectTimeout(5000)` |
| 5 | Opaska „połączona” (dioda L), ale bez danych | połączenie zerwane po cichu po jednej stronie | stacja rozłącza opaskę milczącą 8 s; opaska po rozłączeniu od razu się ogłasza |
| 6 | Po resecie opaska wolno mruga diodą L i nic nie robi | **podwójne** naciśnięcie RESET = tryb wgrywania (bootloader) w Nano 33 BLE | naciskać RESET **raz** |
| 7 | Pierwszy pakiet z opaski ma `id=0` | pusta wartość charakterystyki tuż po połączeniu | ekran i stacja pomijają `id 0` |
| 8 | Stacja Nano: po nieudanym łączeniu przestaje znajdować opaskę | ArduinoBLE zostaje w stanie „łączenia” i nie skanuje | restart Bluetooth (`BLE.end()`/`BLE.begin()`) po nieudanym łączeniu i po 30 s bez opaski |
| 9 | Stacja Nano połączona, ale nie dostaje danych | powiadomienia (notify) w ArduinoBLE w roli centrali nie docierały | stacja sama czyta charakterystykę co 1 s |
| 10 | Połączenie z opaską zrywało się po kilku sekundach | skanowanie w trakcie połączenia (ArduinoBLE) | przy połączonej opasce stacja nie skanuje (`MAKS_OPASEK = 1`) |
| 11 | Opaska po zerwaniu nie ogłaszała się ponownie | nieudane łączenie wyłącza ogłaszanie bez zmiany stanu | opaska ponawia ogłaszanie co 3 s (**w kodzie, NIE wgrane na opaskę**) |
| 12 | Brak dostępu do pinów UNO (D0, 5V, GND) | nakładka TFT zajmuje wszystkie złącza | most ESP8266 zamiast przewodu do UNO |
| 13 | Nano 33 BLE (3,3 V) a UNO R4 (5 V) | różne poziomy logiczne; Nano nie toleruje 5 V | most ESP8266 (też 3,3 V), bez konwertera |
| 14 | Przekłamana linia `O,,-90,...` | błędy bitów w programowym UART ESP8266 (38400 bodów) przy pracy Wi-Fi | linia odrzucana przez parser; warto zejść do 9600 bodów |
| 15 | ESP8266 zamiast ESP32 („D4”) | płytka NodeMCU ESP8266 nie ma Bluetooth | użyta tylko jako most Wi-Fi |
| 16 | Opaski nie da się podłączyć bezpośrednio do UNO R4 | UNO R4 WiFi nie obsługuje Wi-Fi i Bluetooth jednocześnie (jeden moduł radiowy) | opaska łączy się ze stacją, nie z UNO |
| 17 | Częste zmiany portów COM (COM12/13/16/17/27/28/29) | przekładanie płytek przy małej liczbie kabli USB | port zawsze sprawdzany przed wgraniem |
| 18 | Wgrywanie przerwane: `Cannot configure port` | płytkę odłączono w trakcie wgrywania | ponowne wgranie po podłączeniu |

## 5. Stan płytek na koniec

| Płytka | Wgrany program | Uwagi |
|---|---|---|
| UNO R4 WiFi + TFT | `uno_r4_ekran` (z diagnostyką `[diag]` co 3 s na Serial) | |
| Nano 33 BLE (stacja) | `nano33ble_stacja` (najnowszy) | |
| NodeMCU ESP8266 | `esp8266_most` | Serial 115200: status Wi-Fi i licznik linii co 5 s |
| Nano 33 BLE (opaska) | `nano33ble` **starsza wersja** | brak ponawiania ogłaszania co 3 s; wgrać aktualny kod |
| ESP32-S3 nr 2 | `esp32_s3_stacja` (najnowszy) | gniazdo USB do przylutowania |

## 6. Następne kroki (od najważniejszego)
1. Wgrać aktualną opaskę (`pio run -e nano33ble -t upload`).
2. Ustabilizować most → ekran (sekcja 3.1).
3. Dopisać wysyłkę do serwera (`architektura_aktualna.md`, sekcja „Komunikacja z serwerem”).
4. Nowa listwa LED albo rezygnacja z LED-ów w prezentacji.
5. Przed oddaniem: `TRYB_DEMO` w `include/config.h` i usunięcie diagnostyki `[diag]` z ekranu.
