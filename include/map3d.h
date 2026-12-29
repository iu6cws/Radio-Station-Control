// map3d.h - grafica "3D" della mappa del rotore (globo ombreggiato, continenti in rilievo,
// cornice metallica, lancetta d'antenna a doppia faccia con ombra e fascio).  IU6CWS 2026
//
// Tutto si disegna direttamente nel buffer degli sprite a 16 bit (RGB565), con antialiasing
// fatto qui (copertura dei bordi), cosi' non dipende da funzioni particolari della libreria grafica.
// Lo stesso codice si compila anche sul computer (tools/map3d_preview.cpp) per vedere un'anteprima.
#pragma once
#include <stdint.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace m3d {

// ------------------------------------------------------------------ tela: buffer RGB565 con ritaglio
struct Canvas {
  uint16_t *p = nullptr;
  int w = 0, h = 0;
  bool sw = false;              // true = byte scambiati (come li tiene LovyanGFX negli sprite)
  int x0 = 0, y0 = 0, x1 = -1, y1 = -1;   // ritaglio (estremi compresi)
  void clipAll() { x0 = 0; y0 = 0; x1 = w - 1; y1 = h - 1; }
  void clip(int a, int b, int c, int d) {
    x0 = a < 0 ? 0 : a; y0 = b < 0 ? 0 : b;
    x1 = c > w - 1 ? w - 1 : c; y1 = d > h - 1 ? h - 1 : d;
  }
  inline uint16_t raw(int x, int y) const {
    uint16_t v = p[y * w + x];
    return sw ? (uint16_t)((v >> 8) | (v << 8)) : v;
  }
  inline void get(int x, int y, int &r, int &g, int &b) const {
    uint16_t v = raw(x, y);
    r = (v >> 11) & 31; g = (v >> 5) & 63; b = v & 31;
    r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
  }
  inline void put(int x, int y, int r, int g, int b) {
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    uint16_t v = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    p[y * w + x] = sw ? (uint16_t)((v >> 8) | (v << 8)) : v;
  }
  // a = 0..1 (opacita')
  inline void blend(int x, int y, float fr, float fg, float fb, float a) {
    if (a <= 0.002f) return;
    if (a >= 0.998f) { put(x, y, (int)fr, (int)fg, (int)fb); return; }
    int r, g, b; get(x, y, r, g, b);
    put(x, y, (int)(r + (fr - r) * a + 0.5f), (int)(g + (fg - g) * a + 0.5f), (int)(b + (fb - b) * a + 0.5f));
  }
};

inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float smooth(float e0, float e1, float x) {
  float t = clampf((x - e0) / (e1 - e0), 0, 1);
  return t * t * (3 - 2 * t);
}
static const float DEG = 0.017453292519943f;

// ------------------------------------------------------------------ continenti: raster lat/lon (0.25 gradi)
// Si riempiono i poligoni di Natural Earth (MAP_PTS / MAP_SEG, centesimi di grado) una volta sola.
static const int LW = 1440, LH = 720;           // 0.25 gradi per cella
static uint8_t *landLL = nullptr;               // 1 bit per cella (LW*LH/8 = 129600 byte)

inline bool landAt(float lat, float lon) {
  if (!landLL) return false;
  while (lon < -180) lon += 360;
  while (lon >= 180) lon -= 360;
  int i = (int)((lon + 180) * 4), j = (int)((90 - lat) * 4);
  if (i < 0) i = 0;
  if (i >= LW) i = LW - 1;
  if (j < 0) j = 0;
  if (j >= LH) j = LH - 1;
  int k = j * LW + i;
  return landLL[k >> 3] & (1 << (k & 7));
}

inline int cmpf(const void *a, const void *b) {
  float x = *(const float *)a, y = *(const float *)b;
  return x < y ? -1 : x > y ? 1 : 0;
}

// alloc: funzione che restituisce memoria (sul display: ps_malloc, in PSRAM)
inline bool buildLandRaster(const int16_t (*pts)[2], const uint16_t *seg, int nseg, void *(*alloc)(size_t)) {
  if (!landLL) landLL = (uint8_t *)alloc(LW * LH / 8);
  if (!landLL) return false;
  memset(landLL, 0, LW * LH / 8);
  static float xs[1024];
  for (int j = 0; j < LH; j++) {
    float lat = 90.0f - (j + 0.5f) * 0.25f;
    int n = 0;
    for (int s = 0; s < nseg; s++) {
      int a = seg[s], z = seg[s + 1];
      if (z - a < 3) continue;
      for (int i = a; i < z; i++) {
        int k = i + 1 < z ? i + 1 : a;          // ultimo lato: chiude l'anello
        float la1 = pts[i][0] / 100.0f, lo1 = pts[i][1] / 100.0f;
        float la2 = pts[k][0] / 100.0f, lo2 = pts[k][1] / 100.0f;
        if ((la1 > lat) != (la2 > lat) && n < 1024) xs[n++] = lo1 + (lat - la1) * (lo2 - lo1) / (la2 - la1);
      }
    }
    qsort(xs, n, sizeof(float), cmpf);
    for (int q = 0; q + 1 < n; q += 2) {
      int i0 = (int)ceilf((xs[q] + 180) * 4 - 0.5f), i1 = (int)floorf((xs[q + 1] + 180) * 4 - 0.5f);
      if (i0 < 0) i0 = 0;
      if (i1 > LW - 1) i1 = LW - 1;
      for (int i = i0; i <= i1; i++) { int k = j * LW + i; landLL[k >> 3] |= 1 << (k & 7); }
    }
  }
  return true;
}

// ------------------------------------------------------------------ maschera proiettata (1 byte per pixel)
// valore: 0 = fuori dal cerchio, 1 = mare, 2 = terra. Si rifa solo quando cambia il locatore.
static uint8_t *pmask = nullptr;
static int PW = 0, PH = 0;

inline bool buildProjMask(int w, int h, int cx, int cy, int R, double lat0, double lon0, void *(*alloc)(size_t)) {
  if (!pmask || PW != w || PH != h) { pmask = (uint8_t *)alloc((size_t)w * h); PW = w; PH = h; }
  if (!pmask) return false;
  float s0 = sinf(lat0 * DEG), c0 = cosf(lat0 * DEG);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      float r = sqrtf(dx * dx + dy * dy);
      uint8_t v = 0;
      if (r <= R + 0.5f) {
        float c = r / R * (float)M_PI;
        float sa = r > 0 ? dx / r : 0, ca = r > 0 ? -dy / r : 1;  // seno e coseno dell'azimut
        float sc = sinf(c), cc = cosf(c);
        float sl = clampf(s0 * cc + c0 * sc * ca, -1, 1);
        float lat = asinf(sl) / DEG;
        float lon = (float)lon0 + atan2f(sa * sc * c0, cc - s0 * sl) / DEG;
        v = landAt(lat, lon) ? 2 : 1;
      }
      pmask[y * w + x] = v;
    }
  }
  return true;
}
inline uint8_t mk(int x, int y) { return (x < 0 || y < 0 || x >= PW || y >= PH) ? 0 : pmask[y * PW + x]; }

// ------------------------------------------------------------------ globo
// sun: se non nullo, {cs, ns, es} = prodotto del sole con centro, nord ed est del QTH (zona notte)
static const int BEZ = 6;   // larghezza della cornice metallica, fuori dal cerchio R

inline void renderGlobe(Canvas &cv, int cx, int cy, int R, const float *sun, uint8_t bgR, uint8_t bgG, uint8_t bgB) {
  // luce dall'alto a sinistra, verso chi guarda
  float Lx = -0.42f, Ly = -0.56f, Lz = 0.71f;
  float ln = sqrtf(Lx * Lx + Ly * Ly + Lz * Lz); Lx /= ln; Ly /= ln; Lz /= ln;
  float Hx = Lx, Hy = Ly, Hz = Lz + 1; ln = sqrtf(Hx * Hx + Hy * Hy + Hz * Hz); Hx /= ln; Hy /= ln; Hz /= ln;
  // tabella seno/coseno della distanza angolare (zona notte), a passi di 1/4 di pixel
  static float tc[1024], ts[1024];
  int nT = R * 4 + 4; if (nT > 1024) nT = 1024;
  for (int i = 0; i < nT; i++) { float c = (i / 4.0f) / R * (float)M_PI; tc[i] = cosf(c); ts[i] = sinf(c); }
  const float rings[3] = {R * 5000 / 20015.0f, R * 10000 / 20015.0f, R * 15000 / 20015.0f};
  float RO = R + BEZ;   // raggio esterno della cornice
  for (int y = cv.y0; y <= cv.y1; y++) {
    for (int x = cv.x0; x <= cv.x1; x++) {
      float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      float r = sqrtf(dx * dx + dy * dy);
      float fr, fg, fb;
      // sfondo con l'ombra del globo (spostata in basso a destra)
      {
        float sx = dx - 4, sy = dy - 7, rs = sqrtf(sx * sx + sy * sy);
        float sh = 1 - 0.55f * (1 - smooth(RO - 4, RO + 12, rs));
        fr = bgR * sh; fg = bgG * sh; fb = bgB * sh;
      }
      if (r < RO + 1) {
        // cornice metallica: anello con smusso (in alto a sinistra chiaro sul lato interno, scuro su quello esterno)
        float nx = r > 0 ? dx / r : 0, ny = r > 0 ? dy / r : 0;
        float l = -(nx * -0.6f + ny * -0.8f);     // >0 se la normale guarda lontano dalla luce
        float t = clampf((r - R) / BEZ, 0, 1);
        float prof = 1 - 2 * t;                   // +1 bordo interno, -1 bordo esterno
        float m = 118 + 62 * l * prof + 34 * (1 - fabsf(2 * t - 1)) - 20 * ny;
        float br = m * 0.86f, bg = m * 0.93f, bb = m * 1.06f;
        float a = clampf(RO + 0.5f - r, 0, 1);    // bordo esterno sfumato
        fr += (br - fr) * a; fg += (bg - fg) * a; fb += (bb - fb) * a;
      }
      if (r < R + 0.5f) {
        float rn = r / R;
        float nx = dx / R, ny = dy / R, nz = sqrtf(clampf(1 - rn * rn, 0, 1));
        float dif = clampf(nx * Lx + ny * Ly + nz * Lz, 0, 1);
        float spec = clampf(nx * Hx + ny * Hy + nz * Hz, 0, 1);
        spec *= spec; spec *= spec; spec *= spec; spec *= spec; spec *= spec;   // ^32
        uint8_t v = mk(x, y);
        float gr, gg, gb;
        if (v == 2) {
          // terra in rilievo: luce sui bordi rivolti in alto a sinistra, ombra su quelli opposti
          float emb = 0;
          if (mk(x - 1, y - 1) == 1 || mk(x - 2, y - 2) == 1) emb += 0.38f;
          if (mk(x + 1, y + 1) == 1 || mk(x + 2, y + 2) == 1) emb -= 0.42f;
          float k = (0.38f + 0.78f * dif) * (1 + emb);
          gr = 70 * k; gg = 150 * k; gb = 92 * k;
          gr += 25 * spec; gg += 30 * spec; gb += 25 * spec;
        } else {
          // mare: dal blu profondo al blu chiaro, acqua bassa vicino alle coste, riflesso
          float k = powf(dif, 1.25f);
          gr = 4 + 16 * k; gg = 18 + 58 * k; gb = 44 + 104 * k;
          if (mk(x + 2, y) == 2 || mk(x - 2, y) == 2 || mk(x, y + 2) == 2 || mk(x, y - 2) == 2) { gr += 8; gg += 22; gb += 22; }
          gr += 70 * spec; gg += 95 * spec; gb += 120 * spec;
        }
        // cerchi delle distanze (5000, 10000, 15000 km), appena visibili
        for (int q = 0; q < 3; q++) {
          float e = fabsf(r - rings[q]);
          if (e < 1.2f) { float a = 0.22f * (1 - e / 1.2f); gr += (150 - gr) * a; gg += (200 - gg) * a; gb += (255 - gb) * a; }
        }
        // zona notte con passaggio morbido e una leggera "grey line" calda
        if (sun) {
          int ti = (int)(r * 4);
        if (ti >= nT) ti = nT - 1;
          float d = tc[ti] * sun[0];
          if (r > 0) d += ts[ti] * ((-dy / r) * sun[1] + (dx / r) * sun[2]);
          float nf = smooth(0.06f, -0.10f, d);
          float gl = 0.6f * (1 - clampf(fabsf(d + 0.02f) / 0.07f, 0, 1));
          gr = gr * (1 - 0.66f * nf) + 2 * nf + 26 * gl * gl;
          gg = gg * (1 - 0.62f * nf) + 6 * nf + 12 * gl * gl;
          gb = gb * (1 - 0.50f * nf) + 20 * nf;
        }
        // atmosfera sul bordo
        if (rn > 0.86f) { float a = (rn - 0.86f) / 0.14f; a *= a; gr += 16 * a; gg += 70 * a; gb += 135 * a; }
        float a = clampf(R + 0.5f - r, 0, 1);
        fr += (gr - fr) * a; fg += (gg - fg) * a; fb += (gb - fb) * a;
      }
      cv.put(x, y, (int)fr, (int)fg, (int)fb);
    }
  }
}

// ------------------------------------------------------------------ primitive con antialiasing
// poligono convesso (n <= 8), opacita' a
inline void fillConvex(Canvas &cv, const float *px, const float *py, int n, float r, float g, float b, float a) {
  float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f, area = 0;
  for (int i = 0; i < n; i++) {
    int k = (i + 1) % n;
    area += px[i] * py[k] - px[k] * py[i];
    if (px[i] < minx) minx = px[i];
    if (px[i] > maxx) maxx = px[i];
    if (py[i] < miny) miny = py[i];
    if (py[i] > maxy) maxy = py[i];
  }
  if (fabsf(area) < 1e-3f) return;
  float sg = area > 0 ? 1.0f : -1.0f;
  float ex[8], ey[8], ec[8];   // distanza con segno dal lato i: ex*x + ey*y + ec (>0 dentro)
  for (int i = 0; i < n; i++) {
    int k = (i + 1) % n;
    float vx = px[k] - px[i], vy = py[k] - py[i], l = sqrtf(vx * vx + vy * vy);
    if (l < 1e-4f) { ex[i] = 0; ey[i] = 0; ec[i] = 1e6f; continue; }
    ex[i] = -vy / l * sg; ey[i] = vx / l * sg; ec[i] = -(ex[i] * px[i] + ey[i] * py[i]);
  }
  int X0 = (int)floorf(minx) - 1, X1 = (int)ceilf(maxx) + 1, Y0 = (int)floorf(miny) - 1, Y1 = (int)ceilf(maxy) + 1;
  if (X0 < cv.x0) X0 = cv.x0;
  if (X1 > cv.x1) X1 = cv.x1;
  if (Y0 < cv.y0) Y0 = cv.y0;
  if (Y1 > cv.y1) Y1 = cv.y1;
  for (int y = Y0; y <= Y1; y++) {
    float fy = y + 0.5f;
    for (int x = X0; x <= X1; x++) {
      float fx = x + 0.5f, dm = 1e9f;
      for (int i = 0; i < n; i++) { float d = ex[i] * fx + ey[i] * fy + ec[i]; if (d < dm) dm = d; }
      float cov = clampf(dm + 0.5f, 0, 1);
      if (cov > 0) cv.blend(x, y, r, g, b, a * cov);
    }
  }
}

inline void tri(Canvas &cv, float ax, float ay, float bx, float by, float cx, float cy, float r, float g, float b, float a) {
  float px[3] = {ax, bx, cx}, py[3] = {ay, by, cy};
  fillConvex(cv, px, py, 3, r, g, b, a);
}

// segmento spesso (w = spessore)
inline void line(Canvas &cv, float ax, float ay, float bx, float by, float w, float r, float g, float b, float a) {
  float vx = bx - ax, vy = by - ay, l = sqrtf(vx * vx + vy * vy);
  if (l < 1e-3f) return;
  float nx = -vy / l * w / 2, ny = vx / l * w / 2;
  float px[4] = {ax + nx, bx + nx, bx - nx, ax - nx}, py[4] = {ay + ny, by + ny, by - ny, ay - ny};
  fillConvex(cv, px, py, 4, r, g, b, a);
}

inline void disc(Canvas &cv, float cx, float cy, float rad, float r, float g, float b, float a) {
  int X0 = (int)floorf(cx - rad - 1), X1 = (int)ceilf(cx + rad + 1), Y0 = (int)floorf(cy - rad - 1), Y1 = (int)ceilf(cy + rad + 1);
  if (X0 < cv.x0) X0 = cv.x0;
  if (X1 > cv.x1) X1 = cv.x1;
  if (Y0 < cv.y0) Y0 = cv.y0;
  if (Y1 > cv.y1) Y1 = cv.y1;
  for (int y = Y0; y <= Y1; y++)
    for (int x = X0; x <= X1; x++) {
      float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      float cov = clampf(rad + 0.5f - sqrtf(dx * dx + dy * dy), 0, 1);
      if (cov > 0) cv.blend(x, y, r, g, b, a * cov);
    }
}

inline void ring(Canvas &cv, float cx, float cy, float rad, float w, float r, float g, float b, float a) {
  int X0 = (int)floorf(cx - rad - w - 1), X1 = (int)ceilf(cx + rad + w + 1), Y0 = (int)floorf(cy - rad - w - 1), Y1 = (int)ceilf(cy + rad + w + 1);
  if (X0 < cv.x0) X0 = cv.x0;
  if (X1 > cv.x1) X1 = cv.x1;
  if (Y0 < cv.y0) Y0 = cv.y0;
  if (Y1 > cv.y1) Y1 = cv.y1;
  for (int y = Y0; y <= Y1; y++)
    for (int x = X0; x <= X1; x++) {
      float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      float cov = clampf(w / 2 + 0.5f - fabsf(sqrtf(dx * dx + dy * dy) - rad), 0, 1);
      if (cov > 0) cv.blend(x, y, r, g, b, a * cov);
    }
}

// ------------------------------------------------------------------ lancetta d'antenna
static const float FAN = 15.0f;     // mezza apertura del fascio disegnato (gradi)
static const float NEEDLE_W = 8.0f; // mezza larghezza della lancetta alla base
static const float TAIL = 36.0f;    // lunghezza della coda
static const float SHX = 5, SHY = 7;// spostamento dell'ombra

inline void pol(int cx, int cy, float az, float r, float &x, float &y) {
  x = cx + r * sinf(az * DEG); y = cy - r * cosf(az * DEG);
}

// fascio d'antenna: settore traslucido che sfuma verso il bordo
inline void beamFan(Canvas &cv, int cx, int cy, int R, float az) {
  float ux = sinf(az * DEG), uy = -cosf(az * DEG), cf = cosf(FAN * DEG), cf2 = cosf((FAN + 3) * DEG);
  float xs[4], ys[4];
  xs[0] = cx; ys[0] = cy;
  pol(cx, cy, az - FAN - 3, R, xs[1], ys[1]);
  pol(cx, cy, az + FAN + 3, R, xs[2], ys[2]);
  pol(cx, cy, az, R, xs[3], ys[3]);
  float minx = cx, maxx = cx, miny = cy, maxy = cy;
  for (int i = 1; i < 4; i++) {
    if (xs[i] < minx) minx = xs[i];
    if (xs[i] > maxx) maxx = xs[i];
    if (ys[i] < miny) miny = ys[i];
    if (ys[i] > maxy) maxy = ys[i];
  }
  int X0 = (int)minx - 1, X1 = (int)maxx + 1, Y0 = (int)miny - 1, Y1 = (int)maxy + 1;
  if (X0 < cv.x0) X0 = cv.x0;
  if (X1 > cv.x1) X1 = cv.x1;
  if (Y0 < cv.y0) Y0 = cv.y0;
  if (Y1 > cv.y1) Y1 = cv.y1;
  for (int y = Y0; y <= Y1; y++)
    for (int x = X0; x <= X1; x++) {
      float dx = x + 0.5f - cx, dy = y + 0.5f - cy, r = sqrtf(dx * dx + dy * dy);
      if (r < 14 || r > R - 1) continue;
      float ca = (dx * ux + dy * uy) / r;
      if (ca < cf2) continue;
      float side = smooth(cf2, cf, ca);               // bordi laterali morbidi
      float rn = r / R;
      float a = 0.30f * (1 - 0.65f * rn) * side * smooth(14, 40, r) * clampf(R - 1 - r, 0, 1);
      // filo luminoso al centro del fascio
      float off = fabsf(dx * uy - dy * ux);
      a += 0.10f * clampf(1 - off / 1.5f, 0, 1) * (1 - rn) * smooth(14, 40, r);
      cv.blend(x, y, 70, 210, 255, a);
    }
}

// lancetta con ombra, due facce (una in luce e una in ombra), coda metallica, mozzo e indice sulla cornice
inline void needle(Canvas &cv, int cx, int cy, int R, float az, bool fan = true) {
  if (fan) beamFan(cv, cx, cy, R, az);
  float ux = sinf(az * DEG), uy = -cosf(az * DEG);   // direzione
  float vx = -uy, vy = ux;                           // perpendicolare (lato destro guardando la punta)
  float L = R - 10;
  float tx = cx + ux * L, ty = cy + uy * L;          // punta
  float qx = cx - ux * TAIL, qy = cy - uy * TAIL;    // coda
  float w = NEEDLE_W;
  float rx = cx + vx * w, ry = cy + vy * w, lx = cx - vx * w, ly = cy - vy * w;
  // ombra
  {
    float px[4] = {tx + SHX, rx + SHX, qx + SHX, lx + SHX}, py[4] = {ty + SHY, ry + SHY, qy + SHY, ly + SHY};
    fillConvex(cv, px, py, 4, 0, 0, 0, 0.42f);
    disc(cv, cx + SHX, cy + SHY, 13, 0, 0, 0, 0.40f);
  }
  // luce sulle due facce: dipende da dove guarda la faccia rispetto alla luce (in alto a sinistra)
  float lr = clampf(0.5f + 0.5f * (vx * -0.6f + vy * -0.8f), 0, 1);   // faccia destra
  float ll = 1 - lr;                                                   // faccia sinistra
  float kr = 0.45f + 0.55f * lr, kl = 0.45f + 0.55f * ll;
  // punta: azzurro (facce chiara/scura)
  tri(cv, cx, cy, tx, ty, rx, ry, 70 + 110 * kr, 150 + 95 * kr, 200 + 55 * kr, 1);
  tri(cv, cx, cy, tx, ty, lx, ly, 70 + 110 * kl, 150 + 95 * kl, 200 + 55 * kl, 1);
  // coda: metallo scuro
  tri(cv, cx, cy, qx, qy, rx, ry, 70 + 90 * kr, 76 + 92 * kr, 88 + 96 * kr, 1);
  tri(cv, cx, cy, qx, qy, lx, ly, 70 + 90 * kl, 76 + 92 * kl, 88 + 96 * kl, 1);
  // spigolo centrale chiaro e contorno sottile
  line(cv, cx, cy, tx, ty, 1.0f, 235, 250, 255, 0.75f);
  line(cv, tx, ty, rx, ry, 0.8f, 10, 40, 70, 0.55f);
  line(cv, tx, ty, lx, ly, 0.8f, 10, 40, 70, 0.55f);
  // punta luminosa
  disc(cv, tx, ty, 6, 120, 230, 255, 0.25f);
  disc(cv, tx, ty, 2.4f, 230, 250, 255, 1);
  // indice sulla cornice (triangolo che punta verso il centro)
  {
    float ax, ay, bx, by, ex, ey;
    pol(cx, cy, az, R - 3, ax, ay);
    pol(cx, cy, az - 2.6f, R + BEZ + 0.5f, bx, by);
    pol(cx, cy, az + 2.6f, R + BEZ + 0.5f, ex, ey);
    tri(cv, ax + 1.5f, ay + 2, bx + 1.5f, by + 2, ex + 1.5f, ey + 2, 0, 0, 0, 0.45f);
    tri(cv, ax, ay, bx, by, ex, ey, 80, 215, 255, 1);
    line(cv, ax, ay, (bx + ex) / 2, (by + ey) / 2, 1.0f, 220, 250, 255, 0.8f);
  }
  // mozzo metallico a cupola con riflesso
  {
    float hr = 12.5f;
    int X0 = (int)(cx - hr - 1), X1 = (int)(cx + hr + 1), Y0 = (int)(cy - hr - 1), Y1 = (int)(cy + hr + 1);
    if (X0 < cv.x0) X0 = cv.x0;
    if (X1 > cv.x1) X1 = cv.x1;
    if (Y0 < cv.y0) Y0 = cv.y0;
    if (Y1 > cv.y1) Y1 = cv.y1;
    for (int y = Y0; y <= Y1; y++)
      for (int x = X0; x <= X1; x++) {
        float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = sqrtf(dx * dx + dy * dy);
        float cov = clampf(hr + 0.5f - d, 0, 1);
        if (cov <= 0) continue;
        float nx = dx / hr, ny = dy / hr, nz = sqrtf(clampf(1 - nx * nx - ny * ny, 0, 1));
        float dif = clampf(nx * -0.42f + ny * -0.56f + nz * 0.71f, 0, 1);
        float hx = -0.42f, hy = -0.56f, hz = 1.71f, hl = sqrtf(hx * hx + hy * hy + hz * hz);
        float sp = clampf((nx * hx + ny * hy + nz * hz) / hl, 0, 1);
        sp *= sp; sp *= sp; sp *= sp; sp *= sp; sp *= sp;
        float m = 50 + 150 * dif + 120 * sp;
        float edge = clampf((d - (hr - 2)) / 2, 0, 1);   // bordino scuro
        m *= 1 - 0.45f * edge;
        cv.blend(x, y, m * 0.92f, m * 0.96f, m * 1.04f, cov);
      }
    // gioiello rosso: la mia posizione
    disc(cv, cx, cy, 3.6f, 150, 20, 25, 1);
    disc(cv, cx - 0.9f, cy - 1.1f, 1.6f, 255, 120, 120, 0.9f);
  }
}

// rettangolo da ridisegnare per la lancetta (estremi compresi)
inline void needleBox(int cx, int cy, int R, float az, int &x0, int &y0, int &x1, int &y1) {
  float xs[10], ys[10]; int n = 0;
  pol(cx, cy, az - FAN - 4, R + BEZ + 1, xs[n], ys[n]); n++;
  pol(cx, cy, az + FAN + 4, R + BEZ + 1, xs[n], ys[n]); n++;
  pol(cx, cy, az, R + BEZ + 1, xs[n], ys[n]); n++;
  pol(cx, cy, az + 180, TAIL + 2, xs[n], ys[n]); n++;
  float mnx = cx - 14, mxx = cx + 14 + SHX, mny = cy - 14, mxy = cy + 14 + SHY;
  for (int i = 0; i < n; i++) {
    if (xs[i] < mnx) mnx = xs[i];
    if (xs[i] + SHX + 2 > mxx) mxx = xs[i] + SHX + 2;
    if (ys[i] < mny) mny = ys[i];
    if (ys[i] + SHY + 2 > mxy) mxy = ys[i] + SHY + 2;
  }
  x0 = (int)floorf(mnx) - 2; y0 = (int)floorf(mny) - 2; x1 = (int)ceilf(mxx) + 2; y1 = (int)ceilf(mxy) + 2;
}

// bersaglio: linea tratteggiata ambra, mirino sul punto e indice sulla cornice
inline void target(Canvas &cv, int cx, int cy, int R, float az, bool havePt, float px, float py) {
  float ux = sinf(az * DEG), uy = -cosf(az * DEG);
  for (float s = 16; s < R - 4; s += 13) {
    float e = s + 7 > R - 4 ? R - 4 : s + 7;
    line(cv, cx + ux * s + 1, cy + uy * s + 1.5f, cx + ux * e + 1, cy + uy * e + 1.5f, 2.2f, 0, 0, 0, 0.35f);
    line(cv, cx + ux * s, cy + uy * s, cx + ux * e, cy + uy * e, 2.0f, 255, 140, 10, 0.95f);
  }
  if (havePt) {
    ring(cv, px + 1, py + 1.5f, 7, 2.0f, 0, 0, 0, 0.35f);
    ring(cv, px, py, 7, 1.8f, 255, 140, 10, 1);
    disc(cv, px, py, 1.8f, 255, 200, 120, 1);
    line(cv, px - 11, py, px - 4, py, 1.4f, 255, 140, 10, 1);
    line(cv, px + 4, py, px + 11, py, 1.4f, 255, 140, 10, 1);
    line(cv, px, py - 11, px, py - 4, 1.4f, 255, 140, 10, 1);
    line(cv, px, py + 4, px, py + 11, 1.4f, 255, 140, 10, 1);
  }
  float ax, ay, bx, by, ex, ey;
  pol(cx, cy, az, R - 2, ax, ay);
  pol(cx, cy, az - 2.2f, R + BEZ + 0.5f, bx, by);
  pol(cx, cy, az + 2.2f, R + BEZ + 0.5f, ex, ey);
  tri(cv, ax, ay, bx, by, ex, ey, 255, 140, 10, 1);
}

inline void targetBox(int cx, int cy, int R, float az, bool havePt, float px, float py, int &x0, int &y0, int &x1, int &y1) {
  float ax, ay; pol(cx, cy, az, R + BEZ + 2, ax, ay);
  float mnx = fminf(cx, ax), mxx = fmaxf(cx, ax), mny = fminf(cy, ay), mxy = fmaxf(cy, ay);
  if (havePt) { mnx = fminf(mnx, px - 13); mxx = fmaxf(mxx, px + 13); mny = fminf(mny, py - 13); mxy = fmaxf(mxy, py + 13); }
  x0 = (int)mnx - 6; y0 = (int)mny - 6; x1 = (int)mxx + 6; y1 = (int)mxy + 6;
}

// ------------------------------------------------------------------ proiezione e decorazioni del quadrante
// proiezione azimutale equidistante centrata su lat0/lon0 (gradi)
inline void project(double lat, double lon, double lat0, double lon0, int cx, int cy, int R, float &x, float &y) {
  double p1 = lat0 * DEG, p2 = lat * DEG, dl = (lon - lon0) * DEG;
  double cc = sin(p1) * sin(p2) + cos(p1) * cos(p2) * cos(dl);
  if (cc > 1) cc = 1;
  if (cc < -1) cc = -1;
  double c = acos(cc), az = atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl));
  double r = R * c / M_PI;
  x = (float)(cx + r * sin(az)); y = (float)(cy - r * cos(az));
}

// coste: linea sottile chiara sopra il bordo dei continenti
inline void coast(Canvas &cv, const int16_t (*pts)[2], const uint16_t *seg, int nseg, double lat0, double lon0, int cx, int cy, int R) {
  for (int s = 0; s < nseg; s++) {
    float px = 0, py = 0; bool have = false;
    for (int i = seg[s]; i < seg[s + 1]; i++) {
      float x, y;
      project(pts[i][0] / 100.0, pts[i][1] / 100.0, lat0, lon0, cx, cy, R, x, y);
      if (have && fabsf(x - px) + fabsf(y - py) < 70) line(cv, px, py, x, y, 0.9f, 150, 235, 165, 0.55f);
      px = x; py = y; have = true;
    }
  }
}

// raggi ogni 30 gradi e tacche sul bordo (i numeri si scrivono con i caratteri della libreria grafica)
inline void dial(Canvas &cv, int cx, int cy, int R) {
  for (int a = 0; a < 360; a += 30) {
    float x0, y0, x1, y1;
    pol(cx, cy, a, 16, x0, y0);
    pol(cx, cy, a, R - 30, x1, y1);
    line(cv, x0, y0, x1, y1, 1.0f, 150, 200, 255, a % 90 ? 0.13f : 0.22f);
  }
  for (int a = 0; a < 360; a += 5) {
    float x0, y0, x1, y1;
    float l = a % 30 == 0 ? 11 : a % 10 == 0 ? 7 : 4;
    pol(cx, cy, a, R - 1, x0, y0);
    pol(cx, cy, a, R - 1 - l, x1, y1);
    line(cv, x0 + 0.7f, y0 + 1, x1 + 0.7f, y1 + 1, a % 30 ? 1.2f : 2.0f, 0, 0, 0, 0.45f);
    line(cv, x0, y0, x1, y1, a % 30 ? 1.2f : 2.0f, 225, 235, 250, a % 10 ? 0.55f : 0.9f);
  }
}

// arco rosso sul bordo della mappa, da N (0) a E (90): rotore in OVERLAP (oltre 360 gradi)
static const int OV_W = 9;         // spessore in pixel
inline void overlapArc(Canvas &cv, int cx, int cy, int R) {
  float re = R + 0.5f, ri = R + 0.5f - OV_W;
  int xa = cx, xb = cx + R + 1, ya = cy - R - 1, yb = cy;
  if (xa < cv.x0) xa = cv.x0;
  if (xb > cv.x1) xb = cv.x1;
  if (ya < cv.y0) ya = cv.y0;
  if (yb > cv.y1) yb = cv.y1;
  for (int y = ya; y <= yb; y++) for (int x = xa; x <= xb; x++) {
    int q = (x - cx) * (x - cx) + (y - cy) * (y - cy);
    if (q < (ri - 1) * (ri - 1) || q > (re + 1) * (re + 1)) continue;
    float d = sqrtf((float)q);
    float a = clampf(d - ri + 0.5f, 0, 1) * clampf(re - d + 0.5f, 0, 1);
    if (a > 0) cv.blend(x, y, 255, 40, 40, a);
  }
}

// punto con alone (paesi e spot del cluster)
inline void dot(Canvas &cv, float x, float y, float rad, float r, float g, float b) {
  disc(cv, x + 0.8f, y + 1.2f, rad + 0.6f, 0, 0, 0, 0.55f);
  disc(cv, x, y, rad + 2.5f, r, g, b, 0.18f);
  disc(cv, x, y, rad, r, g, b, 1);
  disc(cv, x - rad * 0.3f, y - rad * 0.35f, rad * 0.45f, 255, 255, 255, 0.55f);
}

}  // namespace m3d
