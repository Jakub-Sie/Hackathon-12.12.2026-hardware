# System Równowagi Klasy: dokumentacja dla zespołu web

> ⚠️ **Stan na 12.12.2026 (wieczór): to jest plan, NIE zaimplementowano go.** Żadna płytka nie
> wysyła dziś danych do serwera. Aktualna architektura, format danych i co trzeba dopisać, żeby
> serwer dostawał dane: `docs/architektura_aktualna.md`.

Ten dokument mówi, **co wysyła stacja bazowa** i **co ma zrobić serwer**. Format JSON poniżej to propozycja zespołu sprzętowego. Jeśli chcecie coś zmienić, uzgodnijcie to na początku dnia, bo zmiana po stronie Arduino oznacza ponowne wgrywanie programu.

## 1. Jak to działa

```
 [Opaska 1] ─┐  UDP (co 1 s)
 [Opaska 2] ─┤
             ▼
     [Stacja bazowa: UNO R4 WiFi]  ── POST /api/pomiary (co 5 s) ──►  [Serwer: wasz laptop]
      mierzy: temperatura, wilgotność,                                   zapis + strona WWW
      jakość powietrza w sali,          ◄── GET /api/zewnatrz (co 60 s)   (panel dla nauczyciela/jury)
      deszcz, głośność                                                        │
      reaguje: okno (serwo), LED,                                             ▼
      wskazówka, LCD                                         [zewnętrzne API jakości powietrza]
```

- Wszystkie urządzenia są w **jednej sieci Wi-Fi**: hotspot z telefonu (Wi-Fi szkoły często blokuje komunikację między urządzeniami).
- Serwer działa na laptopie w tej sieci. Zespół sprzętowy potrzebuje od was **adresu IP laptopa i portu**.
- Stacja działa także **bez serwera**: okno, LED i wskazówka reagują lokalnie. Serwer zbiera dane, pokazuje je, przechowuje historię i **dostarcza stacji dane o powietrzu na zewnątrz**.
- Hotspot musi mieć **dostęp do internetu**, bo serwer pobiera dane o smogu z zewnętrznego API.

## 2. Co musi zrobić serwer (minimum)

1. Nasłuchiwać na `0.0.0.0:8000` (nie `localhost`, bo stacja się nie połączy).
2. Przyjmować `POST /api/pomiary` z JSON-em (sekcja 3) i odpowiadać szybko (< 1 s) kodem `200`.
3. **Dopisać czas odbioru.** Arduino nie ma zegara, więc znacznik czasu nadaje serwer.
4. Zapisywać pomiary (SQLite, plik JSON albo nawet pamięć RAM na czas pokazu).
5. Pokazać stronę z aktualnym stanem i wykresami (sekcja 6).
6. Udostępniać stacji `GET /api/zewnatrz` z jakością powietrza za oknem (sekcja 3a).

## 3. Endpoint: `POST /api/pomiary`

- **Kto wysyła:** stacja bazowa, co **5 sekund**.
- **Nagłówek:** `Content-Type: application/json`
- **Protokół:** zwykły HTTP (bez HTTPS: sieć lokalna, a szyfrowanie mocno obciąża Arduino).

### Przykład zapytania

```json
{
  "stacja": "klasa-1",
  "uptime_s": 1234,
  "powietrze": {
    "temperatura_c": 22.4,
    "wilgotnosc_proc": 41,
    "gaz_wzrost": 35,
    "smog_surowy": 210,
    "zewn_smog": false,
    "zewn_zrodlo": "serwer",
    "deszcz": false,
    "okno_otwarte": false,
    "powod_okna": "OK",
    "waga": -12
  },
  "gwar": {
    "db_ponad_tlo": 9.5,
    "strefa": "praca",
    "waga": 3
  },
  "opaski": [
    {
      "id": "opaska-1",
      "polaczona": true,
      "aktywnosc_proc": 35,
      "sekundy_bezruchu": 12,
      "waga": 0
    }
  ]
}
```

### Pola

| Pole | Typ | Zakres | Znaczenie |
|---|---|---|---|
| `stacja` | string | | identyfikator stacji (na hackathon jedna: `klasa-1`) |
| `uptime_s` | int | ≥ 0 | sekundy od włączenia stacji; spadek do 0 = stacja się zrestartowała |
| `powietrze.temperatura_c` | float | ok. 0–50 | temperatura w sali, °C |
| `powietrze.wilgotnosc_proc` | int | 0–100 | wilgotność względna, % |
| `powietrze.gaz_wzrost` | int | ok. -100–500 | o ile odczyt czujnika gazu jest wyższy niż przy kalibracji (czyste powietrze). Liczba względna, **nie ppm** |
| `powietrze.smog_surowy` | int | 0–1023 | surowy odczyt lokalnego czujnika smogu (większy = gorzej) |
| `powietrze.zewn_smog` | bool | | czy stacja uznała, że na zewnątrz jest smog (tego użyła do decyzji o oknie) |
| `powietrze.zewn_zrodlo` | string | `serwer`, `czujnik` | skąd stacja wzięła informację o smogu: z `GET /api/zewnatrz` czy z własnego czujnika |
| `powietrze.deszcz` | bool | | czy czujnik deszczu jest mokry |
| `powietrze.okno_otwarte` | bool | | stan okna (serwo) |
| `powietrze.powod_okna` | string | `OK`, `duszno`, `zimno`, `smog`, `deszcz` | dlaczego okno jest w tym stanie |
| `gwar.db_ponad_tlo` | float | ok. -5–40 | głośność w dB ponad tło z kalibracji (względna, **nie dB SPL**) |
| `gwar.strefa` | string | `cisza`, `praca`, `chaos` | strefa gwaru |
| `opaski[].id` | string | | numer opaski (**bez imion**, patrz sekcja 7) |
| `opaski[].polaczona` | bool | | `false`, gdy stacja nie dostała danych od opaski przez 5 s |
| `opaski[].aktywnosc_proc` | int | 0–100 | w ilu % ostatnich sekund ręka się ruszała |
| `opaski[].sekundy_bezruchu` | int | ≥ 0 | od ilu sekund nie było ruchu |
| `*.waga` | int | -100–100 | położenie na „wadze” (sekcja 4) |

Tablica `opaski` może być pusta (`[]`), gdy żadna opaska nie działa.

### Odpowiedź serwera

```json
{ "ok": true }
```

- `200`: przyjęto. Przy błędnym JSON-ie odeślijcie `400` z `{"ok": false, "blad": "..."}`.
- Odpowiedź ma być **krótka** (do ok. 200 bajtów). Stacja i tak jej nie analizuje, poza kodem statusu.
- Stacja **nie ponawia** nieudanych wysyłek: jeśli serwer nie odpowie w 2 s, pomiar przepada, a kolejny przyjdzie za 5 s.

## 3a. Endpoint: `GET /api/zewnatrz` (powietrze za oknem)

Stacja pyta o ten endpoint **co 60 sekund** i na jego podstawie decyduje, czy wolno otworzyć okno. **Serwer nie musi odpytywać zewnętrznego API przy każdym zapytaniu stacji:** wystarczy pobierać dane co 10–15 min i trzymać je w pamięci (dane o smogu i tak zmieniają się co godzinę, a zewnętrzne API mają limity zapytań).

### Odpowiedź

```json
{
  "aktualne": true,
  "smog": false,
  "pm25": 18.4,
  "pm10": 31.0,
  "temperatura_c": 3.5,
  "indeks": "dobry",
  "zrodlo": "GIOŚ, stacja Warszawa-Marszałkowska",
  "pobrano": "2026-12-12T10:15:00+01:00"
}
```

| Pole | Typ | Czy stacja używa | Znaczenie |
|---|---|---|---|
| `aktualne` | bool | **tak** | `false`, gdy serwer nie ma świeżych danych (np. API nie odpowiada od ponad godziny). Stacja wtedy pomija dane z serwera |
| `smog` | bool | **tak** | `true` = na zewnątrz jest smog, **nie otwierać okna**. Decyzję podejmuje serwer (progi niżej) |
| `temperatura_c` | float lub `null` | **tak** | temperatura na zewnątrz. Poniżej 0°C stacja otwiera okno tylko przy dużej duchocie |
| `pm25`, `pm10` | float lub `null` | nie, tylko panel | stężenie pyłów w µg/m³ |
| `indeks` | string | nie, tylko panel | słowny indeks jakości powietrza, np. `bardzo dobry`, `dobry`, `umiarkowany`, `dostateczny`, `zły`, `bardzo zły` |
| `zrodlo`, `pobrano` | string | nie, tylko panel | skąd i kiedy pobrano dane (pokażcie to na stronie) |

**Ważne dla Arduino:**
- Pola `aktualne`, `smog` i `temperatura_c` muszą mieć **dokładnie te nazwy i typy** (`true`/`false` bez cudzysłowów).
- Cała odpowiedź ma mieć **do ok. 500 bajtów**: bez dodatkowych zagnieżdżonych obiektów i list.
- Nagłówek `Content-Type: application/json`, kod `200`.
- Endpoint działa bez logowania (tylko sieć lokalna).

### Kiedy `smog: true` (propozycja)

Najprościej: gdy indeks jakości powietrza jest **umiarkowany lub gorszy**. Jeśli liczycie sami z pyłów, przyjmijcie progi indeksu GIOŚ dla PM2.5 i PM10 (sprawdźcie aktualne progi w dokumentacji źródła). Progi trzymajcie w jednym miejscu w kodzie, żeby łatwo je zmienić podczas pokazu.

**Tryb pokazu:** dodajcie przełącznik w panelu „symuluj smog” (wymusza `smog: true`). Jury zobaczy wtedy, jak kartonowe okno zamyka się mimo duchoty w sali, a to najlepszy moment prezentacji.

### Skąd brać dane

Wybór należy do was. Przykładowe źródła dla Polski: **GIOŚ** (publiczne API, bez klucza), **Airly** (wymaga darmowego klucza), **Open-Meteo Air Quality** (bez klucza, dane modelowe). Przed hackathonem sprawdźcie, czy wybrane API działa i jaki ma format. Klucza API **nie wpisujcie do repozytorium**: trzymajcie go w pliku `.env` dodanym do `.gitignore`.

### Co robi stacja, gdy serwer nie odpowiada

Brak odpowiedzi albo `aktualne: false`: stacja używa **własnego czujnika smogu** z zestawu (mniej dokładnego). Okno nadal działa, a w danych z `POST /api/pomiary` pole `powietrze.zewn_zrodlo` pokaże `"czujnik"`.

## 4. Czym jest „waga” (najważniejsze dla wizualizacji)

Każdy z trzech wymiarów ma liczbę od **-100 do +100**:

| Waga | -100 (skrajność 1) | 0 (złoty środek) | +100 (skrajność 2) |
|---|---|---|---|
| `powietrze.waga` | duszno | świeże i czyste | smog lub zimno |
| `gwar.waga` | martwa cisza | żywa praca | chaos |
| `opaski[].waga` | za długo bez ruchu | praca z przerwami | ciągły ruch, chaos |

Przedział od **-35 do +35** to strefa „OK” (zielona). Tak samo działa wskazówka na stacji, więc strona i urządzenie pokazują to samo.

## 5. Testowanie bez sprzętu

W repozytorium jest symulator stacji (sam Python, bez instalowania bibliotek):

```bash
python3 narzedzia/symulator_stacji.py --url http://localhost:8000/api/pomiary
```

Zachowuje się jak prawdziwa stacja: co 5 s wysyła dane, a co 60 s pyta `GET /api/zewnatrz` i sprawdza, czy odpowiedź ma wymagane pola. Opcja `--raz` wykonuje jedno pytanie i jedną wysyłkę, po czym kończy. Ręczne sprawdzenie odpowiedzi dla stacji: otwórzcie `http://localhost:8000/api/zewnatrz` w przeglądarce. Szybki test ręczny:

```bash
curl -X POST http://localhost:8000/api/pomiary \
  -H "Content-Type: application/json" \
  -d '{"stacja":"klasa-1","uptime_s":1,"powietrze":{"temperatura_c":22,"wilgotnosc_proc":40,"gaz_wzrost":0,"smog_surowy":100,"deszcz":false,"okno_otwarte":false,"powod_okna":"OK","waga":0},"gwar":{"db_ponad_tlo":8,"strefa":"praca","waga":0},"opaski":[]}'
```

## 6. Propozycja strony (panel)

**Obowiązkowo:**
- **Trzy wagi** (np. półokrągłe wskaźniki albo suwaki od -100 do +100 z zieloną strefą na środku): Powietrze, Gwar, Ruch.
- **Wykresy w czasie** (ostatnie 15–30 min): temperatura, `gaz_wzrost`, `db_ponad_tlo`.
- **Porównanie „w sali / za oknem”:** temperatura w środku i na zewnątrz, indeks smogu, źródło i godzina pobrania danych.
- **Karta każdej opaski:** aktywność %, czas bezruchu, czy połączona.
- **Stan okna** i powód (`duszno`, `deszcz` itd.).
- **Status stacji:** „ostatni pomiar X s temu”. Po ponad 15 s bez danych: czerwony komunikat „brak połączenia ze stacją”.
- Automatyczne odświeżanie (co 2–5 s, polling wystarczy).

**Mile widziane, jeśli starczy czasu:**
- Komunikaty dla nauczyciela, np. „Duszno od 10 min, okno otwarte”, „Opaska 1: czas na przerwę ruchową”.
- Podsumowanie lekcji: ile % czasu każda waga była w złotym środku.
- Tryb pełnoekranowy na rzutnik dla jury.

Endpointy do odczytu danych (np. `GET /api/aktualne`, `GET /api/historia`) projektujecie sami, bo korzysta z nich tylko wasza strona.

## 7. Prywatność i bezpieczeństwo (ważne, to szkoła i małoletni)

- **Żadnych imion ani nazwisk** przy opaskach: tylko `opaska-1`, `opaska-2`. Nie dodawajcie w panelu pola do wpisania, kto nosi opaskę.
- Stacja **nie wysyła dźwięku**, tylko jedną liczbę głośności. Nie dodawajcie funkcji nagrywania.
- Serwer działa **tylko w sieci lokalnej**. Nie wystawiajcie go do internetu (np. przez ngrok) bez logowania.
- Dane są potrzebne tylko na pokaz: po hackathonie je usuńcie. Warto napisać to wprost na stronie, np. „Dane przechowywane tylko lokalnie, usuwane po zajęciach”.
- System **nie ocenia uczniów**. Na stronie piszcie „klasa”, „grupa”, „przypomnienie o przerwie”, nie „uczeń X się nie rusza”.

To mocne argumenty dla jury, warto je pokazać na stronie.

## 8. Do uzgodnienia między zespołami

- [ ] Adres IP laptopa z serwerem i port (domyślnie `8000`). Stacja ma go wpisanego w kodzie.
- [ ] Źródło danych o smogu i progi dla `smog: true`.
- [ ] Przełącznik „symuluj smog” w panelu do pokazu.
- [ ] Nazwa i hasło hotspotu.
- [ ] Ewentualne zmiany w formacie JSON: **na początku dnia**, nie po południu.
- [ ] Wspólny test: prawdziwa stacja i serwer, najpóźniej kilka godzin przed prezentacją.
