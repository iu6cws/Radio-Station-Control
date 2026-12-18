// ui3d.h - pulsanti con forma 3D, campi incassati e disegni delle antenne.  IU6CWS 2026
// I pulsanti usano solo fillRect / fillRoundRect / drawRoundRect / drawFastHLine, quindi vanno
// bene sia sullo schermo sia sugli sprite (e sul computer, per l'anteprima).
// I disegni delle antenne usano la tela di map3d.h (linee con antialiasing).
#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <ctype.h>
#include "map3d.h"

namespace ui3d {

// ------------------------------------------------------------------ colori RGB565
inline void unpack(uint16_t c, int &r, int &g, int &b) {
  r = (c >> 11) & 31; g = (c >> 5) & 63; b = c & 31;
  r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
}
inline uint16_t pack(int r, int g, int b) {
  r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
// k < 1 scurisce, k > 1 schiarisce (verso il bianco)
inline uint16_t shade(uint16_t c, float k) {
  int r, g, b; unpack(c, r, g, b);
  if (k <= 1) return pack((int)(r * k), (int)(g * k), (int)(b * k));
  float t = (k - 1) * 0.55f;
  return pack((int)(r + (255 - r) * t), (int)(g + (255 - g) * t), (int)(b + (255 - b) * t));
}
inline uint16_t mix(uint16_t a, uint16_t b, float t) {
  int r1, g1, b1, r2, g2, b2; unpack(a, r1, g1, b1); unpack(b, r2, g2, b2);
  return pack((int)(r1 + (r2 - r1) * t), (int)(g1 + (g2 - g1) * t), (int)(b1 + (b2 - b1) * t));
}

// rientro del bordo arrotondato alla riga j (0..h-1)
inline int inset(int j, int h, int r) {
  int d = -1;
  if (j < r) d = r - 1 - j;
  else if (j >= h - r) d = j - (h - r);
  if (d < 0) return 0;
  float dy = d + 0.5f, q = r * r - dy * dy;
  return (int)(r - (q > 0 ? sqrtf(q) : 0) + 0.5f);
}

// ------------------------------------------------------------------ pulsante 3D
// Occupa esattamente il rettangolo x, y, w, h: corpo in rilievo (luce dall'alto, riflesso lucido
// nella meta' superiore, bordo inferiore scuro) e ombra sotto. Premuto: il corpo scende di 2 punti,
// senza ombra e con la luce invertita. bg = colore dello sfondo attorno.
// Il testo va scritto al centro di btnCY().
inline int btnCY(int y, int h, bool pressed) { return pressed ? y + 1 + (h - 3) / 2 : y + (h - 3) / 2; }

template <class G>
void button(G &d, int x, int y, int w, int h, int r, uint16_t col, uint16_t bg, bool pressed = false) {
  if (w < 6 || h < 8) { d.fillRect(x, y, w, h, col); return; }
  if (r * 2 > h - 3) r = (h - 3) / 2;
  d.fillRect(x, y, w, h, bg);
  int bh = h - 3, by = pressed ? y + 2 : y;
  if (!pressed) {
    d.fillRoundRect(x + 1, y + 3, w - 1, bh, r, mix(bg, 0, 0.65f));     // ombra
    d.fillRoundRect(x + 2, y + 2, w - 3, bh, r, mix(bg, 0, 0.35f));
  }
  for (int j = 0; j < bh; j++) {
    float t = bh > 1 ? (float)j / (bh - 1) : 0;
    float k = pressed ? 0.80f + 0.30f * t : 1.30f - 0.52f * t;          // chiaro in alto, scuro in basso
    if (!pressed && t < 0.46f) k += 0.10f;                               // riflesso lucido
    int in = inset(j, bh, r);
    d.drawFastHLine(x + in, by + j, w - 2 * in, shade(col, k));
  }
  if (!pressed) {   // filo di luce in alto
    int in = inset(1, bh, r) + (r > 3 ? 2 : 1);
    d.drawFastHLine(x + in, by + 1, w - 2 * in, shade(col, 1.75f));
  }
  d.drawRoundRect(x, by, w, bh, r, shade(col, 0.45f));
}

// campo incassato (valori nelle impostazioni, riquadri di testo): ombra interna in alto, luce in basso
template <class G>
void well(G &d, int x, int y, int w, int h, int r, uint16_t col, uint16_t bg) {
  d.fillRect(x, y, w, h, bg);
  d.fillRoundRect(x, y, w, h, r, shade(col, 0.55f));
  d.fillRoundRect(x + 1, y + 2, w - 2, h - 3, r, col);
  d.drawFastHLine(x + r, y + h - 1, w - 2 * r, shade(col, 1.45f));
  d.drawRoundRect(x, y, w, h, r, shade(col, 0.70f));
}

// ------------------------------------------------------------------ disegni delle antenne
enum Ant { A_GENERIC, A_YAGI, A_VERTICAL, A_DIPOLE, A_INVV, A_WINDOM, A_QUAD, A_ENDFED, A_LOGP };

inline bool has(const char *s, const char *k) {
  // cerca k in s senza distinguere maiuscole e minuscole
  size_t n = strlen(k);
  for (const char *p = s; *p; p++) {
    size_t i = 0;
    while (i < n && p[i] && toupper((unsigned char)p[i]) == k[i]) i++;
    if (i == n) return true;
  }
  return false;
}

// tipo di antenna dal nome scritto sulla tessera
inline Ant antType(const char *nm) {
  if (has(nm, "WINDOM") || has(nm, "OCF") || has(nm, "FD4") || has(nm, "FD3") || has(nm, "CAROLINA")) return A_WINDOM;
  if (has(nm, "INV")) return A_INVV;
  if (has(nm, "LOG") || has(nm, "LPDA")) return A_LOGP;
  if (has(nm, "QUAD") || has(nm, "LOOP") || has(nm, "DELTA") || has(nm, "HEX")) return A_QUAD;
  if (has(nm, "YAGI") || has(nm, "LZA") || has(nm, "BEAM") || has(nm, "MOXON") || has(nm, "EL ") || has(nm, "ELE")) return A_YAGI;
  if (has(nm, "VERT") || has(nm, "GP") || has(nm, "GROUND") || has(nm, "R7") || has(nm, "R8") || has(nm, "HF6") || has(nm, "GAP") || has(nm, "WHIP")) return A_VERTICAL;
  if (has(nm, "END") || has(nm, "EFHW") || has(nm, "LONG") || has(nm, "WIRE") || has(nm, "RANDOM") || has(nm, "LW")) return A_ENDFED;
  if (has(nm, "DIP") || has(nm, "G5RV") || has(nm, "ZS6BKW") || has(nm, "TRAP") || has(nm, "FAN")) return A_DIPOLE;
  return A_GENERIC;
}

// disegna l'antenna t nel riquadro bx, by, bw, bh (colore r, g, b, opacita' a)
inline void antIcon(m3d::Canvas &cv, Ant t, float bx, float by, float bw, float bh, float r, float g, float b, float a) {
  using m3d::line; using m3d::disc;
  const float W = 2.2f, cx = bx + bw / 2, yb = by + bh;   // yb = suolo
  auto L = [&](float x0, float y0, float x1, float y1, float w) { line(cv, x0, y0, x1, y1, w, r, g, b, a); };
  auto D = [&](float x, float y, float rr) { disc(cv, x, y, rr, r, g, b, a); };
  switch (t) {
    case A_YAGI: {   // vista dall'alto: boom con 6 elementi, palo sotto
      float yb0 = by + bh * 0.40f, x0 = bx + 6, x1 = bx + bw - 6;
      L(cx, yb0, cx, yb, W);
      L(x0, yb0, x1, yb0, W + 0.6f);
      const float hl[6] = {0.40f, 0.36f, 0.33f, 0.31f, 0.29f, 0.27f};
      for (int i = 0; i < 6; i++) {
        float x = x0 + 3 + (x1 - x0 - 6) * i / 5.0f, h = bh * hl[i];
        L(x, yb0 - h, x, yb0 + h, W);
      }
      break;
    }
    case A_LOGP: {   // log-periodica: elementi che si accorciano in modo regolare
      float yb0 = by + bh * 0.40f, x0 = bx + 6, x1 = bx + bw - 6;
      L(cx, yb0, cx, yb, W);
      L(x0, yb0, x1, yb0, W + 0.6f);
      for (int i = 0; i < 8; i++) {
        float x = x0 + 2 + (x1 - x0 - 4) * i / 7.0f, h = bh * (0.42f - 0.035f * i);
        L(x, yb0 - h, x, yb0 + h, W - 0.6f);
      }
      L(x0 + 2, yb0 - bh * 0.42f, x1 - 2, yb0 - bh * (0.42f - 0.245f), 1.0f);
      L(x0 + 2, yb0 + bh * 0.42f, x1 - 2, yb0 + bh * (0.42f - 0.245f), 1.0f);
      break;
    }
    case A_VERTICAL: {   // stilo verticale con bobina e radiali
      float yf = yb - bh * 0.18f;
      L(cx, yf, cx, by + 2, W + 0.4f);
      for (int k = 0; k < 4; k++) L(cx - 4, by + bh * 0.42f + k * 3.2f, cx + 4, by + bh * 0.42f + k * 3.2f + 1.6f, 1.6f);   // bobina
      L(cx, yf, bx + 8, yb - 1, W - 0.4f);
      L(cx, yf, bx + bw - 8, yb - 1, W - 0.4f);
      L(cx, yf, cx - bw * 0.20f, yb + 1, W - 0.8f);
      L(cx, yf, cx + bw * 0.20f, yb + 1, W - 0.8f);
      D(cx, by + 2, 2.6f);
      break;
    }
    case A_DIPOLE: {   // dipolo orizzontale tra due pali, isolatore centrale e cavo
      float yw = by + bh * 0.22f, x0 = bx + 4, x1 = bx + bw - 4;
      L(x0, yw, x0, yb, 1.4f); L(x1, yw, x1, yb, 1.4f);
      L(x0 + 4, yw, cx - 4, yw + 3, W); L(cx + 4, yw + 3, x1 - 4, yw, W);
      line(cv, cx - 4, yw, cx + 4, yw + 6, 6, r, g, b, a);
      D(x0 + 3, yw, 2.2f); D(x1 - 3, yw, 2.2f);
      L(cx, yw + 6, cx + 2, yb, 1.6f);
      break;
    }
    case A_INVV: {   // V invertita sul palo
      float ya = by + 3;
      L(cx, ya, cx, yb, W);
      L(cx, ya, bx + 6, yb - bh * 0.30f, W);
      L(cx, ya, bx + bw - 6, yb - bh * 0.30f, W);
      D(bx + 6, yb - bh * 0.30f, 2.2f); D(bx + bw - 6, yb - bh * 0.30f, 2.2f);
      line(cv, cx - 3, ya + 2, cx + 3, ya + 8, 6, r, g, b, a);
      break;
    }
    case A_WINDOM: {   // filo orizzontale alimentato fuori centro (balun a 1/3)
      float yw = by + bh * 0.22f, x0 = bx + 4, x1 = bx + bw - 4, xf = x0 + (x1 - x0) * 0.34f;
      L(x0, yw, x0, yb, 1.4f); L(x1, yw, x1, yb, 1.4f);
      L(x0 + 4, yw, xf - 4, yw + 2, W); L(xf + 4, yw + 2, x1 - 4, yw, W);
      line(cv, xf - 5, yw + 2, xf + 5, yw + 2, 9, r, g, b, a);             // balun
      L(xf, yw + 6, xf + 3, yb, 1.6f);
      D(x0 + 3, yw, 2.2f); D(x1 - 3, yw, 2.2f);
      break;
    }
    case A_QUAD: {   // due quadri su un boom (vista di 3/4)
      float s = bh * 0.62f, y0 = by + 2;
      L(cx, y0 + s / 2, cx, yb, W);
      float q[2][2] = {{cx - s * 0.62f, y0}, {cx - s * 0.32f + 8, y0 + 4}};
      for (int i = 0; i < 2; i++) {
        float x = q[i][0], y = q[i][1], ss = s - i * 8;
        L(x, y, x + ss, y, W); L(x + ss, y, x + ss, y + ss, W); L(x + ss, y + ss, x, y + ss, W); L(x, y + ss, x, y, W);
      }
      L(cx - s * 0.62f + s / 2, y0 + s / 2, cx - s * 0.32f + 8 + (s - 8) / 2, y0 + 4 + (s - 8) / 2, W);
      break;
    }
    case A_ENDFED: {   // filo inclinato da un palo, unun alla base
      float xt = bx + bw - 8, yt = by + 3;
      L(xt, yt, xt, yb, 1.6f);
      L(bx + 14, yb - 10, xt - 3, yt + 2, W);
      line(cv, bx + 8, yb - 14, bx + 18, yb - 6, 8, r, g, b, a);
      D(xt - 3, yt + 2, 2.2f);
      break;
    }
    default: {   // palo con onde radio
      L(cx, by + bh * 0.35f, cx, yb, W);
      D(cx, by + bh * 0.33f, 3);
      for (int k = 1; k <= 3; k++) {
        float rr = k * bh * 0.14f;
        for (int s = -1; s <= 1; s += 2) {
          float pa = -0.75f, px0 = 0, py0 = 0;
          for (int i = 0; i <= 8; i++) {
            float an = -0.75f + 1.5f * i / 8;
            float x = cx + s * rr * cosf(an), y = by + bh * 0.33f + rr * sinf(an);
            if (i) L(px0, py0, x, y, 1.8f);
            px0 = x; py0 = y; (void)pa;
          }
        }
      }
      break;
    }
  }
}

}  // namespace ui3d
