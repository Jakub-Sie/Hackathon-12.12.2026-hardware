#!/usr/bin/env python3
"""Symulator stacji bazowej Systemu Równowagi Klasy.

Wysyła na serwer dane w tym samym formacie co prawdziwa stacja (UNO R4 WiFi),
żeby zespół web mógł pracować bez sprzętu. Tylko biblioteka standardowa.

Użycie:
    python3 symulator_stacji.py --url http://localhost:8000/api/pomiary
    python3 symulator_stacji.py --raz          # jedno pytanie, jeden pomiar i koniec

Co 60 s pyta też GET /api/zewnatrz (powietrze za oknem) tak jak stacja
i sprawdza, czy odpowiedź ma pola, których potrzebuje Arduino.
"""
import argparse
import json
import random
import time
import urllib.error
import urllib.request


def ogranicz(x, lo, hi):
    return max(lo, min(hi, x))


class Stacja:
    def __init__(self):
        self.start = time.time()
        self.temp = 22.0
        self.gaz = 20
        self.smog = 150
        self.db = 8.0
        self.okno = False
        self.opaski = {"opaska-1": 0, "opaska-2": 0}  # sekundy bezruchu
        self.zewn_smog = None   # z serwera; None = brak danych, używamy „czujnika”
        self.zewn_temp = None

    def krok(self):
        # Powolne, losowe zmiany, żeby wykresy wyglądały realnie.
        self.temp = ogranicz(self.temp + random.uniform(-0.3, 0.35), 17, 28)
        self.gaz = ogranicz(self.gaz + random.randint(-15, 18), -20, 200)
        self.smog = ogranicz(self.smog + random.randint(-40, 40), 50, 900)
        self.db = ogranicz(self.db + random.uniform(-3, 3), -3, 30)
        deszcz = random.random() < 0.05
        if self.zewn_smog is None:
            zewn_smog, zrodlo = self.smog > 600, "czujnik"
        else:
            zewn_smog, zrodlo = self.zewn_smog, "serwer"
        bardzo_duszno = self.gaz > 160

        if deszcz:
            self.okno, powod = False, "deszcz"
        elif zewn_smog:
            self.okno, powod = False, "smog"
        elif self.temp < 19 or (self.zewn_temp is not None
                                and self.zewn_temp < 0 and not bardzo_duszno):
            self.okno, powod = False, "zimno"
        elif self.gaz > 80 or self.temp > 25:
            self.okno, powod = True, "duszno"
        else:
            self.okno, powod = False, "OK"
        if self.okno:  # otwarte okno przewietrza
            self.gaz -= 10
            self.temp -= 0.2

        duchota = max(ogranicz(self.gaz * 100 // 160, 0, 100),
                      ogranicz(int((self.temp - 22) * 20), 0, 100))
        zewn = 100 if zewn_smog else ogranicz(self.smog * 60 // 600, 0, 60)
        zewn = max(zewn, ogranicz(int((21 - self.temp) * 25), 0, 100))
        waga_pow = ogranicz(zewn - duchota, -100, 100)

        if self.db < 4:
            strefa, waga_gwar = "cisza", -ogranicz(int((4 - self.db) * 25), 0, 100)
        elif self.db > 18:
            strefa, waga_gwar = "chaos", ogranicz(int((self.db - 18) * 15 + 50), 0, 100)
        else:
            strefa, waga_gwar = "praca", int((self.db - 11) / 7 * 50)

        opaski = []
        for oid in self.opaski:
            if random.random() < 0.6:
                self.opaski[oid] += 5
            else:
                self.opaski[oid] = 0
            bez = self.opaski[oid]
            akt = random.randint(5, 80)
            if bez > 10:
                waga = -ogranicz(bez * 100 // 30, 0, 100)
            elif akt > 60:
                waga = ogranicz((akt - 60) * 100 // 40, 0, 100)
            else:
                waga = 0
            opaski.append({"id": oid, "polaczona": True, "aktywnosc_proc": akt,
                           "sekundy_bezruchu": bez, "waga": waga})

        return {
            "stacja": "klasa-1",
            "uptime_s": int(time.time() - self.start),
            "powietrze": {
                "temperatura_c": round(self.temp, 1),
                "wilgotnosc_proc": random.randint(35, 50),
                "gaz_wzrost": int(self.gaz),
                "smog_surowy": int(self.smog),
                "zewn_smog": zewn_smog,
                "zewn_zrodlo": zrodlo,
                "deszcz": deszcz,
                "okno_otwarte": self.okno,
                "powod_okna": powod,
                "waga": waga_pow,
            },
            "gwar": {"db_ponad_tlo": round(self.db, 1), "strefa": strefa, "waga": waga_gwar},
            "opaski": opaski,
        }


def wyslij(url, dane):
    req = urllib.request.Request(url, data=json.dumps(dane).encode(),
                                 headers={"Content-Type": "application/json"}, method="POST")
    try:
        with urllib.request.urlopen(req, timeout=2) as odp:
            print(f"{odp.status} <- {odp.read(200).decode(errors='replace')}")
    except urllib.error.HTTPError as e:
        print(f"{e.code} <- {e.read(200).decode(errors='replace')}")
    except (urllib.error.URLError, TimeoutError) as e:
        print(f"Brak połączenia z serwerem: {e}")


WYMAGANE_ZEWN = {"aktualne": bool, "smog": bool, "temperatura_c": (int, float, type(None))}


def pobierz_zewnatrz(url, stacja):
    """Pyta serwer o powietrze za oknem, tak jak zrobi to Arduino."""
    try:
        with urllib.request.urlopen(url, timeout=2) as odp:
            surowe = odp.read()
    except (urllib.error.URLError, TimeoutError) as e:
        print(f"GET zewnatrz: brak odpowiedzi ({e}) -> stacja użyje własnego czujnika")
        stacja.zewn_smog = stacja.zewn_temp = None
        return
    if len(surowe) > 500:
        print(f"UWAGA: odpowiedź ma {len(surowe)} B, Arduino oczekuje do ok. 500 B")
    try:
        d = json.loads(surowe)
    except json.JSONDecodeError:
        print("BŁĄD: GET zewnatrz nie zwrócił poprawnego JSON-a")
        return
    for pole, typ in WYMAGANE_ZEWN.items():
        if pole not in d:
            print(f"BŁĄD: brak pola '{pole}' w odpowiedzi GET zewnatrz")
            return
        if not isinstance(d[pole], typ) or (typ is bool) != isinstance(d[pole], bool):
            print(f"BŁĄD: pole '{pole}' ma zły typ: {d[pole]!r}")
            return
    print(f"GET zewnatrz OK: {d}")
    if d["aktualne"]:
        stacja.zewn_smog, stacja.zewn_temp = d["smog"], d["temperatura_c"]
    else:
        stacja.zewn_smog = stacja.zewn_temp = None


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--url", default="http://localhost:8000/api/pomiary")
    p.add_argument("--url-zewn", help="adres GET (domyślnie: ten sam serwer, /api/zewnatrz)")
    p.add_argument("--co", type=float, default=5.0, help="odstęp między pomiarami [s]")
    p.add_argument("--raz", action="store_true", help="wyślij jeden pomiar i zakończ")
    a = p.parse_args()

    url_zewn = a.url_zewn or a.url.rsplit("/api/", 1)[0] + "/api/zewnatrz"
    stacja = Stacja()
    ostatnie_zewn = 0.0
    while True:
        if time.time() - ostatnie_zewn >= 60:
            pobierz_zewnatrz(url_zewn, stacja)
            ostatnie_zewn = time.time()
        dane = stacja.krok()
        print(json.dumps(dane, ensure_ascii=False))
        wyslij(a.url, dane)
        if a.raz:
            break
        time.sleep(a.co)


if __name__ == "__main__":
    main()
