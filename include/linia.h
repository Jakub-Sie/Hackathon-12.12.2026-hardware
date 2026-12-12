// Wspólne dla stacji, mostu i ekranu: suma kontrolna linii na przewodzie i sprawdzanie formatu.
//
// Linie danych (opis pól: docs/architektura_aktualna.md):
//   S,temp×10,wilgotnosc,gwar%×10,wagaPowietrze,wagaGwar,okno(0/1),powod
//   O,id,waga,aktywnosc%,bezruch_s,kroki,kroki_na_min,dystans_cm
//
// Na przewodzie (stacja -> most) linia ma na końcu sumę kontrolną "*HH", jak w GPS (NMEA):
//   S,243,41,12,0,0,0,OK*78
// HH to XOR wszystkich znaków przed '*', zapisany szesnastkowo. Programowy UART w ESP8266
// czasem przekłamuje bity, gdy pracuje Wi-Fi: dzięki sumie taka linia jest odrzucana,
// zamiast pokazać na ekranie złą liczbę. Przez Wi-Fi (UDP) linia idzie już bez sumy.
#pragma once
#include <string.h>

inline unsigned char sumaLinii(const char *s, size_t n) {
  unsigned char x = 0;
  for (size_t i = 0; i < n; i++) x ^= (unsigned char)s[i];
  return x;
}

// Dopisuje "*HH" na końcu linii. Bufor musi mieć miejsce na 3 dodatkowe znaki.
inline void dopiszSume(char *linia, size_t rozmiar) {
  static const char HEX_CYFRY[] = "0123456789ABCDEF";
  size_t n = strlen(linia);
  if (n + 4 > rozmiar) return;
  unsigned char x = sumaLinii(linia, n);
  linia[n] = '*';
  linia[n + 1] = HEX_CYFRY[x >> 4];
  linia[n + 2] = HEX_CYFRY[x & 0x0F];
  linia[n + 3] = 0;
}

inline int cyfraHex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

inline bool maSume(const char *linia) {
  size_t n = strlen(linia);
  return n >= 3 && linia[n - 3] == '*';
}

// Jeśli linia kończy się "*HH": sprawdza sumę i obcina ją z linii.
// Linia bez sumy przechodzi tylko, gdy wymagajSumy == false (starsza stacja bez sum);
// '*' w innym miejscu zawsze oznacza śmieci. Zwraca false, gdy linii nie wolno użyć.
// Most ustawia wymagajSumy, gdy raz dostał linię z sumą: wtedy przekłamana sama '*'
// (np. "OK*78" -> "OKj78") nie przejdzie jako linia bez sumy.
inline bool sprawdzIObetnijSume(char *linia, bool wymagajSumy = false) {
  size_t n = strlen(linia);
  if (!maSume(linia)) return !wymagajSumy && strchr(linia, '*') == nullptr;
  int h = cyfraHex(linia[n - 2]), l = cyfraHex(linia[n - 1]);
  if (h < 0 || l < 0) return false;
  if (sumaLinii(linia, n - 3) != (unsigned char)((h << 4) | l)) return false;
  linia[n - 3] = 0;
  return true;
}

// Sprawdza budowę linii S/O: litera, 7 pól po przecinkach, pola liczbowe tylko z cyfr
// (z ewentualnym minusem na początku). W linii S ostatnie pole (powód) to krótki tekst.
inline bool liniaPoprawna(const char *linia) {
  if ((linia[0] != 'S' && linia[0] != 'O') || linia[1] != ',') return false;
  bool jestS = linia[0] == 'S';
  int pole = 0, dl = 0;
  bool cyfra = false;
  for (const char *p = linia + 2;; p++) {
    char c = *p;
    bool tekstowe = jestS && pole == 6;
    if (c == ',' || c == 0) {
      if (!tekstowe && !cyfra) return false;   // puste pole albo sam minus
      pole++;
      dl = 0;
      cyfra = false;
      if (c == 0) break;
      if (pole > 6) return false;              // za dużo pól
      continue;
    }
    if (++dl > 11) return false;
    if (tekstowe) {
      bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '_' || c == '-';
      if (!ok) return false;
    } else if (c >= '0' && c <= '9') {
      cyfra = true;
    } else if (!(c == '-' && dl == 1)) {
      return false;
    }
  }
  return pole == 7;
}
