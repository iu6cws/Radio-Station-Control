// Lettura di frequenza e trasmissione da rigctld (Hamlib): "f" -> Hz, "t" -> 0/1.
// Senza dipendenze dalla scheda, cosi' si prova anche sul computer.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum RigEsito { RIG_KO = 0, RIG_SENZA_PTT = 1, RIG_OK = 2 };

// Io deve avere: bool scrivi(const char*), int leggi() (-1 = niente), bool vivo(), uint32_t ora(), void pausa()
template <class Io> bool rigRiga(Io &io, char *b, int max, uint32_t attesa) {
  uint32_t t = io.ora();
  int n = 0;
  while (io.ora() - t < attesa) {
    int c = io.leggi();
    if (c < 0) { if (!io.vivo()) return false; io.pausa(); continue; }
    if (c == '\r') continue;
    if (c == '\n') { b[n] = 0; return true; }
    if (n >= max - 1) return false;
    b[n++] = (char)c;
  }
  return false;
}

template <class Io> RigEsito rigLeggi(Io &io, uint32_t &hz, bool &tx, uint32_t attesa = 1500) {
  char b[48];
  if (!io.scrivi("f\n") || !rigRiga(io, b, sizeof b, attesa)) return RIG_KO;
  char *fine = nullptr;
  double f = strtod(b, &fine);
  if (fine == b || *fine || f < 100000 || f > 4.0e9) return RIG_KO;   // "RPRT -x" o altro
  if (!io.scrivi("t\n") || !rigRiga(io, b, sizeof b, attesa)) return RIG_KO;
  hz = (uint32_t)(f + 0.5);
  if (b[0] >= '0' && b[0] <= '3' && !b[1]) { tx = b[0] != '0'; return RIG_OK; }
  if (!strncmp(b, "RPRT", 4)) { tx = false; return RIG_SENZA_PTT; }
  return RIG_KO;
}
