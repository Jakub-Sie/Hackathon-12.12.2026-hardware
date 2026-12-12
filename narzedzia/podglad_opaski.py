#!/usr/bin/env python3
"""Podgląd opaski w przeglądarce: kroki, dystans, aktywność, bezruch, waga ruchu.

Źródła danych (wybierz jedno):
  --port COM16   UNO R4 WiFi z programem src/odbiornik_ble (dane, które dostaje UNO)
  --ble          laptop łączy się z opaską sam przez Bluetooth (zapas, gdy UNO nie działa;
                 wymaga: pip install bleak)

Strona: http://localhost:8080 (z telefonu w tej samej sieci: http://<IP laptopa>:8080)
Wymaga: pip install pyserial (dla --port)
"""
import argparse
import asyncio
import collections
import http.server
import json
import socket
import struct
import threading
import time

UUID_USLUGI = "4f9a0000-3c2b-4e1a-9d6b-7a5c2e8f1b00"
UUID_DANYCH = "4f9a0001-3c2b-4e1a-9d6b-7a5c2e8f1b00"

blokada = threading.Lock()
stan = {
    "zrodlo": "",
    "status": "uruchamianie...",
    "pakiet": None,
    "czas": 0.0,
    "historia": collections.deque(maxlen=900),   # (czas, kroki) – ok. 15 min
    "log": collections.deque(maxlen=15),
}


def ustaw_status(tekst):
    with blokada:
        stan["status"] = tekst
    print(tekst, flush=True)


def zapisz(id_, waga, akt, bez, kroki, kad, cm):
    teraz = time.time()
    with blokada:
        stan["pakiet"] = {"id": id_, "waga": waga, "aktywnosc": akt, "bezruch_s": bez,
                          "kroki": kroki, "kadencja": kad, "dystans_m": cm / 100}
        stan["czas"] = teraz
        stan["historia"].append((round(teraz, 1), kroki))


def dopisz_log(linia):
    with blokada:
        stan["log"].append(time.strftime("%H:%M:%S ") + linia)


# --------------------------- źródło: UNO R4 przez USB ---------------------------
def watek_port(nazwa):
    import serial
    while True:
        try:
            with serial.Serial(nazwa, 115200, timeout=1) as s:
                ustaw_status(f"połączono z UNO na {nazwa}, czekam na dane z opaski")
                while True:
                    linia = s.readline().decode(errors="replace").strip()
                    if not linia:
                        continue
                    dopisz_log(linia)
                    if linia.startswith("O,"):
                        try:
                            pola = [int(x) for x in linia[2:].split(",")]
                            if len(pola) == 7:
                                zapisz(*pola)
                        except ValueError:
                            pass
                    elif "Blad" in linia or "Szukam" in linia or "rozlacz" in linia:
                        ustaw_status("UNO: " + linia)
        except Exception as e:  # port zajęty / odłączony – próbujemy dalej
            ustaw_status(f"brak portu {nazwa} ({e.__class__.__name__}), ponawiam...")
            time.sleep(2)


# --------------------------- źródło: Bluetooth laptopa ---------------------------
def watek_ble():
    from bleak import BleakClient, BleakScanner

    async def petla():
        while True:
            ustaw_status("szukam opaski przez Bluetooth laptopa...")
            urz = await BleakScanner.find_device_by_filter(
                lambda d, ad: UUID_USLUGI in [u.lower() for u in ad.service_uuids], timeout=10)
            if not urz:
                continue
            try:
                async with BleakClient(urz) as k:
                    ustaw_status(f"połączono z {urz.name or 'opaską'} przez Bluetooth laptopa")

                    def pakiet(_, b):
                        id_, waga, akt, kad, bez, kroki, cm = struct.unpack("<BbBBHII", bytes(b))
                        zapisz(id_, waga, akt, bez, kroki, kad, cm)
                        dopisz_log(f"BLE: id={id_} kroki={kroki} akt={akt}% bezruch={bez}s")

                    await k.start_notify(UUID_DANYCH, pakiet)
                    while k.is_connected:
                        await asyncio.sleep(1)
            except Exception as e:
                ustaw_status(f"zerwane połączenie BLE ({e.__class__.__name__}), ponawiam...")
            await asyncio.sleep(1)

    asyncio.run(petla())


# ------------------------------------ WWW ------------------------------------
class Obsluga(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def wyslij(self, tresc, typ):
        dane = tresc.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", typ)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(dane)))
        self.end_headers()
        self.wfile.write(dane)

    def do_GET(self):
        if self.path.startswith("/dane"):
            with blokada:
                odp = {
                    "zrodlo": stan["zrodlo"],
                    "status": stan["status"],
                    "pakiet": stan["pakiet"],
                    "wiek_s": round(time.time() - stan["czas"], 1) if stan["czas"] else None,
                    "historia": list(stan["historia"]),
                    "log": list(stan["log"]),
                }
            self.wyslij(json.dumps(odp), "application/json")
        elif self.path == "/" or self.path.startswith("/?"):
            self.wyslij(STRONA, "text/html; charset=utf-8")
        else:
            self.send_error(404)


def adresy_ip():
    try:
        return [ip for ip in socket.gethostbyname_ex(socket.gethostname())[2] if not ip.startswith("127.")]
    except OSError:
        return []


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = p.add_mutually_exclusive_group(required=True)
    g.add_argument("--port", help="port szeregowy UNO R4, np. COM16")
    g.add_argument("--ble", action="store_true", help="łącz z opaską Bluetoothem laptopa")
    p.add_argument("--www", type=int, default=8080, help="port strony (domyślnie 8080)")
    a = p.parse_args()

    if a.port:
        stan["zrodlo"] = f"UNO R4 ({a.port})"
        threading.Thread(target=watek_port, args=(a.port,), daemon=True).start()
    else:
        stan["zrodlo"] = "Bluetooth laptopa (bez UNO)"
        threading.Thread(target=watek_ble, daemon=True).start()

    serwer = http.server.ThreadingHTTPServer(("0.0.0.0", a.www), Obsluga)
    print(f"Strona: http://localhost:{a.www}")
    for ip in adresy_ip():
        print(f"   z telefonu (ta sama sieć): http://{ip}:{a.www}")
    print("Zatrzymanie: Ctrl+C")
    try:
        serwer.serve_forever()
    except KeyboardInterrupt:
        pass


STRONA = r"""<!doctype html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Podgląd opaski</title>
<style>
:root {
  --tlo: #f5f6f8; --karta: #ffffff; --tekst: #1d2330; --przygaszony: #687186;
  --linia: #dde1e8; --akcent: #2f6fdf; --ok: #23a26d; --uwaga: #d98a1c; --zle: #d2453b;
}
@media (prefers-color-scheme: dark) {
  :root:not([data-theme="light"]) {
    --tlo: #12151b; --karta: #1b2029; --tekst: #e8ebf1; --przygaszony: #9aa3b5;
    --linia: #2c3340; --akcent: #6d9cf0; --ok: #3cc28a; --uwaga: #eba640; --zle: #ef6a60;
  }
}
* { box-sizing: border-box; }
body { margin: 0; background: var(--tlo); color: var(--tekst);
  font: 16px/1.4 system-ui, -apple-system, "Segoe UI", sans-serif; }
main { max-width: 960px; margin: 0 auto; padding: 20px 16px 40px; }
header { display: flex; flex-wrap: wrap; align-items: baseline; justify-content: space-between; gap: 8px; }
h1 { font-size: 1.4rem; margin: 0; }
.status { display: flex; align-items: center; gap: 8px; color: var(--przygaszony); font-size: .9rem; }
.kropka { width: 10px; height: 10px; border-radius: 50%; background: var(--zle); flex: none; }
.kropka.ok { background: var(--ok); }
.siatka { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 12px; margin-top: 16px; }
.karta { background: var(--karta); border: 1px solid var(--linia); border-radius: 12px; padding: 14px 16px; }
.etykieta { color: var(--przygaszony); font-size: .85rem; }
.wartosc { font-size: 2.2rem; font-weight: 650; font-variant-numeric: tabular-nums; line-height: 1.15; }
.jedn { font-size: 1rem; font-weight: 400; color: var(--przygaszony); margin-left: 4px; }
.duza .wartosc { font-size: 3.2rem; }
.waga { margin-top: 12px; }
.pasek { position: relative; height: 18px; border-radius: 9px; margin: 10px 0 6px;
  background: linear-gradient(90deg, var(--zle) 0%, var(--uwaga) 22%, var(--ok) 32.5%, var(--ok) 67.5%, var(--uwaga) 78%, var(--zle) 100%); }
.znacznik { position: absolute; top: -5px; width: 4px; height: 28px; border-radius: 2px;
  background: var(--tekst); transform: translateX(-2px); transition: left .4s; }
.podpisy { display: flex; justify-content: space-between; color: var(--przygaszony); font-size: .8rem; }
.test { display: flex; flex-wrap: wrap; align-items: center; gap: 12px; margin-top: 12px; }
button { font: inherit; padding: 8px 14px; border-radius: 8px; border: 1px solid var(--akcent);
  background: var(--akcent); color: #fff; cursor: pointer; }
button.drugi { background: transparent; color: var(--akcent); }
canvas { width: 100%; height: 160px; display: block; margin-top: 8px; }
pre { margin: 8px 0 0; font-size: .8rem; color: var(--przygaszony); white-space: pre-wrap; word-break: break-all;
  max-height: 220px; overflow: auto; }
footer { margin-top: 16px; color: var(--przygaszony); font-size: .8rem; }
</style>
</head>
<body>
<main>
  <header>
    <h1>Podgląd opaski</h1>
    <div class="status"><span id="kropka" class="kropka"></span><span id="status">łączenie...</span></div>
  </header>

  <div class="siatka">
    <div class="karta duza"><div class="etykieta">Kroki</div><div class="wartosc" id="kroki">–</div></div>
    <div class="karta duza"><div class="etykieta">Dystans</div><div class="wartosc"><span id="dystans">–</span><span class="jedn">m</span></div></div>
    <div class="karta"><div class="etykieta">Tempo</div><div class="wartosc"><span id="kadencja">–</span><span class="jedn">kroków/min</span></div></div>
    <div class="karta"><div class="etykieta">Aktywność</div><div class="wartosc"><span id="aktywnosc">–</span><span class="jedn">%</span></div></div>
    <div class="karta"><div class="etykieta">Bez ruchu od</div><div class="wartosc"><span id="bezruch">–</span><span class="jedn">s</span></div></div>
  </div>

  <div class="karta waga">
    <div class="etykieta">Waga ruchu: <b id="wagaTxt">–</b></div>
    <div class="pasek"><div class="znacznik" id="znacznik" style="left:50%"></div></div>
    <div class="podpisy"><span>−100 za długo bez ruchu</span><span>0 złoty środek</span><span>+100 ciągły ruch</span></div>
  </div>

  <div class="karta" style="margin-top:12px">
    <div class="etykieta">Test kroków: kliknij „Start”, przejdź np. 20 kroków, porównaj.</div>
    <div class="test">
      <button id="start">Start testu</button>
      <button id="stop" class="drugi">Wyzeruj</button>
      <span>W teście: <b id="testKroki">–</b> kroków, <b id="testDystans">–</b> m</span>
    </div>
  </div>

  <div class="karta" style="margin-top:12px">
    <div class="etykieta">Kroki w czasie (ostatnie ok. 15 min)</div>
    <canvas id="wykres"></canvas>
  </div>

  <div class="karta" style="margin-top:12px">
    <div class="etykieta">Ostatnie linie od źródła</div>
    <pre id="log"></pre>
  </div>
  <footer>Źródło: <span id="zrodlo"></span>. Opaska wysyła tylko liczby o ruchu: bez lokalizacji i bez imion.</footer>
</main>
<script>
const $ = id => document.getElementById(id);
let ostatnie = null, start = null;

$("start").onclick = () => { if (ostatnie) start = { kroki: ostatnie.kroki, m: ostatnie.dystans_m }; pokazTest(); };
$("stop").onclick = () => { start = null; pokazTest(); };

function pokazTest() {
  if (!start || !ostatnie) { $("testKroki").textContent = "–"; $("testDystans").textContent = "–"; return; }
  $("testKroki").textContent = ostatnie.kroki - start.kroki;
  $("testDystans").textContent = (ostatnie.dystans_m - start.m).toFixed(1);
}

function rysuj(hist) {
  const c = $("wykres"), dpr = window.devicePixelRatio || 1;
  const w = c.clientWidth, h = c.clientHeight;
  c.width = w * dpr; c.height = h * dpr;
  const g = c.getContext("2d"); g.scale(dpr, dpr); g.clearRect(0, 0, w, h);
  const css = getComputedStyle(document.documentElement);
  g.strokeStyle = css.getPropertyValue("--linia"); g.lineWidth = 1;
  g.beginPath(); g.moveTo(0, h - 0.5); g.lineTo(w, h - 0.5); g.stroke();
  if (hist.length < 2) return;
  const t0 = hist[0][0], t1 = hist[hist.length - 1][0];
  const k0 = hist[0][1], k1 = Math.max(hist[hist.length - 1][1], k0 + 1);
  g.strokeStyle = css.getPropertyValue("--akcent"); g.lineWidth = 2; g.beginPath();
  hist.forEach(([t, k], i) => {
    const x = (t - t0) / Math.max(t1 - t0, 1) * (w - 4) + 2;
    const y = h - 4 - (k - k0) / (k1 - k0) * (h - 12);
    i ? g.lineTo(x, y) : g.moveTo(x, y);
  });
  g.stroke();
  g.fillStyle = css.getPropertyValue("--przygaszony"); g.font = "12px system-ui";
  g.fillText("+" + (hist[hist.length - 1][1] - k0) + " kroków", 6, 14);
}

async function odswiez() {
  try {
    const d = await (await fetch("/dane", { cache: "no-store" })).json();
    $("zrodlo").textContent = d.zrodlo;
    const swieze = d.wiek_s !== null && d.wiek_s < 5;
    $("kropka").classList.toggle("ok", swieze);
    $("status").textContent = swieze ? "dane na żywo" : (d.wiek_s !== null ? `brak nowych danych od ${Math.round(d.wiek_s)} s · ${d.status}` : d.status);
    if (d.pakiet) {
      const p = ostatnie = d.pakiet;
      $("kroki").textContent = p.kroki;
      $("dystans").textContent = p.dystans_m.toFixed(1);
      $("kadencja").textContent = p.kadencja;
      $("aktywnosc").textContent = p.aktywnosc;
      $("bezruch").textContent = p.bezruch_s;
      $("wagaTxt").textContent = (p.waga > 0 ? "+" : "") + p.waga;
      $("znacznik").style.left = ((p.waga + 100) / 2) + "%";
      pokazTest();
    }
    rysuj(d.historia);
    $("log").textContent = d.log.slice().reverse().join("\n");
  } catch (e) {
    $("kropka").classList.remove("ok");
    $("status").textContent = "brak połączenia z programem podglad_opaski.py";
  }
}
odswiez();
setInterval(odswiez, 1000);
</script>
</body>
</html>
"""

if __name__ == "__main__":
    main()
