// Anteprima su computer della grafica della mappa (stesso codice del display).
// g++ -O2 -Iinclude tools/map3d_preview.cpp -o preview && ./preview out.ppm az tgt
#include <stdio.h>
#include <stdlib.h>
#include "map_data.h"
#include "dxcc_data.h"
#include "map3d.h"
static void *al(size_t n) { return malloc(n); }
int main(int argc, char **argv) {
  const int W = 480, H = 480, CX = 240, CY = 240, R = 232;
  double lat0 = 42.0 + 8.5/24, lon0 = 14.0 + 8.5/12;   // JN72ib circa
  float az = argc > 2 ? atof(argv[2]) : 200, tg = argc > 3 ? atof(argv[3]) : 49;
  static uint16_t buf[W * H];
  m3d::Canvas cv; cv.p = buf; cv.w = W; cv.h = H; cv.sw = false; cv.clipAll();
  m3d::buildLandRaster(MAP_PTS, MAP_SEG, MAP_NSEG, al);
  m3d::buildProjMask(W, H, CX, CY, R, lat0, lon0, al);
  // sole: 18 dicembre, 18:54 UTC
  double sLat = -23.4, sLon = -15.0 * (18.9 - 12);
  double la = lat0 * M_PI / 180, lo = lon0 * M_PI / 180, sa = sLat * M_PI / 180, so = sLon * M_PI / 180;
  double S[3] = {cos(sa) * cos(so), cos(sa) * sin(so), sin(sa)};
  float sun[3] = {(float)(cos(la) * cos(lo) * S[0] + cos(la) * sin(lo) * S[1] + sin(la) * S[2]),
                  (float)(-sin(la) * cos(lo) * S[0] - sin(la) * sin(lo) * S[1] + cos(la) * S[2]),
                  (float)(-sin(lo) * S[0] + cos(lo) * S[1])};
  m3d::renderGlobe(cv, CX, CY, R, sun, 14, 18, 26);
  m3d::dial(cv, CX, CY, R);
  if (argc > 4) m3d::coast(cv, MAP_PTS, MAP_SEG, MAP_NSEG, lat0, lon0, CX, CY, R);
  for (int i = 0; i < DXCC_N; i++) if (DXCC[i].label) { float x, y; m3d::project(DXCC[i].lat / 100.0, DXCC[i].lon / 100.0, lat0, lon0, CX, CY, R, x, y); m3d::dot(cv, x, y, 2.2f, 255, 180, 40); printf("%s %.0f %.0f\n", DXCC[i].pfx, x, y); }
  // overlay
  m3d::target(cv, CX, CY, R, tg, true, CX + 0.45f * R * sinf(tg * m3d::DEG), CY - 0.45f * R * cosf(tg * m3d::DEG));
  if (az > 360) m3d::overlapArc(cv, CX, CY, R);
  m3d::needle(cv, CX, CY, R, fmodf(az, 360));
  FILE *f = fopen(argv[1], "wb");
  fprintf(f, "P6 %d %d 255\n", W, H);
  for (int i = 0; i < W * H; i++) {
    int r, g, b; cv.get(i % W, i / W, r, g, b);
    fputc(r, f); fputc(g, f); fputc(b, f);
  }
  fclose(f);
  return 0;
}
