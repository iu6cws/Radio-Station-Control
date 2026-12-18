// Anteprima sul computer di pulsanti 3D e tessere antenna (stesso codice del display).
// g++ -O2 -Iinclude tools/ui3d_preview.cpp -o ui && ./ui out.ppm
#include <stdio.h>
#include "ui3d.h"
struct G {   // finta grafica: le poche funzioni usate dai pulsanti
  m3d::Canvas &c;
  void px(int x, int y, uint16_t col) { if (x < 0 || y < 0 || x >= c.w || y >= c.h) return; int r, g, b; ui3d::unpack(col, r, g, b); c.put(x, y, r, g, b); }
  void fillRect(int x, int y, int w, int h, uint16_t col) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) px(x + i, y + j, col); }
  void drawFastHLine(int x, int y, int w, uint16_t col) { for (int i = 0; i < w; i++) px(x + i, y, col); }
  void fillRoundRect(int x, int y, int w, int h, int r, uint16_t col) { for (int j = 0; j < h; j++) { int in = ui3d::inset(j, h, r); drawFastHLine(x + in, y + j, w - 2 * in, col); } }
  void drawRoundRect(int x, int y, int w, int h, int r, uint16_t col) {
    for (int j = 0; j < h; j++) { int in = ui3d::inset(j, h, r); int in2 = j > 0 ? ui3d::inset(j - 1, h, r) : w / 2; int in3 = j < h - 1 ? ui3d::inset(j + 1, h, r) : w / 2;
      if (j == 0 || j == h - 1) { drawFastHLine(x + in, y + j, w - 2 * in, col); continue; }
      int a = in < in2 ? in : in2, bmax = in > in3 ? in : in3; (void)a;
      for (int i = in; i <= (in2 > in ? in2 : in) && i <= (in3 > in ? in3 : in); i++) { px(x + i, y + j, col); px(x + w - 1 - i, y + j, col); }
      px(x + in, y + j, col); px(x + w - 1 - in, y + j, col); (void)bmax; }
  }
};
static uint16_t c565(int r, int g, int b) { return ui3d::pack(r, g, b); }
int main(int, char **argv) {
  static uint16_t buf[800 * 480];
  m3d::Canvas cv; cv.p = buf; cv.w = 800; cv.h = 480; cv.clipAll();
  G g{cv};
  uint16_t BG = c565(14, 18, 26), BTN = c565(44, 56, 78), GRN = c565(40, 150, 80), AMB = c565(255, 180, 40), BTNB = c565(70, 70, 110), RED = c565(200, 50, 50);
  g.fillRect(0, 0, 800, 480, BG);
  // barra di navigazione
  const int NX[6] = {396, 452, 531, 574, 665, 745}, NW[6] = {53, 76, 40, 88, 77, 51};
  for (int i = 0; i < 6; i++) ui3d::button(g, NX[i], 4, NW[i], 42, 8, i == 5 ? AMB : BTN, BG);
  // tessere antenna
  const char *nm[5] = {"LZA10-5", "WINDOM 40/80", "VERTICAL", "DIPOLE", "END FED"};
  for (int i = 0; i < 5; i++) {
    int x = 24 + i * 152; bool on = i == 0;
    ui3d::button(g, x, 64, 144, 150, 12, on ? GRN : BTN, BG, i == 2);
    int oy = i == 2 ? 2 : 0;
    m3d::Canvas t = cv; t.clip(x + 3, 64 + 3 + oy, x + 140, 64 + 142 + oy);
    if (on) ui3d::antIcon(t, ui3d::antType(nm[i]), x + 34, 64 + 16 + oy, 98, 68, 215, 255, 225, 0.62f);
    else ui3d::antIcon(t, ui3d::antType(nm[i]), x + 34, 64 + 16 + oy, 98, 68, 160, 195, 240, 0.55f);
    // numero: pastiglia in alto a sinistra
    m3d::disc(cv, x + 22, 64 + 22 + oy, 15, 0, 0, 0, 0.35f);
    m3d::ring(cv, x + 22, 64 + 22 + oy, 15, 1.4f, 255, 255, 255, 0.25f);
  }
  // AUTO / MANUAL e bande
  ui3d::button(g, 24, 226, 180, 56, 10, BTN, BG); ui3d::button(g, 212, 226, 180, 56, 10, AMB, BG);
  for (int i = 0; i < 11; i++) { int x = 24 + i * 68; if (i % 3) ui3d::button(g, x, 318, 62, 66, 8, BTNB, BG); else ui3d::well(g, x, 318, 62, 66, 8, c565(24, 30, 42), BG); }
  ui3d::button(g, 24, 400, 150, 52, 10, BTNB, BG);
  ui3d::button(g, 600, 404, 180, 60, 8, RED, BG); ui3d::button(g, 400, 404, 180, 60, 8, GRN, BG);
  FILE *f = fopen(argv[1], "wb"); fprintf(f, "P6 800 480 255\n");
  for (int i = 0; i < 800 * 480; i++) { int r, gg, b; cv.get(i % 800, i / 800, r, gg, b); fputc(r, f); fputc(gg, f); fputc(b, f); }
  fclose(f);
}
