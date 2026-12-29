// Pannello di stazione IU6CWS - Waveshare ESP32-S3-Touch-LCD-7 (800x480)
// Rotore G-1000DXC / GS-232, orologio, DX cluster con log MacLoggerDX, amplificatore SPE Expert (TAURUS).
// Pannello rotore IU6CWS (QTH Cupello, JN72ib) (c) 2026;
//
// Il display parla via WiFi con tre programmi sul Mac (cartella mac/ del progetto):
//   gs232_bridge.py  porta 4533  rotore (protocollo rotctld di Hamlib)
//   dx_cluster.py    porta 4540  spot del DX cluster confrontati con il log
//   spe_bridge.py    porta 4550  amplificatore SPE Expert via USB
// e direttamente con il commutatore d'antenna (TTGO T-Display, porta 80, progetto Antenna_Switch_IU6CWS)
// Mappa: proiezione azimutale equidistante centrata sul locatore inserito nel SETUP.

#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <Preferences.h>
#include <ArduinoOTA.h>
#include <math.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <lgfx/v1/platforms/esp32s3/Panel_RGB.hpp>
#include <lgfx/v1/platforms/esp32s3/Bus_RGB.hpp>

#include "map_data.h"
#include "dxcc_data.h"
#include "map3d.h"     // grafica 3D della mappa (globo, rilievo, lancetta)
#include "ui3d.h"      // pulsanti 3D, campi incassati, disegni delle antenne

// ------------------------------------------------------------------ display
class LGFX : public lgfx::LGFX_Device {
 public:
  lgfx::Bus_RGB bus;
  lgfx::Panel_RGB panel;
  lgfx::Touch_GT911 touch;
  LGFX() {
    {
      auto c = panel.config();
      c.memory_width = c.panel_width = 800;
      c.memory_height = c.panel_height = 480;
      c.offset_x = c.offset_y = 0;
      panel.config(c);
    }
    {
      auto c = panel.config_detail();
      c.use_psram = 1;
      panel.config_detail(c);
    }
    {
      auto c = bus.config();
      c.panel = &panel;
      // B3..B7
      c.pin_d0 = 14; c.pin_d1 = 38; c.pin_d2 = 18; c.pin_d3 = 17; c.pin_d4 = 10;
      // G2..G7
      c.pin_d5 = 39; c.pin_d6 = 0; c.pin_d7 = 45; c.pin_d8 = 48; c.pin_d9 = 47; c.pin_d10 = 21;
      // R3..R7
      c.pin_d11 = 1; c.pin_d12 = 2; c.pin_d13 = 42; c.pin_d14 = 41; c.pin_d15 = 40;
      c.pin_henable = 5; c.pin_vsync = 3; c.pin_hsync = 46; c.pin_pclk = 7;
      c.freq_write = 14000000;
      c.hsync_pulse_width = 4; c.hsync_back_porch = 8; c.hsync_front_porch = 8;
      c.vsync_pulse_width = 4; c.vsync_back_porch = 8; c.vsync_front_porch = 8;
      c.hsync_polarity = 0; c.vsync_polarity = 0;
      c.pclk_active_neg = 0; c.de_idle_high = 0; c.pclk_idle_high = 0;
      bus.config(c);
    }
    panel.setBus(&bus);
    {
      auto c = touch.config();
      c.x_min = 0; c.x_max = 799; c.y_min = 0; c.y_max = 479;
      c.pin_int = -1; c.pin_rst = -1;
      c.bus_shared = false; c.offset_rotation = 0;
      c.i2c_port = 1; c.pin_sda = 8; c.pin_scl = 9; c.freq = 400000;
      c.i2c_addr = 0x5D;
      touch.config(c);
      panel.setTouch(&touch);
    }
    setPanel(&panel);
  }
  void setTouchAddr(uint8_t a) {
    auto c = touch.config();
    c.i2c_addr = a;
    touch.config(c);
  }
};

static LGFX lcd;
static LGFX_Sprite mapSpr(&lcd);   // mappa senza indicatori (si rifa solo quando cambia il locatore)
static LGFX_Sprite frame(&lcd);    // mappa + antenna + bersaglio, inviata allo schermo in un colpo solo (senza sfarfallio)
static LGFX_Sprite clk(&lcd);      // pagina orologio: casella di testo che si ridisegna senza sfarfallio
static LGFX_Sprite info(&lcd);     // zona in alto a destra

// Zona dello schermo in cui le pagine possono disegnare. Quando c'e' un avviso (NEW DXCC in basso,
// amplificatore in alto) la sua fascia resta esclusa: la pagina non lo cancella piu' e l'avviso
// non deve essere ridisegnato di continuo (era questo l'alternarsi che faceva sfarfallare lo schermo).
static int clipY0 = 0, clipY1 = 480;
static void lcdUnclip() { lcd.setClipRect(0, clipY0, 800, clipY1 - clipY0); }
static void lcdClip(int x, int y, int w, int h) {
  int x0 = max(x, 0), y0 = max(y, clipY0), x1 = min(x + w, 800), y1 = min(y + h, clipY1);
  if (x1 <= x0 || y1 <= y0) lcd.setClipRect(0, 0, 0, 0);   // tutto sotto un avviso: non si disegna nulla
  else lcd.setClipRect(x0, y0, x1 - x0, y1 - y0);
}

// Luminosita': la scheda accende la retroilluminazione solo ON/OFF (EXIO2 del CH422G).
// Per regolarla (scheda Rev1.2): togliere R114 (EXIO2 -> EN dell'AP3032) e collegare il pad P1 (BL_EN) al piedino AD (GPIO6).
// Qui GPIO6 da' un PWM a 20 kHz; senza la modifica il pin non e' collegato e non succede nulla.
static const int BL_PIN = 6, BL_FREQ = 20000, BL_BITS = 8;
static void blInit() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(BL_PIN, BL_FREQ, BL_BITS);
#else
  ledcSetup(0, BL_FREQ, BL_BITS);
  ledcAttachPin(BL_PIN, 0);
#endif
}
static void blSet(int pct) {
  int v = pct >= 100 ? 255 : pct * 255 / 100;
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(BL_PIN, v);
#else
  ledcWrite(0, v);
#endif
}

// Espansore CH422G della scheda: EXIO1 = reset touch, EXIO2 = retroilluminazione, EXIO3 = reset LCD, EXIO4 = SD CS
static void ch422(uint8_t v) {
  Wire.beginTransmission(0x24); Wire.write(0x01); Wire.endTransmission();
  Wire.beginTransmission(0x38); Wire.write(v); Wire.endTransmission();
}

// ------------------------------------------------------------------ colori e geometria
static uint16_t C_BG, C_PANEL, C_OCEAN, C_LAND, C_GRID, C_TXT, C_DIM, C_AMBER, C_RED, C_GREEN, C_BEAM, C_BTN, C_BTNB;

static const int MAP_CX = 240, MAP_CY = 240, MAP_R = 232;  // cerchio della mappa
static const int PX = 480;                        // inizio del pannello di destra
static const int CS_X = 6, CS_Y = 434, CS_W = 100, CS_H = 40;   // pulsante "SPEED" (angolo mappa)
static const int INFO_Y = 112, INFO_H = 174;                    // zona informazioni a destra (sotto i pulsanti di navigazione)
static const int OA_X = 388, OA_Y = 436, OA_W = 88, OA_H = 40;  // indicatore ON AIR dell'amplificatore (angolo mappa)
// barra di navigazione: stessi pulsanti nella stessa posizione su tutte le pagine (in alto a destra)
// Con il sesto pulsante (ANT) la barra parte da x = 438: sulla pagina mappa quell'angolo e' fuori dal cerchio.
// Le larghezze seguono le scritte (FreeSansBold9pt7b: MAP 41, CLOCK 64, DX 25, TAURUS 76, METER 65, ANT 39) + margine:
// prima "TAURUS" e "METER" erano piu' larghe dei loro pulsanti. La barra va da x = 396 a 796.
static const int NAV_N = 6, NAV_Y = 4, NAV_H = 42;
static const int NAV_X[NAV_N] = {396, 452, 531, 574, 665, 745}, NAV_W[NAV_N] = {53, 76, 40, 88, 77, 51};
static const int NAV_X0 = 396;   // le intestazioni delle pagine devono finire prima di qui
static const char *NAV_L[NAV_N] = {"MAP", "CLOCK", "DX", "TAURUS", "METER", "ANT"};
static const double EARTH_KM = 6371.0;

static double myLat = 45.35, myLon = 23.2;
static double sLat0, cLat0;

static void setCenter(double lat, double lon) {
  myLat = lat; myLon = lon;
  sLat0 = sin(lat * DEG_TO_RAD); cLat0 = cos(lat * DEG_TO_RAD);
}

// azimut (gradi 0..360) e distanza angolare (radianti) dal mio locatore
static void azDist(double lat, double lon, double &az, double &c) {
  double p2 = lat * DEG_TO_RAD, dl = (lon - myLon) * DEG_TO_RAD;
  double s2 = sin(p2), c2 = cos(p2), cdl = cos(dl);
  double cc = sLat0 * s2 + cLat0 * c2 * cdl;
  if (cc > 1) cc = 1;
  if (cc < -1) cc = -1;
  c = acos(cc);
  az = atan2(sin(dl) * c2, cLat0 * s2 - sLat0 * c2 * cdl) * RAD_TO_DEG;
  if (az < 0) az += 360;
}

static void polar(double azDeg, double r, int &x, int &y) {
  double a = azDeg * DEG_TO_RAD;
  x = MAP_CX + (int)lround(r * sin(a));
  y = MAP_CY - (int)lround(r * cos(a));
}

static void proj(double lat, double lon, int &x, int &y) {
  double az, c;
  azDist(lat, lon, az, c);
  polar(az, MAP_R * c / M_PI, x, y);
}

static bool locToLL(String l, double &lat, double &lon) {
  l.trim(); l.toUpperCase();
  int n = l.length();
  if (n != 4 && n != 6 && n != 8) return false;
  if (l[0] < 'A' || l[0] > 'R' || l[1] < 'A' || l[1] > 'R') return false;
  if (!isdigit(l[2]) || !isdigit(l[3])) return false;
  if (n >= 6 && (l[4] < 'A' || l[4] > 'X' || l[5] < 'A' || l[5] > 'X')) return false;
  if (n == 8 && (!isdigit(l[6]) || !isdigit(l[7]))) return false;
  lon = (l[0] - 'A') * 20.0 - 180 + (l[2] - '0') * 2.0;
  lat = (l[1] - 'A') * 10.0 - 90 + (l[3] - '0') * 1.0;
  if (n == 4) { lon += 1.0; lat += 0.5; return true; }
  lon += (l[4] - 'A') * (2.0 / 24); lat += (l[5] - 'A') * (1.0 / 24);
  if (n == 6) { lon += 1.0 / 24; lat += 0.5 / 24; return true; }
  lon += (l[6] - '0') * (2.0 / 240) + 1.0 / 240;
  lat += (l[7] - '0') * (1.0 / 240) + 0.5 / 240;
  return true;
}

static String fmtLoc(String l) {
  l.trim(); l.toUpperCase();
  if (l.length() >= 6) { l.setCharAt(4, tolower(l[4])); l.setCharAt(5, tolower(l[5])); }
  return l;
}

// ------------------------------------------------------------------ impostazioni
static Preferences prefs;
static String cfgLoc = "JN72IB", cfgSsid, cfgPass, cfgHost = "192.168.1.33";   // valori iniziali: si cambiano nel SETUP
static int cfgPort = 4533;
static const int NB = 14;  // bande che si possono tracciare nel cluster (stessi nomi dello script)
static const char *BANDN[NB] = {"160M", "80M", "60M", "40M", "30M", "20M", "17M", "15M", "12M", "10M", "6M", "4M", "2M", "70CM"};
static uint32_t cfgBands = 0x3FFF;  // un bit acceso = banda tracciata (all'inizio tutte)
static int cfgSpeed = 0;            // velocita' rotore: 0 = non toccare, 1..4 = comando X1..X4 del GS-232B
static bool cfgAmpMon = true;       // amplificatore sorvegliato da tutte le pagine (allarmi, ON AIR, blocco rotazione)
static bool cfgTxLock = true;       // niente rotazione dal display mentre l'amplificatore trasmette
static float cfgHome = -1;          // posizione HOME memorizzata (fisica 0..450); -1 = non ancora impostata
static String cfgAntIp = "192.168.1.40";   // indirizzo del commutatore d'antenna (si cambia nella pagina ANT > SETUP)
static int cfgBright = 100;         // luminosita' del display in % (pagina METER > SETUP), vale per tutte le pagine
static bool cfgPwrAvg = false;      // strumento WATTS: false = PEP (picco), true = AVG (media)

static void loadCfg() {
  prefs.begin("rotor", true);
  cfgLoc = prefs.getString("loc", cfgLoc);
  cfgSsid = prefs.getString("ssid", "");
  cfgPass = prefs.getString("pass", "");
  cfgHost = prefs.getString("host", cfgHost);
  cfgPort = prefs.getInt("port", cfgPort);
  cfgBands = prefs.getUInt("bands", cfgBands);
  cfgSpeed = prefs.getInt("speed", cfgSpeed);
  cfgAmpMon = prefs.getBool("ampmon", cfgAmpMon);
  cfgTxLock = prefs.getBool("txlock", cfgTxLock);
  cfgHome = prefs.getFloat("home", cfgHome);
  cfgAntIp = prefs.getString("antip", cfgAntIp);
  cfgBright = constrain(prefs.getInt("bright", cfgBright), 5, 100);
  cfgPwrAvg = prefs.getBool("pwravg", cfgPwrAvg);
  prefs.end();
}
static void saveCfg() {
  prefs.begin("rotor", false);
  prefs.putString("loc", cfgLoc);
  prefs.putString("ssid", cfgSsid);
  prefs.putString("pass", cfgPass);
  prefs.putString("host", cfgHost);
  prefs.putInt("port", cfgPort);
  prefs.putUInt("bands", cfgBands);
  prefs.putInt("speed", cfgSpeed);
  prefs.putBool("ampmon", cfgAmpMon);
  prefs.putBool("txlock", cfgTxLock);
  prefs.putFloat("home", cfgHome);
  prefs.putString("antip", cfgAntIp);
  prefs.putInt("bright", cfgBright);
  prefs.putBool("pwravg", cfgPwrAvg);
  prefs.end();
}

// ------------------------------------------------------------------ stato
static float curAz = NAN;      // posizione fisica riportata dal GS-232B (0..450)
static float cmdAz = NAN;      // ultima posizione comandata
static float dispAz = NAN;     // posizione mostrata: cambia solo con un movimento reale (il GS-232B puo' "ballare" di 1 grado)
static bool rotOk = false;
static String tgtPfx, tgtName; // bersaglio scelto
static double tgtBear = NAN, tgtKm = 0;
static bool tgtLP = false;
static int tgtX = -1, tgtY = -1;
static String toast; static uint32_t toastT = 0;
static int16_t dxX[DXCC_N], dxY[DXCC_N];
static uint8_t page = 0;       // 0 = rotore/mappa, 1 = orologio, 2 = DX cluster, 3 = amplificatore TAURUS, 4 = METER, 5 = commutatore ANT

static void say(const String &s) { toast = s; toastT = millis(); Serial.println(s); }

// stato dell'amplificatore SPE Expert (ultimo STATUS ricevuto da spe_bridge.py); il resto e' nella sezione TAURUS
struct TzState { char id[6]; bool op, tx; char bank, input, ant, atu, level, warn, alarm; int band, pout, temp; float swrAtu, swrAnt, vpa, ipa; };
static TzState tz = {"", false, false, '-', '-', '-', '-', 'L', 'N', 'N', 0, 0, 0, 0, 0, 0, 0};
static uint8_t tzLink = 5;      // 0 ponte non raggiungibile, 1 amplificatore non risponde, 2 collegato, 3 porta USB occupata, 4 errore, 5 non ancora interrogato
static uint32_t tzOkAt = 0;     // momento dell'ultimo stato valido
static bool tzFresh() { return tzLink == 2 && millis() - tzOkAt < 5000; }
// blocco rotazione: l'amplificatore sta trasmettendo (si disattiva nella pagina TAURUS > MORE)
static bool txLocked() { return cfgTxLock && tzFresh() && tz.tx; }
static String onAirSig = "x";   // cosa mostra l'indicatore ON AIR sulla mappa ("x" = da ridisegnare)

// ------------------------------------------------------------------ rotctld
static WiFiClient rc;
static uint32_t lastPoll = 0, lastConn = 0;
// pausa tra i tentativi di connessione: sale da 3 s a 30 s finche' il PC non risponde.
// Ogni tentativo e' traffico WiFi, e con tentativi ogni 3 s lo schermo "trema" a intervalli.
static uint32_t connWait = 3000;

static bool rcLine(String &s, uint32_t to = 700) {
  s = "";
  uint32_t t = millis();
  while (millis() - t < to) {
    while (rc.available()) {
      char ch = rc.read();
      if (ch == '\n') return true;
      if (ch != '\r') s += ch;
    }
    delay(1);
  }
  return false;
}

static void rotDrop() { rc.stop(); rotOk = false; }

static bool rotConnect() {
  if (WiFi.status() != WL_CONNECTED) return false;
  rc.stop();
  if (!rc.connect(cfgHost.c_str(), cfgPort, 1500)) {
    connWait = connWait * 2 > 30000 ? 30000 : connWait * 2;
    return false;
  }
  rc.setNoDelay(true);
  rotOk = true;
  connWait = 3000;
  return true;
}

// Protocollo Hamlib NET rotctld (verificato con rotctld 4.7.2):
//   "p\n"        -> "<az>\n<el>\n"  oppure, in caso di errore, solo "RPRT -n\n"
//   "P az el\n"  -> "RPRT 0\n"      (oppure "RPRT -n\n")
//   "M dir vit\n", "S\n" -> "RPRT 0\n"
// invia un comando di impostazione e legge fino alla riga RPRT
static bool rotCmd(const String &cmd) {
  if (!rotOk) rotConnect();  // alla pressione di un pulsante proviamo subito, senza aspettare la pausa
  if (!rotOk) { say("No connection to PC (rotctld)"); return false; }
  while (rc.available()) rc.read();
  rc.print(cmd + "\n");
  String r;
  for (int i = 0; i < 4; i++) {
    if (!rcLine(r, 1500)) { rotDrop(); say("PC not responding"); return false; }
    if (r.startsWith("RPRT")) break;
  }
  if (!r.startsWith("RPRT")) { rotDrop(); say("Odd reply from rotctld"); return false; }
  if (r != "RPRT 0") { say("Rotor: error " + r.substring(5)); return false; }
  return true;
}

// manda al controller la velocita' scelta (X1..X4); con "--" non tocca nulla
static void speedApply() {
  if (cfgSpeed >= 1 && cfgSpeed <= 4 && rotOk) rotCmd(String("X ") + cfgSpeed);
}

static void rotPoll() {
  if (!rotOk) return;
  while (rc.available()) rc.read();
  rc.print("p\n");
  String a, e;
  if (!rcLine(a)) { rotDrop(); return; }               // il PC / rotctld non risponde
  if (a.startsWith("RPRT")) { curAz = NAN; return; }  // rotctld e' ok, ma non riesce a leggere il controller (una sola riga)
  if (!rcLine(e)) { rotDrop(); return; }
  curAz = a.toFloat();
}

// sceglie la posizione fisica (0..450) piu' vicina per un azimut 0..360
static float physFor(float b) {
  if (isnan(curAz)) return b;
  float best = b;
  if (b + 360 <= 450 && fabsf(b + 360 - curAz) < fabsf(b - curAz)) best = b + 360;
  return best;
}

static void goAz(float phys) {
  if (txLocked()) { say("Blocked: amplifier is on air"); return; }
  if (phys < 0 || phys > 450) { say("Direction must be 0 to 450"); return; }
  if (rotCmd(String("P ") + String(phys, 1) + " 0")) { cmdAz = phys; say("Rotating to " + String((int)lround(phys)) + " deg"); }
}

// ------------------------------------------------------------------ disegno
// scritta su un pulsante, con una leggera ombra sotto (solo per le scritte chiare)
static void btnText(const String &t, int x, int y, uint16_t col, bool shadow = true) {
  if (shadow) { lcd.setTextColor(lcd.color565(0, 0, 0)); lcd.drawString(t, x + 1, y + 1); }
  lcd.setTextColor(col);
  lcd.drawString(t, x, y);
}

// posizione del pulsante di navigazione i: sulla pagina MAP sono piu' grandi, su 2 file di 3 nel pannello di destra;
// sulle altre pagine restano nella barra piccola in alto a destra
static void navBox(int i, int &x, int &y, int &w, int &h) {
  if (page == 0) {
    const int bw = 100, bh = 46, gx = 6, gy = 6;
    x = PX + 7 + (i % 3) * (bw + gx); y = 6 + (i / 3) * (bh + gy); w = bw; h = bh;
  } else { x = NAV_X[i]; y = NAV_Y; w = NAV_W[i]; h = NAV_H; }
}
static void drawNav() {
  for (int i = 0; i < NAV_N; i++) {
    bool cur = page == i;
    int x, y, w, h; navBox(i, x, y, w, h);
    ui3d::button(lcd, x, y, w, h, 8, cur ? C_AMBER : C_BTN, page == 0 ? C_PANEL : C_BG);
    lcd.setFont(page == 0 ? &fonts::FreeSansBold12pt7b : &fonts::FreeSansBold9pt7b);
    lcd.setTextDatum(textdatum_t::middle_center);
    btnText(NAV_L[i], x + w / 2, ui3d::btnCY(y, h, false), cur ? C_BG : C_TXT, !cur);
  }
}
static int navHit(int px, int py) {
  for (int i = 0; i < NAV_N; i++) {
    int x, y, w, h; navBox(i, x, y, w, h);
    if (px >= x && px < x + w && py >= y && py < y + h) return i;
  }
  return -1;
}

// Posizione del sole (punto della Terra dove e' allo zenit) dall'ora UTC; precisione circa 1 grado.
static bool sunPos(double &lat, double &lon) {
  time_t now = time(nullptr);
  if (now < 1700000000) return false;  // ora non ancora sincronizzata
  struct tm u;
  gmtime_r(&now, &u);
  double n = u.tm_yday + 1, h = u.tm_hour + u.tm_min / 60.0 + u.tm_sec / 3600.0;
  lat = -23.44 * cos(2 * M_PI / 365.0 * (n + 10));
  double b = 2 * M_PI * (n - 81) / 364.0;
  double eot = 9.87 * sin(2 * b) - 7.53 * cos(b) - 1.5 * sin(b);  // equazione del tempo, in minuti
  lon = -15.0 * (h - 12 + eot / 60.0);
  while (lon < -180) lon += 360;
  while (lon > 180) lon -= 360;
  return true;
}

// Zona notte: prodotto scalare della direzione del sole con il centro della mappa e con le direzioni nord ed est.
// Il globo (map3d.h) lo usa per scurire, pixel per pixel e con passaggio morbido, la parte al buio ("grey line").
static void sunVec(double sLat, double sLon, float v[3]) {
  double la = myLat * DEG_TO_RAD, lo = myLon * DEG_TO_RAD, sa = sLat * DEG_TO_RAD, so = sLon * DEG_TO_RAD;
  double S[3] = {cos(sa) * cos(so), cos(sa) * sin(so), sin(sa)};
  v[0] = (float)(cos(la) * cos(lo) * S[0] + cos(la) * sin(lo) * S[1] + sin(la) * S[2]);
  v[1] = (float)(-sin(la) * cos(lo) * S[0] - sin(la) * sin(lo) * S[1] + cos(la) * S[2]);
  v[2] = (float)(-sin(lo) * S[0] + cos(lo) * S[1]);
}

// Tele per map3d: scrive direttamente nel buffer degli sprite (l'ordine dei byte si scopre all'avvio)
static m3d::Canvas cvMap, cvFrame;
static const bool MAP_BEAM_FAN = true;   // fascio d'antenna traslucido attorno alla lancetta (false = solo lancetta)
static double maskLat = 999, maskLon = 999;   // centro per cui e' stata calcolata la maschera dei continenti
static void *psAlloc(size_t n) { void *p = ps_malloc(n); return p ? p : malloc(n); }
static void map3dInit() {
  mapSpr.drawPixel(0, 0, lcd.color565(255, 0, 0));
  uint16_t v = ((uint16_t *)mapSpr.getBuffer())[0];
  bool sw = v != 0xF800;
  for (auto *c : {&cvMap, &cvFrame}) { c->w = PX; c->h = 480; c->sw = sw; c->clipAll(); }
  cvMap.p = (uint16_t *)mapSpr.getBuffer();
  cvFrame.p = (uint16_t *)frame.getBuffer();
  m3d::buildLandRaster(MAP_PTS, MAP_SEG, MAP_NSEG, psAlloc);
}

static uint32_t mapSunT = 0;   // quando la mappa e' stata disegnata con la zona notte (0 = mai)

static void renderMap() {
  // continenti proiettati: si ricalcolano solo se e' cambiato il locatore
  if (myLat != maskLat || myLon != maskLon) {
    m3d::buildProjMask(PX, 480, MAP_CX, MAP_CY, MAP_R, myLat, myLon, psAlloc);
    maskLat = myLat; maskLon = myLon;
  }
  double sLat, sLon;
  float sv[3];
  bool sun = sunPos(sLat, sLon);
  if (sun) { sunVec(sLat, sLon, sv); mapSunT = millis() ? millis() : 1; }
  cvMap.clipAll();
  m3d::renderGlobe(cvMap, MAP_CX, MAP_CY, MAP_R, sun ? sv : nullptr, 14, 18, 26);
  m3d::dial(cvMap, MAP_CX, MAP_CY, MAP_R);
  // numeri dei gradi, con ombra
  mapSpr.setFont(&fonts::Font0);
  mapSpr.setTextDatum(textdatum_t::middle_center);
  for (int a = 0; a < 360; a += 30) {
    int x, y; polar(a, MAP_R - 22, x, y);
    const char *nm = a == 0 ? "N" : a == 90 ? "E" : a == 180 ? "S" : a == 270 ? "W" : nullptr;
    String t = nm ? String(nm) : String(a);
    if (nm) mapSpr.setFont(&fonts::FreeSansBold9pt7b);
    mapSpr.setTextColor(lcd.color565(0, 0, 0));
    mapSpr.drawString(t, x + 1, y + 1);
    mapSpr.setTextColor(nm ? C_TXT : lcd.color565(190, 210, 235));
    mapSpr.drawString(t, x, y);
    mapSpr.setFont(&fonts::Font0);
  }
  // paesi
  mapSpr.setTextDatum(textdatum_t::middle_left);
  for (int i = 0; i < DXCC_N; i++) {
    int x, y; proj(DXCC[i].lat / 100.0, DXCC[i].lon / 100.0, x, y);
    dxX[i] = x; dxY[i] = y;
    if (DXCC[i].label) {
      m3d::dot(cvMap, x + 0.5f, y + 0.5f, 2.2f, 255, 135, 0);
      mapSpr.setTextColor(lcd.color565(0, 0, 0));
      mapSpr.drawString(DXCC[i].pfx, x + 6, y + 1);
      mapSpr.setTextColor(C_AMBER);
      mapSpr.drawString(DXCC[i].pfx, x + 5, y);
    }
  }
  // io (la mia posizione)
  m3d::dot(cvMap, MAP_CX, MAP_CY, 4, 220, 40, 50);
  mapSpr.setFont(&fonts::FreeSansBold9pt7b);
  mapSpr.setTextDatum(textdatum_t::top_left);
  mapSpr.setTextColor(lcd.color565(0, 0, 0));
  mapSpr.drawString(fmtLoc(cfgLoc), 7, 5);
  mapSpr.setTextColor(C_TXT);
  mapSpr.drawString(fmtLoc(cfgLoc), 6, 4);
  // pulsante velocita' rotore
  mapSpr.setTextDatum(textdatum_t::middle_center);
  ui3d::button(mapSpr, CS_X, CS_Y, CS_W, CS_H, 8, C_BTN, C_BG);
  mapSpr.drawString(cfgSpeed ? "SPEED " + String(cfgSpeed) : String("SPEED --"), CS_X + CS_W / 2, CS_Y + CS_H / 2);
}

// Ridisegniamo solo il rettangolo in cui sono cambiati gli indicatori (vecchi + nuovi).
// Copiare l'intera mappa (PSRAM -> PSRAM -> schermo) a ogni cambio carica la PSRAM,
// che legge anche il controller RGB dello schermo -> l'immagine "trema".
struct Box { int x0, y0, x1, y1; };
static Box prevOv = {0, 0, -1, -1};
static bool mapFull = true;

static void boxAdd(Box &b, int x, int y) {
  if (b.x1 < b.x0) { b = {x, y, x, y}; return; }
  if (x < b.x0) b.x0 = x;
  if (y < b.y0) b.y0 = y;
  if (x > b.x1) b.x1 = x;
  if (y > b.y1) b.y1 = y;
}
static void boxUnion(Box &b, const Box &o) {
  if (o.x1 < o.x0) return;
  boxAdd(b, o.x0, o.y0); boxAdd(b, o.x1, o.y1);
}

static bool rotOverlap() { return !isnan(dispAz) && dispAz > 360; }   // oltre 360: secondo passaggio su 0-90

static Box overlayBox() {
  float curAz = dispAz;
  Box b = {0, 0, -1, -1};
  int x0, y0, x1, y1;
  if (!isnan(tgtBear)) {
    m3d::targetBox(MAP_CX, MAP_CY, MAP_R, tgtBear, tgtX >= 0 && !tgtLP, tgtX, tgtY, x0, y0, x1, y1);
    boxAdd(b, x0, y0); boxAdd(b, x1, y1);
  }
  if (!isnan(curAz)) {
    m3d::needleBox(MAP_CX, MAP_CY, MAP_R, fmodf(curAz, 360), x0, y0, x1, y1);
    boxAdd(b, x0, y0); boxAdd(b, x1, y1);
  }
  return b;
}

// Spot del DX cluster mostrati sulla mappa: nuovi DXCC (verde, con nominativo) e nuove bande (ambra).
struct MapDot { int16_t x, y; char st; char call[14]; char name[28]; float freq; int az, km; };
static const int MD_MAX = 30;
static MapDot mdot[MD_MAX];
static int mdotN = 0;
static Box dotBox(const MapDot &d) {
  Box b = {d.x - 9, d.y - 9, d.x + 9, d.y + 9};
  if (d.st == 'N') b.x1 += 6 + 6 * (int)strlen(d.call);
  return b;
}

// ricompone un rettangolo della mappa (sfondo + spot + bersaglio + antenna) e lo manda allo schermo
static void mapCompose(Box r) {
  float curAz = dispAz;  // disegniamo la posizione mostrata (con isteresi), non ogni lettura
  if (r.x0 < 0) r.x0 = 0;
  if (r.y0 < 0) r.y0 = 0;
  if (r.x1 > PX - 1) r.x1 = PX - 1;
  if (r.y1 > 479) r.y1 = 479;
  if (r.x1 < r.x0 || r.y1 < r.y0) return;
  if (r.x1 >= OA_X && r.y1 >= OA_Y) onAirSig = "x";  // l'indicatore ON AIR va ridisegnato sopra
  int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
  frame.setClipRect(r.x0, r.y0, w, h);
  mapSpr.pushSprite(&frame, 0, 0);
  frame.setFont(&fonts::Font0);
  frame.setTextDatum(textdatum_t::middle_left);
  cvFrame.clip(r.x0, r.y0, r.x1, r.y1);
  for (int i = 0; i < mdotN; i++) {
    const MapDot &d = mdot[i];
    bool nw = d.st == 'N';
    uint16_t c = nw ? lcd.color565(110, 255, 150) : C_AMBER;
    if (nw) m3d::dot(cvFrame, d.x + 0.5f, d.y + 0.5f, 4, 110, 255, 150);
    else m3d::dot(cvFrame, d.x + 0.5f, d.y + 0.5f, 4, 255, 135, 0);
    if (nw) {
      frame.setTextColor(lcd.color565(0, 0, 0)); frame.drawString(d.call, d.x + 10, d.y + 1);
      frame.setTextColor(c); frame.drawString(d.call, d.x + 9, d.y);
    }
  }
  if (rotOverlap()) m3d::overlapArc(cvFrame, MAP_CX, MAP_CY, MAP_R);
  if (!isnan(tgtBear)) m3d::target(cvFrame, MAP_CX, MAP_CY, MAP_R, tgtBear, tgtX >= 0 && !tgtLP, tgtX + 0.5f, tgtY + 0.5f);
  if (!isnan(curAz)) m3d::needle(cvFrame, MAP_CX, MAP_CY, MAP_R, fmodf(curAz, 360), MAP_BEAM_FAN);
  frame.clearClipRect();
  lcdClip(r.x0, r.y0, w, h);
  frame.pushSprite(&lcd, 0, 0);
  lcdUnclip();
}

static void drawMapArea() {
  if (page != 0) return;
  Box nb = overlayBox();
  Box r = prevOv;
  boxUnion(r, nb);
  static bool prevOvl = false;   // l'arco e' fermo: si ridisegna solo quando compare o scompare
  if (rotOverlap() != prevOvl) {
    prevOvl = !prevOvl;
    boxAdd(r, MAP_CX, MAP_CY - MAP_R - 2); boxAdd(r, MAP_CX + MAP_R + 2, MAP_CY);
  }
  if (mapFull) r = {0, 0, PX - 1, 479};
  prevOv = nb;
  mapFull = false;
  mapCompose(r);
}

// indicatore dell'amplificatore nell'angolo della mappa: rosso "ON AIR" con la potenza, verde "OPERATE"
static void drawOnAir() {
  if (page != 0) return;
  bool fresh = tzFresh();
  String sig = "-";
  if (fresh && tz.tx) sig = "T" + String(tz.pout);
  else if (fresh && tz.op) sig = "O";
  if (sig == onAirSig) return;
  onAirSig = sig;
  lcdClip(OA_X, OA_Y, OA_W, OA_H);
  if (sig == "-") mapSpr.pushSprite(&lcd, 0, 0);  // niente da mostrare: torna la mappa
  else {
    bool t = sig[0] == 'T';
    clk.fillRect(0, 0, OA_W, OA_H, C_BG);
    ui3d::button(clk, 0, 0, OA_W, OA_H, 8, t ? C_RED : lcd.color565(20, 100, 50), C_BG);
    clk.setFont(&fonts::FreeSansBold9pt7b);
    clk.setTextDatum(textdatum_t::middle_center);
    clk.setTextColor(C_TXT);
    clk.drawString(t ? "ON AIR" : "AMP", OA_W / 2, 11);
    clk.drawString(t ? String(tz.pout) + " W" : String("READY"), OA_W / 2, 29);
    clk.pushSprite(&lcd, OA_X, OA_Y);
  }
  lcdUnclip();
}

// la zona di destra si ridisegna solo quando cambia qualcosa di cio' che mostra
static String infoKey;

static String infoSig() {
  float curAz = dispAz;
  String k;
  k.reserve(96);
  k += (int)WiFi.status(); k += '|'; k += rotOk; k += '|';
  k += isnan(curAz) ? -1 : (int)lround(curAz); k += '|';
  k += isnan(cmdAz) ? -1 : (int)lround(cmdAz); k += '|';
  k += isnan(tgtBear) ? -1 : (int)lround(tgtBear); k += '|';
  k += (long)lround(tgtKm); k += '|'; k += tgtLP; k += '|'; k += tgtPfx; k += '|';
  bool t = toast.length() && millis() - toastT < 6000;
  if (t) { k += toast; k += toastT; }
  return k;
}

static void drawInfo(bool force = false) {
  if (page != 0) return;
  String k = infoSig();
  if (!force && k == infoKey) return;
  infoKey = k;
  float curAz = dispAz;
  info.fillScreen(C_PANEL);
  info.setTextDatum(textdatum_t::top_left);
  // stato
  info.setFont(&fonts::Font2);
  if (WiFi.status() != WL_CONNECTED) {
    info.setTextColor(C_RED);
    info.drawString(cfgSsid.length() ? ("WiFi: connecting to " + cfgSsid + "...") : String("WiFi not set - press SETUP"), 8, 2);
  } else if (!rotOk) {
    info.setTextColor(C_RED);
    info.drawString("PC " + cfgHost + ":" + cfgPort + " - no connection", 8, 2);
  } else if (isnan(curAz)) {
    info.setTextColor(C_AMBER);
    info.drawString("PC ok - GS-232 not responding", 8, 2);
  } else {
    info.setTextColor(C_GREEN);
    info.drawString("PC " + cfgHost + " - connected", 8, 2);
  }
  // antenna
  info.setFont(&fonts::FreeSans9pt7b);
  info.setTextColor(C_DIM);
  info.drawString("ANTENNA", 8, 20);
  info.setFont(&fonts::Font7);
  info.setTextDatum(textdatum_t::top_right);
  info.setTextColor(isnan(curAz) ? C_DIM : C_BEAM);
  String v = isnan(curAz) ? String("---") : String((int)lround(fmodf(curAz, 360)) % 360);
  info.drawString(v, 150, 36);
  info.drawCircle(162, 42, 6, isnan(curAz) ? C_DIM : C_BEAM);
  info.drawCircle(162, 42, 5, isnan(curAz) ? C_DIM : C_BEAM);
  info.setTextDatum(textdatum_t::top_left);
  info.setFont(&fonts::FreeSans9pt7b);
  if (!isnan(curAz) && curAz > 360) {
    info.setTextColor(C_AMBER);
    info.drawString("OVERLAP " + String((int)lround(curAz)), 178, 40);
  }
  if (!isnan(cmdAz) && !isnan(curAz) && fabsf(cmdAz - curAz) > 3) {
    info.setTextColor(C_AMBER);
    info.drawString("to " + String((int)lround(fmodf(cmdAz, 360))), 178, 64);
  }
  // bersaglio
  info.drawFastHLine(8, 90, 304, C_GRID);
  info.setTextColor(C_DIM);
  info.drawString("TARGET", 8, 94);
  if (isnan(tgtBear)) {
    info.setTextColor(C_DIM);
    info.drawString("tap the map", 8, 114);
  } else {
    info.setFont(&fonts::FreeSansBold9pt7b);
    info.setTextColor(C_AMBER);
    String t = tgtPfx.length() ? (tgtPfx + "  " + tgtName) : String("map point");
    if (tgtLP) t = "LP: " + t;
    info.drawString(t.substring(0, 20), 100, 94);
    info.setFont(&fonts::FreeSans12pt7b);
    info.setTextColor(C_TXT);
    info.drawString(String((int)lround(tgtBear) % 360) + " deg   " + String((long)lround(tgtKm)) + " km", 8, 118);
  }
  // messaggio
  if (toast.length() && millis() - toastT < 6000) {
    info.setFont(&fonts::Font2);
    info.setTextColor(C_TXT);
    info.drawString(toast.substring(0, 38), 8, 152);
  }
  info.pushSprite(&lcd, PX, INFO_Y);
}

// ------------------------------------------------------------------ pulsanti
enum { B_CCW, B_STOP, B_CW, B_GO, B_LP, B_DEG, B_HOME, B_SET, B_N };
struct Btn { int x, y, w, h; const char *lbl; uint16_t *col; };
static Btn btn[B_N];

// 3 file di pulsanti in basso: movimento, comandi, HOME (largo 2 colonne) + SETUP
static void layoutButtons() {
  const int bw = 100, bh = 52, gx = 6, gy = 7, x0 = PX + 7, y0 = 304;
  const char *lbl[B_N] = {"<< CCW", "STOP", "CW >>", "ROTATE", "SP / LP", "DEGREES", "HOME", "SETUP"};
  uint16_t *col[B_N] = {&C_BTN, &C_RED, &C_BTN, &C_GREEN, &C_BTN, &C_BTN, &C_BTNB, &C_BTNB};
  for (int i = 0; i < B_N; i++) {
    btn[i] = {x0 + (i % 3) * (bw + gx), y0 + (i / 3) * (bh + gy), bw, bh, lbl[i], col[i]};
  }
  btn[B_HOME].w = 2 * bw + gx;
  btn[B_SET].x = x0 + 2 * (bw + gx);
}

// HOME: tocco breve = va alla posizione memorizzata; tenuto premuto 3 s = memorizza la posizione attuale
static const uint32_t HOME_HOLD_MS = 3000;
static uint32_t homeT = 0;      // momento in cui e' stato premuto HOME (0 = non premuto)
static bool homeDone = false;   // la posizione e' gia' stata memorizzata durante questa pressione

static void drawButton(int i, bool pressed = false, float prog = -1) {
  Btn &b = btn[i];
  uint16_t bg = pressed ? C_AMBER : *b.col;
  ui3d::button(lcd, b.x, b.y, b.w, b.h, 8, bg, C_PANEL, pressed);
  lcd.setFont(&fonts::FreeSansBold9pt7b);
  lcd.setTextDatum(textdatum_t::middle_center);
  String l = String(b.lbl);
  if (i == B_HOME) l = cfgHome < 0 ? String("HOME (hold 3 s)") : "HOME  " + String((int)lround(cfgHome)) + " deg";
  btnText(l, b.x + b.w / 2, ui3d::btnCY(b.y, b.h, pressed) - (prog >= 0 ? 4 : 0), pressed ? C_BG : C_TXT, !pressed);
  // barra di avanzamento mentre si tiene premuto HOME per memorizzare
  if (prog >= 0) lcd.fillRect(b.x + 8, b.y + b.h - 10, (int)((b.w - 16) * (prog > 1 ? 1 : prog)), 5, C_BG);
}

static void drawAllButtons() {
  lcd.fillRect(PX, INFO_Y + INFO_H, 320, 480 - INFO_Y - INFO_H, C_PANEL);
  for (int i = 0; i < B_N; i++) drawButton(i);
}

static int hitButton(int x, int y) {
  for (int i = 0; i < B_N; i++)
    if (x >= btn[i].x && x < btn[i].x + btn[i].w && y >= btn[i].y && y < btn[i].y + btn[i].h) return i;
  return -1;
}

// ------------------------------------------------------------------ pagina orologio
static const char *MY_CALL = "IU6CWS", *MY_NAME = "DAMIAN";
static const char *TZ_STR = "CET-1CEST,M3.5.0,M10.5.0/3";  // Italia: ora solare/legale automatica
static const char *GIORNI[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static bool ntpOn = false;
static String lUtc, lUtcD, lLoc, lLocD, lAnt, lSt;

// scrive un testo in una casella (x,y,w,h): lo disegna nello sprite e lo manda allo schermo tutto insieme
static void clkBox(String &last, const String &txt, int x, int y, int w, int h, const lgfx::IFont *font,
                   float size, uint16_t col, textdatum_t dt, bool force) {
  if (!force && txt == last) return;
  last = txt;
  clk.fillRect(0, 0, w, h, C_BG);
  clk.setFont(font);
  clk.setTextSize(size);
  if (font == &fonts::FreeSansBold18pt7b && clk.textWidth(txt) > w - 8) clk.setFont(&fonts::FreeSansBold12pt7b);   // scritta lunga
  clk.setTextColor(col);
  clk.setTextDatum(dt);
  int tx = dt == textdatum_t::middle_right ? w - 4 : dt == textdatum_t::middle_left ? 4 : w / 2;
  clk.drawString(txt, tx, h / 2);
  lcdClip(x, y, w, h);
  clk.pushSprite(&lcd, x, y);
  lcdUnclip();
}

static void drawClock(bool force = false) {
  time_t now = time(nullptr);
  bool ok = now > 1700000000;  // prima della sincronizzazione l'ora e' ferma al 1970
  struct tm u, l;
  char b[48];
  if (ok) { gmtime_r(&now, &u); localtime_r(&now, &l); }

  if (force) {
    lcd.fillScreen(C_BG);
    lcd.setFont(&fonts::FreeSansBold24pt7b);
    lcd.setTextDatum(textdatum_t::top_left);
    lcd.setTextColor(C_AMBER);
    lcd.drawString(MY_CALL, 24, 14);
    int w = lcd.textWidth(MY_CALL);
    lcd.setTextColor(C_DIM);
    if (24 + w + 24 + lcd.textWidth(MY_NAME) > NAV_X0 - 8) { lcd.setFont(&fonts::FreeSansBold18pt7b); lcd.drawString(MY_NAME, 24 + w + 24, 22); }
    else lcd.drawString(MY_NAME, 24 + w + 24, 14);
    lcd.drawFastHLine(24, 66, 752, C_GRID);
    lcd.drawFastHLine(24, 244, 752, C_GRID);
    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextColor(C_DIM);
    lcd.drawString("UTC", 24, 117);
    lcd.drawString("LOCAL", 24, 279);
    drawNav();
  }

  // ora e data UTC
  String s1 = "--:--:--", s2 = "";
  if (ok) {
    snprintf(b, sizeof b, "%02d:%02d:%02d", u.tm_hour, u.tm_min, u.tm_sec); s1 = b;
    snprintf(b, sizeof b, "%s  %02d-%02d-%04d", GIORNI[u.tm_wday], u.tm_mday, u.tm_mon + 1, 1900 + u.tm_year); s2 = b;
  }
  clkBox(lUtc, s1, 160, 80, 480, 100, &fonts::Font7, 2.0f, ok ? C_BEAM : C_DIM, textdatum_t::middle_center, force);
  clkBox(lUtcD, s2, 20, 186, 760, 40, &fonts::FreeSans18pt7b, 1.0f, C_DIM, textdatum_t::middle_center, force);

  // ora e data locali
  s1 = "--:--:--"; s2 = "";
  if (ok) {
    snprintf(b, sizeof b, "%02d:%02d:%02d", l.tm_hour, l.tm_min, l.tm_sec); s1 = b;
    snprintf(b, sizeof b, "%s  %02d-%02d-%04d", GIORNI[l.tm_wday], l.tm_mday, l.tm_mon + 1, 1900 + l.tm_year); s2 = b;
  }
  clkBox(lLoc, s1, 160, 262, 480, 60, &fonts::Font7, 1.0f, ok ? C_TXT : C_DIM, textdatum_t::middle_center, force);
  clkBox(lLocD, s2, 20, 330, 760, 40, &fonts::FreeSans18pt7b, 1.0f, C_DIM, textdatum_t::middle_center, force);

  // posizione antenna (in basso a destra)
  float az = dispAz;
  String a = isnan(az) ? String("ANTENNA ---") : ("ANTENNA " + String((int)lround(fmodf(az, 360)) % 360) + " deg");
  clkBox(lAnt, a, 440, 420, 336, 44, &fonts::FreeSans18pt7b, 1.0f, isnan(az) ? C_DIM : C_BEAM, textdatum_t::middle_right, force);

  // stato dell'ora
  String st; uint16_t sc;
  if (WiFi.status() != WL_CONNECTED) { st = "WiFi not connected"; sc = C_RED; }
  else if (!ok) { st = "Waiting for time from the internet..."; sc = C_AMBER; }
  else { st = "Time synced from the internet (NTP)"; sc = C_DIM; }
  clkBox(lSt, st, 24, 424, 410, 36, &fonts::FreeSans12pt7b, 1.0f, sc, textdatum_t::middle_left, force);
}

// ------------------------------------------------------------------ pagina DX cluster
// Gli spot arrivano dallo script dx_cluster.py sul Mac (stessa macchina del rotore, porta CX_PORT).
// Formato di ogni riga: frequenza|nominativo|paese|azimut|km|stato|minuti|banda
// stato: N nuovo DXCC, B nuova banda, C paese collegato ma non confermato (QSL), W gia' collegato
// Il controllo degli spot parte in sottofondo anche dalle altre pagine: un nuovo DXCC su una banda tracciata mostra un avviso.
static const int CX_PORT = 4540;
static const int CX_MAX = 30;                                   // spot piu' recenti ricevuti dallo script
static const int CX_ROWS = 8, CX_RY = 82, CX_RH = 44;           // 8 righe da 44 px
static const int CX_BW = 106, CX_BH = 42, CX_BY = 4;            // pulsante BANDS in alto
static const int CX_BANDX = 282;   // a sinistra della barra di navigazione (finisce a 388)
static const int CX_PVX = 600, CX_NXX = 692, CX_PW = 88, CX_PY = 438, CX_PH = 38;  // pulsanti PREV / NEXT (scorrono l'elenco)
struct CxSpot { float freq; char call[14]; char name[28]; int az; int km; char st; int8_t b; };
static CxSpot cxAll[CX_MAX], cxTmp[CX_MAX];   // tutti gli spot ricevuti
static CxSpot cx[CX_MAX];                     // quelli delle bande tracciate; sullo schermo 8 alla volta, da cxOff
static int cxAllN = 0, cxN = 0, cxNew = 0, cxBand = 0, cxOff = 0;
static bool cxOk = false, cxPrimed = false;
static uint32_t cxLast = 0;
static String cxSig, lCx, cxSeen[32];
static int cxSeenI = 0;
static CxSpot banner;                         // avviso "NEW DXCC"
static bool bannerOn = false;
static const int BAN_Y = 420;                 // avviso NEW DXCC: fascia rossa in basso, su tutte le pagine
static const uint32_t BAN_MS = 60000;         // quanto resta visibile (60 secondi)
static uint32_t bannerT = 0;
static bool bannerDirty = false;             // l'avviso va disegnato (appena nato o dopo un ridisegno della pagina)
static void applyClip();

static bool cxSplit(const String &l, String *p, int n) {
  int st = 0;
  for (int i = 0; i < n; i++) {
    int e = (i == n - 1) ? l.length() : l.indexOf('|', st);
    if (e < 0) return false;
    p[i] = l.substring(st, e);
    st = e + 1;
  }
  return true;
}

// manda una riga allo script del cluster sul Mac e ritorna la risposta (una riga), "" se non risponde
static String cxAsk(const String &req) {
  if (WiFi.status() != WL_CONNECTED) return "";
  WiFiClient c;
  if (!c.connect(cfgHost.c_str(), CX_PORT, 1500)) return "";
  c.setNoDelay(true);
  c.print(req + "\n");
  String line;
  uint32_t t = millis();
  while (millis() - t < 2500) {
    while (c.available()) {
      char ch = c.read();
      if (ch == '\r') continue;
      if (ch == '\n') { c.stop(); return line; }
      if (line.length() < 160) line += ch;
    }
    delay(5);
  }
  c.stop();
  return line;
}

// chiede l'elenco degli spot allo script sul Mac; ritorna false se non risponde
static bool cxFetch() {
  if (WiFi.status() != WL_CONNECTED) return false;
  WiFiClient c;
  if (!c.connect(cfgHost.c_str(), CX_PORT, 1200)) return false;
  c.setNoDelay(true);
  c.print("SPOTS\n");
  int n = 0;
  String line;
  bool end = false;
  uint32_t t = millis();
  while (millis() - t < 2000 && !end) {
    while (c.available()) {
      char ch = c.read();
      if (ch == '\r') continue;
      if (ch != '\n') { if (line.length() < 120) line += ch; continue; }
      if (line == "END") { end = true; break; }
      String p[8];
      if (n < CX_MAX && cxSplit(line, p, 8)) {
        CxSpot &q = cxTmp[n++];
        memset(&q, 0, sizeof q);
        q.freq = p[0].toFloat();
        strncpy(q.call, p[1].c_str(), sizeof q.call - 1);
        strncpy(q.name, p[2].c_str(), sizeof q.name - 1);
        q.az = p[3].toInt();
        q.km = p[4].toInt();
        q.st = p[5].length() ? p[5][0] : 'W';
        q.b = -1;
        for (int k = 0; k < NB; k++) if (p[7] == BANDN[k]) { q.b = k; break; }
      }
      line = "";
    }
    if (!end) delay(2);
  }
  c.stop();
  if (!end) return false;
  memcpy(cxAll, cxTmp, sizeof cxAll);
  cxAllN = n;
  return true;
}

static bool cxTracked(const CxSpot &q) { return q.b >= 0 && ((cfgBands >> q.b) & 1); }

// dall'elenco completo estrae le righe da mostrare: solo le bande tracciate
static void cxFilter() {
  cxN = 0; cxNew = 0; cxBand = 0;
  for (int i = 0; i < cxAllN; i++) {
    if (!cxTracked(cxAll[i])) continue;
    if (cxAll[i].st == 'N') cxNew++; else if (cxAll[i].st == 'B') cxBand++;
    if (cxN < CX_MAX) cx[cxN++] = cxAll[i];
  }
  if (cxOff >= cxN) cxOff = cxN ? ((cxN - 1) / CX_ROWS) * CX_ROWS : 0;
}

static void mapCompose(Box r);
// aggiorna gli spot mostrati sulla mappa (nuovi DXCC e nuove bande, solo bande tracciate);
// sullo schermo si ridisegnano solo i quadratini dove uno spot e' comparso o sparito
static void mapDotsUpdate() {
  static MapDot nd[MD_MAX];
  int n = 0;
  for (int i = 0; i < cxAllN && n < MD_MAX; i++) {
    const CxSpot &q = cxAll[i];
    if ((q.st != 'N' && q.st != 'B') || !cxTracked(q)) continue;
    MapDot &d = nd[n];
    memset(&d, 0, sizeof d);
    double rr = MAP_R * q.km / 20015.0;
    if (rr > MAP_R - 6) rr = MAP_R - 6;
    int x, y; polar(q.az, rr, x, y);
    bool dup = false;                       // stesso punto (stesso paese): si tiene lo spot piu' recente
    for (int k = 0; k < n; k++) if (abs(nd[k].x - x) < 6 && abs(nd[k].y - y) < 6) dup = true;
    if (dup) continue;
    d.x = x; d.y = y; d.st = q.st; d.freq = q.freq; d.az = q.az; d.km = q.km;
    strncpy(d.call, q.call, sizeof d.call - 1);
    strncpy(d.name, q.name, sizeof d.name - 1);
    n++;
  }
  bool same = n == mdotN;
  for (int i = 0; same && i < n; i++)
    if (nd[i].x != mdot[i].x || nd[i].y != mdot[i].y || nd[i].st != mdot[i].st || strcmp(nd[i].call, mdot[i].call)) same = false;
  if (same) return;
  static Box old[MD_MAX];
  int oldN = mdotN;
  for (int i = 0; i < oldN; i++) old[i] = dotBox(mdot[i]);
  memcpy(mdot, nd, sizeof mdot);
  mdotN = n;
  if (page != 0) return;
  for (int i = 0; i < oldN; i++) mapCompose(old[i]);
  for (int i = 0; i < mdotN; i++) mapCompose(dotBox(mdot[i]));
}

static bool cxWasSeen(const String &k) {
  for (int i = 0; i < 32; i++) if (cxSeen[i] == k) return true;
  return false;
}

// nuovo DXCC su una banda tracciata, mai notificato prima -> avviso (non sulla pagina cluster, dove si vede gia').
// Alla prima lettura dopo l'accensione gli spot gia' presenti vengono solo memorizzati, senza avvisi.
static void cxAlert() {
  for (int i = cxAllN - 1; i >= 0; i--) {  // dal piu' vecchio al piu' recente
    const CxSpot &q = cxAll[i];
    if (q.st != 'N' || !cxTracked(q)) continue;
    String k = String(q.call) + "|" + String(q.b);
    if (cxWasSeen(k)) continue;
    cxSeen[cxSeenI] = k;
    cxSeenI = (cxSeenI + 1) % 32;
    if (cxPrimed && page != 2) { banner = q; bannerOn = true; bannerT = millis(); bannerDirty = true; applyClip(); }
  }
  cxPrimed = true;
}

// avviso in alto sullo schermo, disegnato nello sprite e inviato in un colpo solo
static void drawBanner() {
  clk.fillRect(0, 0, 760, 56, lcd.color565(190, 20, 20));
  clk.drawRect(0, 0, 760, 56, C_TXT);
  clk.setTextDatum(textdatum_t::middle_left);
  clk.setFont(&fonts::FreeSansBold12pt7b);
  clk.setTextColor(C_TXT);
  clk.drawString("NEW DXCC  " + String(banner.call) + "  " + String(banner.name).substring(0, 18), 12, 17);
  clk.setFont(&fonts::FreeSans9pt7b);
  clk.drawString(String(BANDN[banner.b]) + "  " + String(banner.freq, 1) + " kHz   az " + String(banner.az) + "   " +
                     String(banner.km) + " km   -   tap to rotate",
                 12, 41);
  lcd.setClipRect(20, BAN_Y, 760, 56);   // l'avviso scrive nella sua fascia, esclusa per le pagine
  clk.pushSprite(&lcd, 20, BAN_Y);
  lcdUnclip();
}

// una riga dell'elenco: disegnata nello sprite e inviata allo schermo tutta insieme (senza sfarfallio)
static void cxRow(int i) {
  int k = i + cxOff;
  uint16_t bg = C_BG, tc = C_TXT;
  if (k < cxN) {
    if (cx[k].st == 'N') bg = lcd.color565(10, 85, 45);
    else if (cx[k].st == 'B') bg = lcd.color565(85, 62, 8);
    else if (cx[k].st == 'C') bg = lcd.color565(16, 44, 92);
    else tc = C_DIM;
  }
  clk.fillRect(0, 0, 760, CX_RH, bg);
  if (k < cxN) {
    const CxSpot &q = cx[k];
    clk.setTextDatum(textdatum_t::middle_left);
    clk.setFont(&fonts::FreeSans12pt7b);
    clk.setTextColor(tc);
    clk.drawString(String(q.freq, 1), 6, CX_RH / 2);
    clk.drawString(String(q.name).substring(0, 17), 300, CX_RH / 2);
    clk.setFont(&fonts::FreeSansBold12pt7b);
    clk.drawString(q.call, 130, CX_RH / 2);
    clk.setFont(&fonts::FreeSans12pt7b);
    clk.setTextDatum(textdatum_t::middle_right);
    clk.drawString(String(q.az), 596, CX_RH / 2);
    clk.drawString(String(q.km), 690, CX_RH / 2);
    if (q.st != 'W') {
      clk.setFont(&fonts::FreeSansBold9pt7b);
      clk.setTextDatum(textdatum_t::middle_left);
      clk.setTextColor(q.st == 'N' ? lcd.color565(150, 255, 180) : q.st == 'C' ? lcd.color565(150, 200, 255) : C_AMBER);
      clk.drawString(q.st == 'N' ? "NEW" : q.st == 'C' ? "QSL" : "BAND", 702, CX_RH / 2);
    }
  }
  lcdClip(20, CX_RY + i * CX_RH, 760, CX_RH);
  clk.pushSprite(&lcd, 20, CX_RY + i * CX_RH);
  lcdUnclip();
}

static void cxButton(int x, int y, int w, int h, const char *txt) {
  ui3d::button(lcd, x, y, w, h, 8, C_BTN, C_BG);
  lcd.setFont(&fonts::FreeSansBold9pt7b);
  lcd.setTextDatum(textdatum_t::middle_center);
  btnText(txt, x + w / 2, ui3d::btnCY(y, h, false), C_TXT);
}

static void drawCluster(bool force) {
  if (force) {
    lcd.fillScreen(C_BG);
    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.setTextColor(C_AMBER);
    lcd.drawString("DX CLUSTER", 24, CX_BY + CX_BH / 2);
    cxButton(CX_BANDX, CX_BY, CX_BW, CX_BH, "BANDS");
    drawNav();
    cxButton(CX_PVX, CX_PY, CX_PW, CX_PH, "< PREV");
    cxButton(CX_NXX, CX_PY, CX_PW, CX_PH, "NEXT >");
    lcd.drawFastHLine(24, 58, 752, C_GRID);
    lcd.setFont(&fonts::FreeSans9pt7b);
    lcd.setTextColor(C_DIM);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.drawString("FREQ kHz", 26, 70);
    lcd.drawString("CALL", 150, 70);
    lcd.drawString("COUNTRY", 320, 70);
    lcd.setTextDatum(textdatum_t::middle_right);
    lcd.drawString("AZ", 616, 70);
    lcd.drawString("KM", 710, 70);
  }
  // le righe si ridisegnano solo se l'elenco (o la parte mostrata) e' cambiato
  String sig = cxOk ? "1" : "0";
  sig += cxOff;
  for (int i = cxOff; i < cxN && i < cxOff + CX_ROWS; i++) { sig += cx[i].call; sig += cx[i].freq; sig += cx[i].st; }
  if (force || sig != cxSig) {
    cxSig = sig;
    for (int i = 0; i < CX_ROWS; i++) cxRow(i);
  }
  // riga di stato in basso
  String st; uint16_t sc;
  if (millis() - toastT < 6000 && toast.length()) { st = toast; sc = C_AMBER; }
  else if (!cxOk) { st = "Cluster script not reachable (port " + String(CX_PORT) + ")"; sc = C_RED; }
  else if (cxN == 0) { st = cxAllN ? "No spots on the selected bands" : "Waiting for spots..."; sc = C_DIM; }
  else {
    int last = cxOff + CX_ROWS < cxN ? cxOff + CX_ROWS : cxN;
    st = String(cxOff + 1) + "-" + String(last) + " of " + String(cxN) + "   " + String(cxNew) + " new DXCC, " + String(cxBand) + " new band";
    sc = C_DIM;
  }
  clkBox(lCx, st, 24, 438, 560, 36, &fonts::FreeSans12pt7b, 1.0f, sc, textdatum_t::middle_left, force);
}

// ------------------------------------------------------------------ pagina TAURUS (amplificatore SPE Expert)
// Il display parla con lo script spe_bridge.py sul Mac (porta TZ_PORT), che parla con l'amplificatore via USB.
// Comandi: "STATUS" -> "ST|id|op|tx|bank|input|band|ant|atu|level|pout|swrAtu|swrAnt|vpa|ipa|temp|warn|alarm"
//          "KEY n" (tasto del pannello SPE), "ON", "OFF"  -> "OK"   (oppure NOLINK / BUSY / ERR|testo)
// Con MONITOR acceso lo stato si legge in sottofondo da tutte le pagine (allarmi, ON AIR, blocco rotazione):
// in quel caso la porta USB dell'amplificatore resta occupata dal ponte e l'app sul Mac non puo' collegarsi.
static const int TZ_PORT = 4550;
static WiFiClient ac;
static String tzErr;
static uint32_t tzLast = 0, tzOffT = 0, tzSentAt = 0, tzPeakT = 0;
static bool tzPending = false;  // STATUS inviato, risposta non ancora arrivata (si legge senza fermare il display)
static String tzRx;
static int tzPeak = 0;          // picco di potenza, resta 1,5 s
static int tzOpShown = -1;
static uint8_t tzSet = 0;       // 0 = tasti principali, 1 = seconda schermata (MORE)
static String tzSig[12], tzHdrSig, tzStSig;
static const char *TZ_BANDS[12] = {"160m", "80m", "60m", "40m", "30m", "20m", "17m", "15m", "12m", "10m", "6m", "4m"};
static void redrawAll();

// pulsanti: key = codice del tasto SPE, oppure uno dei codici speciali qui sotto
enum { TZ_ON = 100, TZ_OFF, TZ_MORE, TZ_BACK, TZ_MON, TZ_LOCK };
struct TzBtn { int16_t x, y, w, h; const char *lbl; int16_t key; };
static const int TZ_NB = 10, TZ_R1 = 332, TZ_R2 = 390, TZ_BH = 52;
static const TzBtn TZA[TZ_NB] = {   // tasti principali
  {24, TZ_R1, 118, TZ_BH, "INPUT", 1}, {151, TZ_R1, 118, TZ_BH, "ANT", 4}, {278, TZ_R1, 118, TZ_BH, "< BAND", 2},
  {405, TZ_R1, 118, TZ_BH, "BAND >", 3}, {532, TZ_R1, 118, TZ_BH, "TUNE", 9}, {659, TZ_R1, 118, TZ_BH, "POWER", 11},
  {24, TZ_R2, 245, TZ_BH, "OPERATE", 13}, {278, TZ_R2, 118, TZ_BH, "ON", TZ_ON},
  {405, TZ_R2, 245, TZ_BH, "OFF (hold 1 s)", TZ_OFF}, {659, TZ_R2, 118, TZ_BH, "MORE", TZ_MORE},
};
static const TzBtn TZC[TZ_NB] = {   // seconda schermata: accordatore manuale, menu, opzioni
  {24, TZ_R1, 118, TZ_BH, "L -", 5}, {151, TZ_R1, 118, TZ_BH, "L +", 6}, {278, TZ_R1, 118, TZ_BH, "C -", 7},
  {405, TZ_R1, 118, TZ_BH, "C +", 8}, {532, TZ_R1, 118, TZ_BH, "< UP", 15}, {659, TZ_R1, 118, TZ_BH, "DOWN >", 16},
  {24, TZ_R2, 118, TZ_BH, "SET", 17}, {151, TZ_R2, 245, TZ_BH, "", TZ_MON},
  {405, TZ_R2, 245, TZ_BH, "", TZ_LOCK}, {659, TZ_R2, 118, TZ_BH, "BACK", TZ_BACK},
};
static const TzBtn *tzBtns() { return tzSet ? TZC : TZA; }
static int tzFind(int key) {
  for (int i = 0; i < TZ_NB; i++) if (tzBtns()[i].key == key) return i;
  return -1;
}

static bool tzConnect() {
  if (WiFi.status() != WL_CONNECTED) return false;
  if (ac.connected()) return true;
  ac.stop();
  tzPending = false; tzRx = "";
  if (!ac.connect(cfgHost.c_str(), TZ_PORT, 1200)) return false;
  ac.setNoDelay(true);
  return true;
}

// ultime letture di potenza (1,5 s): PEP = la piu' alta, AVG = la media
static const int PW_N = 12, PW_MS = 1500;
static int pwVal[PW_N];
static uint32_t pwT[PW_N];
static int pwI = 0;
static void pwrAdd(int w) { pwVal[pwI] = w; pwT[pwI] = millis() ? millis() : 1; pwI = (pwI + 1) % PW_N; }
static int pwrRead(bool avg, int now) {
  long sum = 0; int n = 0, mx = 0;
  for (int i = 0; i < PW_N; i++) {
    if (!pwT[i] || millis() - pwT[i] > PW_MS) continue;
    sum += pwVal[i]; n++; if (pwVal[i] > mx) mx = pwVal[i];
  }
  if (!n) return now;
  return avg ? (int)((sum + n / 2) / n) : mx;
}

// interpreta la risposta a STATUS
static void tzApply(const String &r) {
  if (r.startsWith("ST|")) {
    String p[18];
    if (!cxSplit(r, p, 18)) { tzLink = 4; tzErr = "bad reply"; return; }
    auto c0 = [](const String &s) { return s.length() ? s[0] : '-'; };
    strncpy(tz.id, p[1].c_str(), sizeof tz.id - 1); tz.id[sizeof tz.id - 1] = 0;
    tz.op = p[2] == "O"; tz.tx = p[3] == "T";
    tz.bank = c0(p[4]); tz.input = c0(p[5]); tz.band = p[6].toInt();
    tz.ant = c0(p[7]); tz.atu = c0(p[8]); tz.level = c0(p[9]);
    tz.pout = p[10].toInt(); tz.swrAtu = p[11].toFloat(); tz.swrAnt = p[12].toFloat();
    tz.vpa = p[13].toFloat(); tz.ipa = p[14].toFloat(); tz.temp = p[15].toInt();
    tz.warn = c0(p[16]); tz.alarm = c0(p[17]);
    tzLink = 2;
    tzOkAt = millis();
    pwrAdd(tz.pout);
    if (tz.pout >= tzPeak) { tzPeak = tz.pout; tzPeakT = millis(); }   // picco: sale subito, scende dopo 1,5 s
    else if (millis() - tzPeakT > 1500) { tzPeak = tz.pout; tzPeakT = millis(); }
  } else if (r == "NOLINK") tzLink = 1;
  else if (r == "BUSY") tzLink = 3;
  else { tzLink = 4; tzErr = r.startsWith("ERR|") ? r.substring(4) : r; }
}

// manda STATUS senza aspettare: la risposta la raccoglie tzPollRead() nei giri successivi di loop()
static void tzPollStart() {
  if (!tzConnect()) { tzLink = 0; return; }
  while (ac.available()) ac.read();
  tzRx = "";
  ac.print("STATUS\n");
  tzPending = true;
  tzSentAt = millis();
}
static void tzPollRead() {
  if (!tzPending) return;
  while (ac.available()) {
    char ch = ac.read();
    if (ch == '\n') { tzPending = false; tzApply(tzRx); tzRx = ""; return; }
    if (ch != '\r' && tzRx.length() < 200) tzRx += ch;
  }
  if (millis() - tzSentAt > 1500) { tzPending = false; tzRx = ""; ac.stop(); tzLink = 0; }
}

// comando con risposta immediata (tasti): aspetta la riga di risposta
static bool tzReq(const String &cmd, String &reply, uint32_t to) {
  reply = "";
  uint32_t t = millis();
  while (tzPending && millis() - t < 700) { tzPollRead(); delay(1); }   // prima finisce lo STATUS in corso
  if (tzPending) { tzPending = false; ac.stop(); }
  if (!tzConnect()) return false;
  while (ac.available()) ac.read();
  ac.print(cmd + "\n");
  t = millis();
  while (millis() - t < to) {
    while (ac.available()) {
      char ch = ac.read();
      if (ch == '\n') return true;
      if (ch != '\r' && reply.length() < 200) reply += ch;
    }
    if (!ac.connected() && !ac.available()) break;
    delay(1);
  }
  ac.stop();
  return false;
}

static void tzFail(const String &r) {
  if (r == "") say("Amplifier bridge not reachable");
  else if (r == "NOLINK") say("Amplifier not responding (is it on?)");
  else if (r == "BUSY") say("USB port busy: close SPE Expert Control");
  else say("Amplifier: " + r);
}

// interrogazione periodica, chiamata a ogni giro di loop() su tutte le pagine
static void tzTick(uint32_t now) {
  bool ampPg = page == 3 || page == 4;   // pagine dell'amplificatore: TAURUS e METER
  if (!ampPg && !cfgAmpMon) {   // sorveglianza spenta: fuori dalle pagine dell'amplificatore la connessione si chiude
    if (ac.connected()) ac.stop();
    tzPending = false;
    tzLink = 5;
    return;
  }
  tzPollRead();
  uint32_t iv;
  if (tzLink == 2) iv = ampPg ? (tz.tx ? 250 : 500) : (tz.tx ? 500 : 1000);
  else if (ampPg) iv = 3000;
  else iv = tzLink == 0 ? 15000 : 5000;
  if (!tzPending && (tzLast == 0 || now - tzLast >= iv)) {
    tzLast = now ? now : 1;
    tzPollStart();
  }
}

static const char *tzWarnText(char c) {
  switch (c) {
    case 'M': return "ALARM AMPLIFIER";
    case 'A': return "NO SELECTED ANTENNA";
    case 'S': return "SWR ANTENNA";
    case 'B': return "NO VALID BAND";
    case 'P': return "POWER LIMIT EXCEEDED";
    case 'O': return "OVERHEATING";
    case 'Y': return "ATU NOT AVAILABLE";
    case 'W': return "TUNING WITH NO POWER";
    case 'K': return "ATU BYPASSED";
    case 'R': return "POWER SWITCH HELD BY REMOTE";
    case 'T': return "COMBINER OVERHEATING";
    case 'C': return "COMBINER FAULT";
  }
  return "WARNING";
}

static const char *tzAlarmText(char c) {
  switch (c) {
    case 'S': return "SWR EXCEEDING LIMITS";
    case 'A': return "AMPLIFIER PROTECTION";
    case 'D': return "INPUT OVERDRIVING";
    case 'H': return "EXCESS OVERHEATING";
    case 'C': return "COMBINER FAULT";
  }
  return "ALARM";
}

// Avviso rosso su tutte le pagine (tranne TAURUS, dove si vede gia'): allarmi e avvisi importanti.
// Codice: 256 + lettera per un allarme, lettera per un avviso, 0 = niente.
static bool ampBanOn = false;
static bool ampBanDirty = false;
static int fullScr = 0;   // > 0 durante le schermate a tutto schermo (SETUP, tastiera, bande): niente fasce escluse
static void applyClip() {
  clipY0 = 0; clipY1 = 480;
  if (!fullScr) {
    if (ampBanOn && page != 3 && page != 4) clipY0 = 60;
    if (bannerOn && page != 2) clipY1 = BAN_Y;
  }
  lcdUnclip();
}
// da mettere all'inizio delle schermate a tutto schermo: toglie le fasce escluse e le rimette all'uscita
struct FullScreen {
  FullScreen() { fullScr++; applyClip(); }
  ~FullScreen() { fullScr--; applyClip(); bannerDirty = ampBanDirty = true; }
};
static int ampBanCode = 0, ampDismiss = 0;
static int ampCode() {
  if (!tzFresh()) return 0;
  if (tz.alarm != 'N' && tz.alarm != '-') return 256 + tz.alarm;
  if (tz.warn != 0 && strchr("SOPTMC", tz.warn)) return tz.warn;   // ROS, surriscaldamento, potenza, combinatore
  return 0;
}
static void drawAmpBanner() {
  bool al = ampBanCode >= 256;
  char c = (char)(ampBanCode & 255);
  clk.fillRect(0, 0, 760, 56, lcd.color565(170, 25, 25));
  clk.drawRect(0, 0, 760, 56, C_TXT);
  clk.setTextDatum(textdatum_t::middle_left);
  clk.setFont(&fonts::FreeSansBold12pt7b);
  clk.setTextColor(C_TXT);
  clk.drawString(String(al ? "AMPLIFIER ALARM:  " : "AMPLIFIER WARNING:  ") + (al ? tzAlarmText(c) : tzWarnText(c)), 12, 17);
  clk.setFont(&fonts::FreeSans9pt7b);
  clk.drawString("tap to open the TAURUS page", 12, 41);
  lcd.setClipRect(20, 4, 760, 56);
  clk.pushSprite(&lcd, 20, 4);
  lcdUnclip();
}

static void tzBtn(int i, bool pressed, float prog = -1) {
  const TzBtn &b = tzBtns()[i];
  bool ok = tzLink == 2;
  uint16_t bg = C_BTN, tc = C_TXT;
  String l = b.lbl;
  if (b.key == 13) {  // OPERATE / STANDBY: mostra l'azione che farebbe il tasto
    if (ok && tz.op) { bg = lcd.color565(150, 95, 10); l = "STANDBY"; }
    else { bg = lcd.color565(20, 100, 50); l = "OPERATE"; }
  } else if (b.key == TZ_OFF) bg = lcd.color565(130, 35, 35);
  else if (b.key == TZ_MON) { l = cfgAmpMon ? "MONITOR: ON" : "MONITOR: OFF"; if (cfgAmpMon) bg = lcd.color565(20, 100, 50); }
  else if (b.key == TZ_LOCK) { l = cfgTxLock ? "TX LOCK: ON" : "TX LOCK: OFF"; if (cfgTxLock) bg = lcd.color565(20, 100, 50); }
  else if (b.key == TZ_MORE || b.key == TZ_BACK) bg = C_BTNB;
  if (pressed) { bg = C_AMBER; tc = C_BG; }
  ui3d::button(lcd, b.x, b.y, b.w, b.h, 8, bg, C_BG, pressed);
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  lcd.setTextDatum(textdatum_t::middle_center);
  btnText(l, b.x + b.w / 2, ui3d::btnCY(b.y, b.h, pressed) - (prog >= 0 ? 4 : 0), tc, !pressed);
  if (prog >= 0) lcd.fillRect(b.x + 6, b.y + b.h - 11, (int)((b.w - 12) * (prog > 1 ? 1 : prog)), 6, C_BG);
}

static void tzDrawButtons() { for (int i = 0; i < TZ_NB; i++) tzBtn(i, false); }

// Le caselle e le barre si disegnano a pezzi di 128 punti in uno sprite piccolo in RAM interna e si mandano
// allo schermo pezzo per pezzo (come gli strumenti della pagina METER). Prima si usava lo sprite 'clk' in PSRAM:
// in trasmissione (4 letture al secondo) le copie PSRAM -> PSRAM rubavano banda al pannello RGB,
// che legge l'immagine dalla stessa PSRAM, e la pagina sfarfallava.
static LGFX_Sprite tzT(&lcd);
static const int TZ_TW = 128, TZ_TH = 54;
static int tzTState = 0;   // 0 = da creare, 1 = pronto, -1 = niente RAM (si usa clk come prima)
template <class F> static void tzChunks(int x, int y, int w, int h, F draw) {
  if (tzTState == 0) {
    tzT.setPsram(false);
    tzT.setColorDepth(16);
    tzTState = tzT.createSprite(TZ_TW, TZ_TH) ? 1 : -1;
  }
  if (tzTState < 0) {   // ripiego: tutto in clk come prima
    draw(clk, 0);
    lcdClip(x, y, w, h);
    clk.pushSprite(&lcd, x, y);
    lcdUnclip();
    return;
  }
  for (int ox = 0; ox < w; ox += TZ_TW) {
    draw(tzT, ox);
    lcdClip(x + ox, y, min(TZ_TW, w - ox), h);
    tzT.pushSprite(&lcd, x + ox, y);
  }
  lcdUnclip();
}

// casella con etichetta piccola e valore grande
static void tzTile(String &last, int x, int y, int w, int h, const char *lab, const String &val, uint16_t col, bool force) {
  String sig = String(lab) + "|" + val + "|" + col;
  if (!force && sig == last) return;
  last = sig;
  tzChunks(x, y, w, h, [&](LGFX_Sprite &s, int ox) {
    s.fillRect(0, 0, s.width(), s.height(), C_BG);
    ui3d::well(s, -ox, 0, w, h, 8, C_PANEL, C_BG);
    s.setTextDatum(textdatum_t::middle_center);
    s.setFont(&fonts::FreeSans9pt7b);
    s.setTextColor(C_DIM);
    s.drawString(lab, w / 2 - ox, 11);
    if (val.length() > 30) s.setFont(&fonts::FreeSansBold9pt7b);        // messaggi molto lunghi
    else if (val.length() > 8) s.setFont(&fonts::FreeSansBold12pt7b);
    else s.setFont(&fonts::FreeSansBold18pt7b);
    s.setTextColor(col);
    s.drawString(val, w / 2 - ox, h - 15);
  });
}

static String tzNum(float v) { return (v == (int)v) ? String((int)v) : String(v, 1); }

// Barra a 40 segmenti con scala sotto. I segmenti da 'amb' in poi sono ambra, da 'red' in poi rossi.
// peak >= minv: tacca bianca che resta sul valore massimo (picco).
static void tzBar(String &last, int y, const char *lab, float value, float minv, float maxv, const String &txt,
                  int amb, int red, float peak, bool force) {
  auto seg = [&](float v) {
    float f = maxv > minv ? (v - minv) / (maxv - minv) : 0;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    return (int)lroundf(f * 40);
  };
  int on = seg(value), pk = peak >= minv ? seg(peak) : 0;
  String sig = String(lab) + "|" + on + "|" + pk + "|" + txt + "|" + (int)maxv;
  if (!force && sig == last) return;
  last = sig;
  const int BX = 110, BW = 520, BY = 2, BH = 26;
  tzChunks(24, y, 752, 48, [&](LGFX_Sprite &s, int ox) {
    s.fillRect(0, 0, s.width(), s.height(), C_BG);
    s.setTextDatum(textdatum_t::middle_left);
    s.setFont(&fonts::FreeSansBold12pt7b);
    s.setTextColor(C_DIM);
    s.drawString(lab, -ox, BY + BH / 2);
    s.drawRect(BX - 2 - ox, BY - 2, BW + 4, BH + 4, C_GRID);
    for (int i = 0; i < 40; i++) {
      int sx = BX + i * (BW / 40) + 1 - ox;
      if (sx > s.width() || sx + BW / 40 < 0) continue;
      uint16_t c = i < on ? (i < amb ? C_GREEN : i < red ? C_AMBER : C_RED) : C_PANEL;
      if (pk > on && i == pk - 1) c = C_TXT;
      s.fillRect(sx, BY, BW / 40 - 2, BH, c);
    }
    s.setFont(&fonts::FreeSans9pt7b);
    s.setTextColor(C_DIM);
    s.setTextDatum(textdatum_t::middle_center);
    for (int q = 0; q <= 4; q++) s.drawString(tzNum(minv + (maxv - minv) * q / 4), BX + q * BW / 4 - ox, 40);
    s.setFont(&fonts::FreeSansBold12pt7b);
    s.setTextColor(C_TXT);
    s.setTextDatum(textdatum_t::middle_right);
    s.drawString(txt, 752 - 2 - ox, BY + BH / 2);
  });
}

static void drawTaurus(bool force) {
  if (force) {
    lcd.fillScreen(C_BG);
    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.setTextColor(C_AMBER);
    lcd.drawString("TAURUS", 24, 26);
    drawNav();
    lcd.drawFastHLine(24, 52, 752, C_GRID);
    tzOpShown = -1;
  }
  bool ok = tzLink == 2;
  uint16_t cOk = lcd.color565(90, 220, 120);

  // intestazione: stato
  String hs; uint16_t hc;
  if (!ok) { hs = tzLink == 5 ? "CONNECTING" : "NO DATA"; hc = C_AMBER; }
  else if (tz.alarm != 'N') { hs = "ALARM"; hc = C_RED; }
  else if (tz.tx) { hs = "ON AIR"; hc = C_RED; }
  else if (tz.op) { hs = "OPERATE"; hc = cOk; }
  else { hs = "STANDBY"; hc = C_DIM; }
  clkBox(tzHdrSig, hs, 190, 6, NAV_X0 - 6 - 190, 40, &fonts::FreeSansBold18pt7b, 1.0f, hc, textdatum_t::middle_left, force);

  // barre: potenza (con picco), corrente, ROS d'antenna (solo in trasmissione)
  float pmax = tz.level == 'H' ? 2000 : tz.level == 'M' ? 1000 : 500;
  bool tx = ok && tz.tx;
  tzBar(tzSig[0], 58, "PA OUT", ok ? tz.pout : 0, 0, pmax, ok ? String(tz.pout) + " W" : String("---"), 28, 36, ok ? tzPeak : -1, force);
  tzBar(tzSig[1], 108, "I PA", ok ? tz.ipa : 0, 0, 50, ok ? String(tz.ipa, 1) + " A" : String("---"), 28, 36, -1, force);
  tzBar(tzSig[2], 158, "SWR", tx && tz.swrAnt >= 1 ? tz.swrAnt : 1, 1, 3, tx && tz.swrAnt > 0 ? String(tz.swrAnt, 2) : String("-.--"), 10, 20, -1, force);

  // caselle
  auto X = [](int col) { return 24 + col * 127; };
  String lv = tz.level == 'H' ? "HIGH" : tz.level == 'M' ? "MID" : "LOW";
  // INPUT e BAND allineati ai tasti sotto (INPUT | ANT | < BAND)
  tzTile(tzSig[3], X(2), 210, 118, 54, "BAND", ok && tz.band >= 0 && tz.band < 12 ? String(TZ_BANDS[tz.band]) : String("--"), C_TXT, force);
  tzTile(tzSig[4], X(1), 210, 118, 54, "ANT", ok ? String(tz.ant) : String("--"), C_TXT, force);
  tzTile(tzSig[5], X(0), 210, 118, 54, "INPUT", ok ? String(tz.input) : String("--"), C_TXT, force);
  tzTile(tzSig[6], X(3), 210, 118, 54, "BANK", ok ? String(tz.bank) : String("--"), C_TXT, force);
  tzTile(tzSig[7], X(4), 210, 118, 54, "OUT LEVEL", ok ? lv : String("--"), C_TXT, force);
  tzTile(tzSig[8], X(5), 210, 118, 54, "TEMP", ok ? String(tz.temp) + "C" : String("--"), C_TXT, force);
  tzTile(tzSig[9], X(0), 270, 118, 54, "V PA", ok && tz.vpa > 0 ? String(tz.vpa, 1) + "V" : String("--"), C_TXT, force);
  uint16_t sCol = !tx ? C_DIM : tz.swrAtu >= 3 ? C_RED : tz.swrAtu >= 2 ? C_AMBER : C_TXT;
  tzTile(tzSig[10], X(1), 270, 118, 54, "SWR ATU", tx && tz.swrAtu > 0 ? String(tz.swrAtu, 2) : String("-.--"), sCol, force);
  String m = "--"; uint16_t mc = C_DIM;
  if (ok) {
    if (tz.alarm != 'N') { m = String("ALARM: ") + tzAlarmText(tz.alarm); mc = C_RED; }
    else if (tz.warn != 'N') { m = tzWarnText(tz.warn); mc = C_AMBER; }
    else if (tz.tx) { m = "ON AIR"; mc = C_RED; }
    else if (tz.op) { m = "READY"; mc = cOk; }
    else { m = "STANDBY"; mc = C_DIM; }
  }
  tzTile(tzSig[11], X(2), 270, 499, 54, "STATUS", m, mc, force);

  // pulsante OPERATE/STANDBY: si ridisegna quando cambia lo stato
  int ob = (ok ? 2 : 0) + (ok && tz.op ? 1 : 0);
  if (force) tzDrawButtons();
  else if (ob != tzOpShown && !tzOffT && tzSet == 0) tzBtn(tzFind(13), false);
  tzOpShown = ob;

  // riga di stato in basso
  String model = !strcmp(tz.id, "13K") ? String("Expert 1.3K-FA") : (!strcmp(tz.id, "15K") || !strcmp(tz.id, "15T")) ? String("Expert 1.5K-FA")
               : !strcmp(tz.id, "20K") ? String("Expert 2K-FA") : String("Expert ") + tz.id;
  String st; uint16_t sc;
  if (millis() - toastT < 6000 && toast.length()) { st = toast; sc = C_AMBER; }
  else if (tzLink == 0) { st = "Amplifier bridge not reachable (port " + String(TZ_PORT) + ")"; sc = C_RED; }
  else if (tzLink == 1) { st = "Amplifier not responding - is it switched on?"; sc = C_AMBER; }
  else if (tzLink == 3) { st = "USB port busy - close SPE Expert Control on the Mac"; sc = C_AMBER; }
  else if (tzLink == 4) { st = "Bridge error: " + tzErr; sc = C_RED; }
  else if (tzLink == 5) { st = "Connecting to the amplifier..."; sc = C_DIM; }
  else if (tzSet == 1) { st = "SET menu and L/C values are shown on the amplifier's own display"; sc = C_DIM; }
  else { st = "Connected - " + model; sc = C_DIM; }
  clkBox(tzStSig, st, 24, 448, 752, 28, &fonts::FreeSans9pt7b, 1.0f, sc, textdatum_t::middle_left, force);
}

static int tzHit(int x, int y) {
  const TzBtn *b = tzBtns();
  for (int i = 0; i < TZ_NB; i++)
    if (x >= b[i].x && x < b[i].x + b[i].w && y >= b[i].y && y < b[i].y + b[i].h) return i;
  return -1;
}

static void tzPress(int x, int y) {
  int i = tzHit(x, y);
  if (i < 0) return;
  int k = tzBtns()[i].key;
  if (k == TZ_MORE || k == TZ_BACK) {   // cambia la serie di tasti
    tzSet = k == TZ_MORE ? 1 : 0;
    tzOffT = 0;
    lcd.fillRect(24, TZ_R1, 753, TZ_R2 + TZ_BH - TZ_R1, C_BG);
    tzDrawButtons();
    return;
  }
  if (k == TZ_MON || k == TZ_LOCK) {
    if (k == TZ_MON) cfgAmpMon = !cfgAmpMon; else cfgTxLock = !cfgTxLock;
    saveCfg();
    tzBtn(i, false);
    return;
  }
  tzBtn(i, true);
  if (k == TZ_OFF) { tzOffT = millis(); return; }  // si spegne solo se il dito resta premuto 0,9 s
  String r;
  if (k == TZ_ON) {
    if (tzReq("ON", r, 1500) && r == "OK") say("Power-on sequence sent");
    else tzFail(r);
  } else if (!(tzReq("KEY " + String(k), r, 1500) && r == "OK")) tzFail(r);
  tzLast = 0;  // rilegge subito lo stato
}

static void tzRelease() {
  tzOffT = 0;
  tzDrawButtons();
}

// parte della pagina TAURUS chiamata a ogni giro di loop(): tasto OFF tenuto premuto e ridisegno
static void tzLoop(uint32_t now) {
  if (tzOffT) {
    int oi = tzFind(TZ_OFF);
    uint32_t held = millis() - tzOffT;   // ora letta adesso: 'now' puo' essere piu' vecchio del momento del tocco
    if (oi < 0) tzOffT = 0;
    else if (held >= 900) {
      tzOffT = 0;
      String r;
      if (tzReq("OFF", r, 1500) && r == "OK") say("Amplifier switched off");
      else tzFail(r);
      tzBtn(oi, false);
      tzLast = 0;
    } else {
      static uint32_t lp = 0;
      if (now - lp >= 80) { lp = now; tzBtn(oi, true, held / 900.0f); }
    }
  }
  static uint32_t lastD = 0;
  if (now - lastD >= 120) { lastD = now; drawTaurus(false); }
}

// ------------------------------------------------------------------ pagina METER: strumenti a lancetta SWR e potenza
// Due strumenti "analogici": SWR a sinistra, potenza a destra. Il quadrante si disegna una volta sola (PSRAM).
// Per non far tremare lo schermo (la PSRAM e' la stessa da cui il pannello RGB legge l'immagine) a ogni passo
// si ridisegnano SOLO i rettangoli che cambiano (lancetta vecchia/nuova, picco, targhetta), a pezzetti
// in un piccolo sprite nella RAM interna.
static const int MT_W = 380, MT_H = 350, MT_Y = 60;
static const int MT_X[2] = {14, 406};
static const int MT_CX = 190, MT_CY = 292, MT_R = 200, MT_PL = 252;   // perno, raggio della scala, inizio targhetta in basso
static const int MT_TW = 192, MT_TH = 32;                             // pezzetto di ridisegno (12 KB, RAM interna)
static LGFX_Sprite mtFace0(&lcd), mtFace1(&lcd), mtTile(&lcd);
static LGFX_Sprite *mtFace[2] = {&mtFace0, &mtFace1};
static int8_t mtOk = 0;             // 0 sprite da creare, 1 pronti, -1 memoria insufficiente
static int mtPm = 0;                // fondo scala della potenza usato per il quadrante attuale
static float mtVal[2] = {0, 0};     // posizione attuale delle lancette (0..1), con inerzia
static float mtShown[2] = {-1, -1}; // posizione disegnata
static float mtPkShown = 0;         // picco disegnato
static String mtBig[2], mtSm[2];    // testi della targhetta disegnati
static String mtStSig;

struct MtRect { int x0, y0, x1, y1; };   // x1, y1 esclusi

static float mtDeg(float f) { return 225 + 90 * f; }   // 0 = inizio scala (in alto a sinistra), 1 = fondo scala
static float mtSwrPos(float s) { return s <= 1 ? 0 : (s - 1) / (s + 1); }   // scala SWR come i rosmetri veri (coeff. di riflessione)
static int mtPmax() { return tz.level == 'H' ? 2000 : tz.level == 'M' ? 1000 : 500; }

// una tacca della scala con la sua scritta ("inf" = simbolo di infinito)
static void mtTick(LGFX_Sprite &s, float f, bool major, const char *lbl, uint16_t ink) {
  float a = mtDeg(f) * DEG_TO_RAD, c = cosf(a), n = sinf(a);
  float r0 = major ? MT_R - 18 : MT_R - 9;
  s.drawWideLine(lroundf(MT_CX + r0 * c), lroundf(MT_CY + r0 * n), lroundf(MT_CX + MT_R * c), lroundf(MT_CY + MT_R * n),
                 major ? 1.5f : 0.8f, ink);
  if (!lbl) return;
  int x = lroundf(MT_CX + (MT_R + 19) * c), y = lroundf(MT_CY + (MT_R + 19) * n);
  if (!strcmp(lbl, "inf")) {
    for (int k = 0; k < 2; k++) { s.drawCircle(x - 5, y, 5 - k, ink); s.drawCircle(x + 5, y, 5 - k, ink); }
  } else s.drawString(lbl, x, y);
}

// disegna il quadrante: m = 0 SWR, m = 1 potenza (fondo scala pmax)
static void mtFaceDraw(int m, int pmax) {
  LGFX_Sprite &s = *mtFace[m];
  // quadrante arancione retroilluminato, come gli strumenti vintage
  uint16_t bez = lcd.color565(34, 36, 42), face = lcd.color565(250, 165, 60), ink = lcd.color565(25, 18, 10);
  uint16_t red = lcd.color565(150, 20, 20), amb = lcd.color565(245, 215, 50), tit = lcd.color565(95, 45, 10);
  uint16_t grn = lcd.color565(20, 125, 45);
  s.fillScreen(C_BG);
  s.fillRoundRect(0, 0, MT_W, MT_H, 16, bez);
  s.fillRoundRect(8, 8, MT_W - 16, MT_H - 16, 12, face);
  s.setTextDatum(textdatum_t::middle_center);
  s.setTextColor(ink);
  s.setFont(&fonts::FreeSansBold9pt7b);
  if (m == 0) {
    // zona verde 1..2, zona gialla 2..3, zona rossa da 3 in su
    s.fillArc(MT_CX, MT_CY, MT_R + 1, MT_R - 7, mtDeg(mtSwrPos(1)), mtDeg(mtSwrPos(2)), grn);
    s.fillArc(MT_CX, MT_CY, MT_R + 1, MT_R - 7, mtDeg(mtSwrPos(2)), mtDeg(mtSwrPos(3)), amb);
    s.fillArc(MT_CX, MT_CY, MT_R + 1, MT_R - 7, mtDeg(mtSwrPos(3)), mtDeg(1), red);
    static const float MAJ[5] = {1, 1.5, 2, 3, 5};
    static const char *LBL[5] = {"1", "1.5", "2", "3", "5"};
    for (int i = 0; i < 5; i++) mtTick(s, mtSwrPos(MAJ[i]), true, LBL[i], ink);
    mtTick(s, 1, true, "inf", ink);
    static const float MIN[13] = {1.1, 1.2, 1.3, 1.4, 1.6, 1.7, 1.8, 1.9, 2.25, 2.5, 2.75, 4, 10};
    for (int i = 0; i < 13; i++) mtTick(s, mtSwrPos(MIN[i]), false, nullptr, ink);
  } else {
    int step = pmax >= 2000 ? 500 : pmax / 5, minor = step / 5;
    for (int v = 0; v <= pmax; v += minor) {
      bool mj = v % step == 0;
      String l = String(v);
      mtTick(s, (float)v / pmax, mj, mj ? l.c_str() : nullptr, ink);
    }
  }
  s.fillArc(MT_CX, MT_CY, MT_R, MT_R - 2, mtDeg(0), mtDeg(1), ink);   // linea della scala
  s.setFont(&fonts::FreeSansBold18pt7b);
  s.setTextColor(tit);
  s.drawString(m == 0 ? "SWR" : "WATTS", MT_CX, 196);
  s.setFont(&fonts::FreeSans9pt7b);
  s.drawString(m == 0 ? "ANTENNA" : (pmax >= 2000 ? "HIGH" : pmax >= 1000 ? "MID" : "LOW") + String(" POWER"), MT_CX, 226);
  // targhetta in basso (copre il perno)
  uint16_t plate = lcd.color565(30, 32, 38);
  s.fillRoundRect(8, MT_PL, MT_W - 16, MT_H - 8 - MT_PL, 12, plate);
  s.fillRect(8, MT_PL, MT_W - 16, 12, plate);
}

// punta della lancetta per la posizione f
static void mtTip(float f, int &x, int &y) {
  float a = mtDeg(f) * DEG_TO_RAD;
  x = lroundf(MT_CX + (MT_R - 4) * cosf(a)); y = lroundf(MT_CY + (MT_R - 4) * sinf(a));
}
// i tre vertici del segno di picco
static void mtPeakTri(float pk, int *px, int *py) {
  float a = mtDeg(pk > 1.04f ? 1.04f : pk) * DEG_TO_RAD, c = cosf(a), n = sinf(a), p = -n, q = c;
  float r1 = MT_R + 2, r2 = MT_R - 12;
  px[0] = lroundf(MT_CX + r2 * c); py[0] = lroundf(MT_CY + r2 * n);
  px[1] = lroundf(MT_CX + r1 * c + 6 * p); py[1] = lroundf(MT_CY + r1 * n + 6 * q);
  px[2] = lroundf(MT_CX + r1 * c - 6 * p); py[2] = lroundf(MT_CY + r1 * n - 6 * q);
}
// rettangolo occupato dalla lancetta (ombra compresa), solo la parte sopra la targhetta
static MtRect mtNeedleBox(float f) {
  int x, y; mtTip(f, x, y);
  return {min(MT_CX, x) - 5, min(MT_CY, y) - 5, max(MT_CX, x) + 9, MT_PL};
}
static MtRect mtPeakBox(float pk) {
  int px[3], py[3]; mtPeakTri(pk, px, py);
  MtRect r = {px[0], py[0], px[0], py[0]};
  for (int i = 1; i < 3; i++) { r.x0 = min(r.x0, px[i]); r.y0 = min(r.y0, py[i]); r.x1 = max(r.x1, px[i]); r.y1 = max(r.y1, py[i]); }
  r.x0 -= 2; r.y0 -= 2; r.x1 += 3; r.y1 += 3;
  return r;
}

// ridisegna il rettangolo r dello strumento m: quadrante + picco + lancetta + mozzo + testi, a pezzetti
static void mtRender(int m, MtRect r) {
  r.x0 = max(r.x0, 0); r.y0 = max(r.y0, 0); r.x1 = min(r.x1, MT_W); r.y1 = min(r.y1, MT_H);
  if (r.x0 >= r.x1 || r.y0 >= r.y1) return;
  uint16_t ink = lcd.color565(225, 0, 0), shadow = lcd.color565(195, 120, 40), plate = lcd.color565(30, 32, 38);   // lancetta rossa, ombra arancio scuro
  int tx, ty; mtTip(mtVal[m], tx, ty);
  float pk = m ? mtPkShown : 0;
  int px[3], py[3]; if (pk > 0.005f) mtPeakTri(pk, px, py);
  LGFX_Sprite &t = mtTile;
  for (int y = r.y0; y < r.y1; y += MT_TH) {
    for (int x = r.x0; x < r.x1; x += MT_TW) {
      int w = min(MT_TW, r.x1 - x), h = min(MT_TH, r.y1 - y);
      mtFace[m]->pushSprite(&t, -x, -y);   // copia solo la parte di quadrante che serve
      if (pk > 0.005f) t.fillTriangle(px[0] - x, py[0] - y, px[1] - x, py[1] - y, px[2] - x, py[2] - y, lcd.color565(20, 60, 200));   // picco: blu, a contrasto con il quadrante arancione e la lancetta rossa
      if (y < MT_PL) {
        t.setClipRect(0, 0, MT_TW, MT_PL - y);   // la lancetta sparisce sotto la targhetta
        t.drawWedgeLine(MT_CX + 4 - x, MT_CY + 4 - y, tx + 4 - x, ty + 4 - y, 2.4f, 0.6f, shadow);   // ombra
        t.drawWedgeLine(MT_CX - x, MT_CY - y, tx - x, ty - y, 2.4f, 0.6f, ink);                      // lancetta
        t.clearClipRect();
      }
      if (y + h > MT_PL - 16) {   // mozzo e testi della targhetta
        t.fillCircle(MT_CX - x, MT_PL - y, 16, plate);
        t.fillCircle(MT_CX - x, MT_PL - y, 7, lcd.color565(90, 92, 100));
        t.setTextDatum(textdatum_t::middle_center);
        t.setFont(&fonts::FreeSansBold24pt7b);
        t.setTextColor(C_TXT);
        t.drawString(mtBig[m], MT_CX - x, MT_PL + 38 - y);
        t.setFont(&fonts::FreeSans9pt7b);
        t.setTextColor(C_DIM);
        t.drawString(mtSm[m], MT_CX - x, MT_PL + 74 - y);
      }
      lcdClip(MT_X[m] + x, MT_Y + y, w, h);
      t.pushSprite(&lcd, MT_X[m] + x, MT_Y + y);
      lcdUnclip();
    }
  }
}

// pulsanti in basso (stessi tasti della pagina TAURUS): OPERATE/STANDBY, ANT, [stato], POWER, INPUT
static const int MB_N = 4, MB_Y = 418, MB_W = 140, MB_H = 56;
//static const int MB_X[MB_N] = {14, 162, 498, 646}; pozitie pulsante OPERATE/STANDBY, ANT, [stato], POWER, INPUT
static const int MB_X[MB_N] = {4, 152, 508, 656};
static const int MB_KEY[MB_N] = {13, 4, 11, 1};   // codici tasto dell'amplificatore: 13 OPERATE/STANDBY, 4 ANT, 11 POWER, 1 INPUT
static const int MS_X = 300, MS_W = 200;          // riga di stato tra ANT e POWER
static String mbSig[MB_N];
static int mbDown = -1;                   // pulsante premuto (-1 nessuno)

// pulsanti in alto, tra il titolo e la barra delle pagine: PEP/AVG e SETUP (luminosita')
static const int MH_Y = 4, MH_H = 42, MH_W = 70, MH_X[2] = {244, 320};   // finiscono a 390, prima della barra delle pagine
static String mhSig;
static int mhDown = -1;
static void mtHeadButtons(bool force) {
  String sig = String(cfgPwrAvg) + mhDown;
  if (!force && sig == mhSig) return;
  mhSig = sig;
  const char *lab[2] = {cfgPwrAvg ? "AVG" : "PEP", "SETUP"};
  for (int i = 0; i < 2; i++) {
    bool pr = mhDown == i;
    uint16_t bg = pr ? C_AMBER : i == 0 ? lcd.color565(20, 60, 140) : C_BTNB;
    ui3d::button(lcd, MH_X[i], MH_Y, MH_W, MH_H, 8, bg, C_BG, pr);
    lcd.setFont(&fonts::FreeSansBold9pt7b);
    lcd.setTextDatum(textdatum_t::middle_center);
    btnText(lab[i], MH_X[i] + MH_W / 2, ui3d::btnCY(MH_Y, MH_H, pr), pr ? C_BG : C_TXT, !pr);
  }
}
static void brightnessScreen();

static void mtButton(int i, bool force) {
  bool ok = tzLink == 2, pr = mbDown == i;
  String l; uint16_t bg = C_BTN, tc = C_TXT;
  if (i == 0) {   // mostra l'azione che farebbe il tasto, come su TAURUS
    if (ok && tz.op) { l = "STANDBY"; bg = lcd.color565(150, 95, 10); }
    else { l = "OPERATE"; bg = lcd.color565(20, 100, 50); } //else { l = "OPERATE"; bg = lcd.color565(20, 100, 50); }.
  } else if (i == 1) l = ok ? "ANT " + String(tz.ant) : String("ANT");
  else if (i == 2) l = ok ? String(tz.level == 'H' ? "PWR HIGH" : tz.level == 'M' ? "PWR MID" : "PWR LOW") : String("PWR");
  else l = ok ? "INPUT " + String(tz.input) : String("INPUT");
  if (pr) { bg = C_AMBER; tc = C_BG; }
  String sig = l + (pr ? "*" : "");
  if (!force && sig == mbSig[i]) return;
  mbSig[i] = sig;
  ui3d::button(lcd, MB_X[i], MB_Y, MB_W, MB_H, 8, bg, C_BG, pr);
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  lcd.setTextDatum(textdatum_t::middle_center);
  btnText(l, MB_X[i] + MB_W / 2, ui3d::btnCY(MB_Y, MB_H, pr), tc, !pr);
}

static void mtPress(int x, int y) {
  if (y >= MH_Y && y < MH_Y + MH_H) {
    for (int k = 0; k < 2; k++) if (x >= MH_X[k] && x < MH_X[k] + MH_W) { mhDown = k; mtHeadButtons(false); }
    return;
  }
  if (y < MB_Y || y >= MB_Y + MB_H) return;
  int i = -1;
  for (int k = 0; k < MB_N; k++) if (x >= MB_X[k] && x < MB_X[k] + MB_W) i = k;
  if (i < 0) return;
  mbDown = i;
  mtButton(i, false);
  String r;
  if (!(tzReq("KEY " + String(MB_KEY[i]), r, 1500) && r == "OK")) tzFail(r);
  tzLast = 0;   // rilegge subito lo stato
}

static void mtRelease() {
  if (mhDown >= 0) {
    int k = mhDown;
    mhDown = -1;
    if (k == 0) { cfgPwrAvg = !cfgPwrAvg; saveCfg(); mtHeadButtons(false); return; }
    brightnessScreen();
    redrawAll();
    return;
  }
  if (mbDown < 0) return;
  int i = mbDown;
  mbDown = -1;
  mtButton(i, false);
}

static void drawMeters(bool force) {
  if (mtOk == 0) {
    mtOk = 1;
    for (auto *s : {&mtFace0, &mtFace1}) {
      s->setColorDepth(16);
      s->setPsram(true);
      if (!s->createSprite(MT_W, MT_H)) mtOk = -1;
    }
    mtTile.setColorDepth(16);
    mtTile.setPsram(false);   // RAM interna: non disturba il pannello
    if (!mtTile.createSprite(MT_TW, MT_TH)) { mtTile.setPsram(true); if (!mtTile.createSprite(MT_TW, MT_TH)) mtOk = -1; }
    if (mtOk == 1) { mtFaceDraw(0, 0); mtPm = 0; }
  }
  if (force) {
    lcd.fillScreen(C_BG);
    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.setTextColor(C_AMBER);
    lcd.drawString("METER", 24, 26);
    int tx0 = 24 + lcd.textWidth("METER") + 12;   // "TAURUS" piccolo: deve finire prima di PEP (x = 244)
    lcd.setFont(&fonts::FreeSans9pt7b);
    lcd.setTextColor(C_DIM);
    lcd.drawString("TAURUS", tx0, 28);
    drawNav();
    lcd.drawFastHLine(24, 52, 752, C_GRID);
    if (mtOk < 0) {
      lcd.setFont(&fonts::FreeSans12pt7b);
      lcd.setTextColor(C_RED);
      lcd.drawString("Not enough memory for the meters", 24, 200);
    }
  }
  bool ok = tzLink == 2, tx = ok && tz.tx;
  String lv = tz.level == 'H' ? "HIGH" : tz.level == 'M' ? "MID" : "LOW";

  if (mtOk == 1) {
    int pm = mtPmax();
    bool full[2] = {force, force};
    if (pm != mtPm) { mtPm = pm; mtFaceDraw(1, pm); full[1] = true; }
    // valori di arrivo delle lancette (oltre il fondo scala la lancetta va un po' oltre, come uno strumento vero)
    float tgt[2];
    tgt[0] = tx && tz.swrAnt >= 1 ? mtSwrPos(tz.swrAnt) : 0;
    int pw = ok ? pwrRead(cfgPwrAvg, tz.pout) : 0;   // PEP o AVG, come scelto con il pulsante in alto
    tgt[1] = ok ? (float)pw / pm : 0;
    String big[2], sm[2];
    big[0] = tx && tz.swrAnt > 0 ? String(tz.swrAnt, 2) : String("-.--");
    sm[0] = tx && tz.swrAtu > 0 ? "ATU  " + String(tz.swrAtu, 2) : String(ok ? "transmit to measure" : "no data");
    big[1] = ok ? String(pw) + " W" : String("--- W");
    sm[1] = ok ? String(cfgPwrAvg ? "AVG" : "PEP") + "   peak " + String(tzPeak) + " W" : String("no data");
    float peak = ok ? (float)tzPeak / pm : 0;
    for (int m = 0; m < 2; m++) {
      float t = tgt[m] < 0 ? 0 : tgt[m] > 1.04f ? 1.04f : tgt[m];
      mtVal[m] += (t - mtVal[m]) * 0.35f;   // inerzia della lancetta
      if (fabsf(t - mtVal[m]) < 0.003f) mtVal[m] = t;
      if (full[m]) {
        mtBig[m] = big[m]; mtSm[m] = sm[m];
        if (m) mtPkShown = peak;
        mtShown[m] = mtVal[m];
        mtRender(m, {0, 0, MT_W, MT_H});
        continue;
      }
      // picco: cancella il vecchio segno e disegna il nuovo
      if (m && fabsf(peak - mtPkShown) > 0.004f) {
        MtRect a = mtPeakBox(mtPkShown);
        bool had = mtPkShown > 0.005f;
        mtPkShown = peak;
        if (had) mtRender(m, a);
        if (peak > 0.005f) mtRender(m, mtPeakBox(peak));
      }
      // lancetta: ridisegna dove era e dove va (solo se si e' mossa di almeno ~mezzo pixel in punta)
      if (fabsf(mtVal[m] - mtShown[m]) > 0.0025f) {
        MtRect a = mtNeedleBox(mtShown[m]), b = mtNeedleBox(mtVal[m]);
        mtShown[m] = mtVal[m];
        // se i due rettangoli si sovrappongono molto se ne fa uno solo
        MtRect u = {min(a.x0, b.x0), min(a.y0, b.y0), max(a.x1, b.x1), max(a.y1, b.y1)};
        long au = (long)(u.x1 - u.x0) * (u.y1 - u.y0), ab = (long)(a.x1 - a.x0) * (a.y1 - a.y0) + (long)(b.x1 - b.x0) * (b.y1 - b.y0);
        if (au <= ab) mtRender(m, u);
        else { mtRender(m, a); mtRender(m, b); }
      }
      // targhetta: solo quando cambiano i numeri
      if (big[m] != mtBig[m] || sm[m] != mtSm[m]) {
        mtBig[m] = big[m]; mtSm[m] = sm[m];
        mtRender(m, {8, MT_PL, MT_W - 8, MT_H - 8});
      }
    }
  }

  // riga di stato in basso
  String st; uint16_t sc;
  if (!ok) {
    st = tzLink == 5 ? "Connecting to the amplifier..." : tzLink == 1 ? "Amplifier not responding - is it switched on?"
       : tzLink == 3 ? "USB port busy - close SPE Expert Control" : "Amplifier bridge not reachable";
    sc = tzLink == 5 ? C_DIM : C_AMBER;
  } else {
    String b = tz.band >= 0 && tz.band < 12 ? String(TZ_BANDS[tz.band]) : String("--");
    String info = "   " + b;   // ANT e POWER sono sui pulsanti
    if (tz.alarm != 'N') { st = String("ALARM: ") + tzAlarmText(tz.alarm); sc = C_RED; }
    else if (tz.warn != 'N') { st = String(tzWarnText(tz.warn)) + info; sc = C_AMBER; }
    else if (tz.tx) { st = "ON AIR" + info; sc = C_RED; }
    else if (tz.op) { st = "OPERATE" + info; sc = lcd.color565(255, 0, 0); } //(90, 220, 120)
    else { st = "STANDBY" + info; sc = C_DIM; }
  }
  if (mbDown < 0 && millis() - toastT < 6000 && toast.length()) { st = toast; sc = C_AMBER; }   // esito dei tasti
  // testo lungo (allarmi, messaggi) con il carattere piccolo, per starci tra i pulsanti
  const lgfx::IFont *sf = st.length() > 14 ? (const lgfx::IFont *)&fonts::FreeSansBold9pt7b : (const lgfx::IFont *)&fonts::FreeSansBold12pt7b;
  clkBox(mtStSig, st, MS_X, 426, MS_W, 40, sf, 1.0f, sc, textdatum_t::middle_center, force);
  for (int i = 0; i < MB_N; i++) mtButton(i, force);
  mtHeadButtons(force);
}

// ------------------------------------------------------------------ tocco
static bool touchRaw(int &x, int &y) {
  lgfx::touch_point_t tp;
  if (lcd.getTouch(&tp, 1) > 0) { x = tp.x; y = tp.y; return true; }
  return false;
}
// aspetta che il dito sia sollevato (alcune letture di fila senza tocco)
static void waitRelease() {
  int rel = 0, tx, ty;
  while (rel < 5) { if (touchRaw(tx, ty)) rel = 0; else rel++; delay(10); }
}
// aspetta una pressione completa (pressione + rilascio) e restituisce dove e' avvenuta.
// Prima aspettiamo il rilascio della pressione precedente: altrimenti il tocco sul pulsante SETUP
// (che sta esattamente sotto CANCEL) veniva letto subito come "CANCEL" e le impostazioni si chiudevano.
static void waitTap(int &x, int &y) {
  waitRelease();
  while (!touchRaw(x, y)) delay(10);
  waitRelease();
}

// ------------------------------------------------------------------ tastiera su schermo
static bool editText(const char *title, String &val, int mode /*0 litere mici,1 mari,2 simboluri*/) {
  FullScreen fs;
  static const char *rows[3][4] = {
      {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm.-_"},
      {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM.-_"},
      {"1234567890", "!@#$%^&*()", "+=/\\?:;'\"", "<>[]{}~`|,"}};
  String s = val;
  const int kw = 72, kh = 58, g = 6, ky0 = 100;
  struct K { int x, y, w, h; int code; };  // code: carattere oppure <0 = funzione
  auto draw = [&](K *ks, int n) {
    lcd.fillScreen(C_BG);
    lcd.setFont(&fonts::FreeSansBold12pt7b);
    lcd.setTextDatum(textdatum_t::top_left);
    lcd.setTextColor(C_DIM);
    lcd.drawString(title, 12, 8);
    ui3d::well(lcd, 10, 40, 780, 48, 6, C_PANEL, C_BG);
    lcd.setTextColor(C_TXT);
    lcd.setFont(&fonts::FreeSans18pt7b);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.drawString(s + "_", 20, 64);
    lcd.setFont(&fonts::FreeSansBold12pt7b);
    lcd.setTextDatum(textdatum_t::middle_center);
    for (int i = 0; i < n; i++) {
      K &k = ks[i];
      uint16_t bg = k.code == -4 ? C_GREEN : k.code == -5 ? C_RED : C_BTN;
      ui3d::button(lcd, k.x, k.y, k.w, k.h, 6, bg, C_BG);
      String l;
      if (k.code > 0) l = String((char)k.code);
      else if (k.code == -1) l = mode == 1 ? "abc" : "ABC";
      else if (k.code == -2) l = mode == 2 ? "ABC" : "#+=";
      else if (k.code == -3) l = "<--";
      else if (k.code == -4) l = "OK";
      else if (k.code == -5) l = "X";
      else if (k.code == -6) l = "space";
      lcd.setTextColor(C_TXT);
      lcd.drawString(l, k.x + k.w / 2, k.y + k.h / 2);
    }
  };
  while (true) {
    K ks[50]; int n = 0;
    for (int r = 0; r < 4; r++) {
      const char *row = rows[mode][r];
      int len = strlen(row);
      int x0 = (800 - (len * (kw + g) - g)) / 2;
      for (int i = 0; i < len; i++) ks[n++] = {x0 + i * (kw + g), ky0 + r * (kh + g), kw, kh, (int)(uint8_t)row[i]};
    }
    int yb = ky0 + 4 * (kh + g) + 8, x = 15;
    const int fw[6] = {100, 100, 230, 110, 120, 90};
    const int fc[6] = {-1, -2, -6, -3, -4, -5};
    for (int i = 0; i < 6; i++) { ks[n++] = {x, yb, fw[i], 64, fc[i]}; x += fw[i] + 6; }
    draw(ks, n);
    bool redraw = false;
    while (!redraw) {
      int tx, ty; waitTap(tx, ty);
      for (int i = 0; i < n; i++) {
        K &k = ks[i];
        if (tx < k.x || tx >= k.x + k.w || ty < k.y || ty >= k.y + k.h) continue;
        if (k.code > 0) { if (s.length() < 40) s += (char)k.code; }
        else if (k.code == -1) mode = mode == 1 ? 0 : 1;
        else if (k.code == -2) mode = mode == 2 ? 1 : 2;
        else if (k.code == -3) { if (s.length()) s.remove(s.length() - 1); }
        else if (k.code == -6) s += ' ';
        else if (k.code == -4) { val = s; return true; }
        else if (k.code == -5) return false;
        redraw = true;
        break;
      }
    }
  }
}

static bool pickNetwork(String &ssid) {
  lcd.fillScreen(C_BG);
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  lcd.setTextDatum(textdatum_t::top_left);
  lcd.setTextColor(C_TXT);
  lcd.drawString("Scanning WiFi networks...", 20, 20);
  WiFi.disconnect();
  int n = WiFi.scanNetworks();
  if (n > 8) n = 8;
  lcd.fillScreen(C_BG);
  lcd.drawString(n > 0 ? "Choose a network:" : "No network found", 20, 12);
  for (int i = 0; i < n; i++) {
    int y = 50 + i * 50;
    ui3d::button(lcd, 20, y, 760, 44, 6, C_BTN, C_BG);
    lcd.setFont(&fonts::FreeSans12pt7b);
    lcd.setTextColor(C_TXT);
    lcd.drawString(WiFi.SSID(i) + "   (" + WiFi.RSSI(i) + " dBm)", 34, y + 10);
  }
  ui3d::button(lcd, 640, 440, 140, 36, 6, C_RED, C_BG);
  lcd.setTextColor(C_TXT);
  lcd.drawString("Back", 670, 446);
  while (true) {
    int tx, ty; waitTap(tx, ty);
    if (tx >= 640 && ty >= 440) { WiFi.scanDelete(); return false; }
    for (int i = 0; i < n; i++) {
      int y = 50 + i * 50;
      if (ty >= y && ty < y + 44) { ssid = WiFi.SSID(i); WiFi.scanDelete(); return true; }
    }
  }
}

static void wifiStart() {
  WiFi.disconnect(true);
  delay(100);
  rotDrop();
  connWait = 3000;
  if (cfgSsid.length()) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
  }
}

static void redrawAll();

static void clusterScreen();
static void settingsScreen() {
  FullScreen fs;
  String loc = cfgLoc, ssid = cfgSsid, pass = cfgPass, host = cfgHost, port = String(cfgPort);
  const char *lbl[5] = {"Locator (QTH)", "WiFi network", "WiFi password", "Computer IP", "rotctld port"};
  while (true) {
    lcd.fillScreen(C_BG);
    lcd.setFont(&fonts::FreeSansBold12pt7b);
    lcd.setTextDatum(textdatum_t::top_left);
    lcd.setTextColor(C_TXT);
    lcd.drawString("SETTINGS", 20, 14);
    String vals[5] = {fmtLoc(loc), ssid, String(pass.length() ? "********" : ""), host, port};
    for (int i = 0; i < 5; i++) {
      int y = 60 + i * 66;
      lcd.setFont(&fonts::FreeSans12pt7b);
      lcd.setTextColor(C_DIM);
      lcd.drawString(lbl[i], 20, y + 14);
      ui3d::well(lcd, 220, y, 400, 52, 6, C_PANEL, C_BG);
      lcd.setTextColor(C_TXT);
      lcd.drawString(vals[i], 234, y + 14);
    }
    ui3d::button(lcd, 636, 126, 150, 52, 6, C_BTN, C_BG);
    lcd.setTextColor(C_TXT);
    lcd.setFont(&fonts::FreeSansBold9pt7b);
    lcd.setTextDatum(textdatum_t::middle_center);
    lcd.drawString("SCAN WIFI", 711, 152);
    ui3d::button(lcd, 636, 258, 150, 52, 6, C_BTNB, C_BG);
    lcd.drawString("DX CLUSTER", 711, 284);
    ui3d::button(lcd, 400, 404, 180, 60, 8, C_GREEN, C_BG);
    lcd.drawString("SAVE", 490, 434);
    ui3d::button(lcd, 600, 404, 180, 60, 8, C_RED, C_BG);
    lcd.drawString("CANCEL", 690, 434);
    lcd.setTextDatum(textdatum_t::top_left);
    lcd.setFont(&fonts::Font2);
    lcd.setTextColor(C_DIM);
    lcd.drawString("Locator: 4, 6 or 8 characters (e.g. JN72IB).", 20, 400);
    lcd.drawString("On the PC: run gs232_bridge.py (port 4533).", 20, 420);
    lcd.drawString("IU6CWS station panel  v2.1", 20, 448);

    int tx, ty; waitTap(tx, ty);
    if (tx >= 636 && tx < 786 && ty >= 126 && ty < 178) { pickNetwork(ssid); continue; }
    if (tx >= 636 && tx < 786 && ty >= 258 && ty < 310) { clusterScreen(); continue; }
    if (ty >= 404 && ty < 464 && tx >= 600) return;
    if (ty >= 404 && ty < 464 && tx >= 400 && tx < 580) {
      double la, lo;
      if (!locToLL(loc, la, lo)) {
        ui3d::button(lcd, 150, 180, 500, 100, 10, C_RED, C_BG);
        lcd.setFont(&fonts::FreeSansBold12pt7b);
        lcd.setTextColor(C_TXT);
        lcd.setTextDatum(textdatum_t::middle_center);
        lcd.drawString("Invalid locator: " + loc, 400, 230);
        delay(2000);
        continue;
      }
      bool netChanged = ssid != cfgSsid || pass != cfgPass || host != cfgHost || port.toInt() != cfgPort;
      cfgLoc = loc; cfgLoc.toUpperCase(); cfgSsid = ssid; cfgPass = pass; cfgHost = host;
      cfgPort = port.toInt() > 0 ? port.toInt() : 4533;
      saveCfg();
      setCenter(la, lo);
      tgtBear = NAN; tgtPfx = ""; tgtX = -1;
      mapFull = true;
      renderMap();
      if (netChanged) wifiStart();
      return;
    }
    for (int i = 0; i < 5; i++) {
      int y = 60 + i * 66;
      if (tx >= 220 && tx < 620 && ty >= y && ty < y + 52) {
        if (i == 0) editText("Locator (e.g. JN72IB)", loc, 1);
        if (i == 1) editText("WiFi network name", ssid, 0);
        if (i == 2) editText("WiFi password", pass, 0);
        if (i == 3) editText("IP of the computer running the rotator bridge", host, 2);
        if (i == 4) editText("rotctld port (usually 4533)", port, 2);
      }
    }
  }
}

// ------------------------------------------------------------------ nodo del DX cluster
// Il nodo (indirizzo e porta telnet) lo usa dx_cluster.py sul Mac: lo chiediamo e lo cambiamo con NODE.
static void clusterScreen() {
  FullScreen fs;
  String host, port, state = "asking the Mac...";
  bool known = false, full = true;
  auto ask = [&]() {
    String r = cxAsk("NODE");
    String p[4];
    if (r.startsWith("NODE|") && cxSplit(r.substring(5), p, 3)) {
      host = p[0]; port = p[1]; state = p[2]; known = true;
    } else {
      state = r.length() ? "old dx_cluster.py on the Mac: update it (mac/Install.command)"
                         : "cluster script not reachable on " + cfgHost + ":" + String(CX_PORT);
    }
  };
  ask();
  while (true) {
    if (full) {
      full = false;
      lcd.fillScreen(C_BG);
      lcd.setFont(&fonts::FreeSansBold12pt7b);
      lcd.setTextDatum(textdatum_t::top_left);
      lcd.setTextColor(C_TXT);
      lcd.drawString("DX CLUSTER NODE", 20, 14);
      const char *lb[2] = {"Node address", "Telnet port"};
      String vv[2] = {host, port};
      for (int i = 0; i < 2; i++) {
        int y = 70 + i * 70;
        lcd.setFont(&fonts::FreeSans12pt7b);
        lcd.setTextColor(C_DIM);
        lcd.drawString(lb[i], 20, y + 14);
        ui3d::well(lcd, 220, y, 560, 52, 6, C_PANEL, C_BG);
        lcd.setTextColor(C_TXT);
        lcd.drawString(vv[i], 234, y + 14);
      }
      lcd.setFont(&fonts::FreeSans12pt7b);
      lcd.setTextColor(C_DIM);
      lcd.drawString("Status", 20, 234);
      uint16_t sc = state == "connected" ? lcd.color565(90, 220, 120) : state == "connecting" || state == "starting" ? C_AMBER : C_RED;
      lcd.setFont(&fonts::FreeSansBold12pt7b);
      lcd.setTextColor(sc);
      lcd.drawString(state.substring(0, 44), 220, 234);
      lcd.setFont(&fonts::Font2);
      lcd.setTextColor(C_DIM);
      lcd.drawString("Any telnet DX cluster node (DXSpider, AR-Cluster, CC Cluster...). The login is your call + \"-2\".", 20, 290);
      lcd.drawString("SAVE: dx_cluster.py on the Mac connects to the new node and remembers it.", 20, 310);
      lcd.setFont(&fonts::FreeSansBold9pt7b);
      lcd.setTextDatum(textdatum_t::middle_center);
      lcd.setTextColor(C_TXT);
      ui3d::button(lcd, 20, 404, 180, 60, 8, C_BTN, C_BG);
      lcd.drawString("REFRESH", 110, 434);
      ui3d::button(lcd, 400, 404, 180, 60, 8, known ? C_GREEN : C_BTN, C_BG);
      lcd.drawString("SAVE", 490, 434);
      ui3d::button(lcd, 600, 404, 180, 60, 8, C_RED, C_BG);
      lcd.drawString("BACK", 690, 434);
    }
    int tx, ty; waitTap(tx, ty);
    if (ty >= 404 && ty < 464) {
      if (tx >= 600) return;
      if (tx >= 20 && tx < 200) { state = "asking the Mac..."; ask(); full = true; continue; }
      if (tx >= 400 && tx < 580 && known) {
        int pn = port.toInt();
        host.trim();
        if (!host.length() || pn <= 0 || pn > 65535) { state = "address or port not valid"; full = true; continue; }
        String r = cxAsk("NODE " + host + " " + String(pn));
        if (r == "OK") {
          delay(2500);    // il tempo di collegarsi al nodo nuovo
          ask();
          if (state == "connecting") { delay(2500); ask(); }
          say("DX cluster: " + host + ":" + String(pn));
        } else state = r.startsWith("ERR|") ? r.substring(4) : r.length() ? r : String("no reply from the Mac");
        full = true;
        continue;
      }
    }
    if (tx >= 220 && tx < 780 && ty >= 70 && ty < 122 && known) { editText("DX cluster node address (e.g. dxc.example.net)", host, 0); full = true; }
    if (tx >= 220 && tx < 780 && ty >= 140 && ty < 192 && known) { editText("DX cluster telnet port (e.g. 7000, 7300, 8000, 23)", port, 2); full = true; }
  }
}

// ------------------------------------------------------------------ bande tracciate
static void bandBtn(int i, bool on) {
  int x = 26 + (i % 5) * 152, y = 70 + (i / 5) * 82;
  ui3d::button(lcd, x, y, 140, 70, 8, on ? C_GREEN : C_BTN, C_BG);
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.setTextColor(on ? C_TXT : C_DIM);
  lcd.drawString(BANDN[i], x + 70, y + 35);
}

// scelta delle bande da tracciare: valgono per l'elenco spot e per gli avvisi "NEW DXCC"
static void bandsScreen() {
  FullScreen fs;
  uint32_t m = cfgBands;
  lcd.fillScreen(C_BG);
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  lcd.setTextDatum(textdatum_t::top_left);
  lcd.setTextColor(C_TXT);
  lcd.drawString("TRACKED BANDS", 20, 14);
  for (int i = 0; i < NB; i++) bandBtn(i, (m >> i) & 1);
  lcd.setFont(&fonts::Font2);
  lcd.setTextColor(C_DIM);
  lcd.drawString("Green = tracked. The spot list and the NEW DXCC alerts use only these bands.", 20, 322);
  lcd.drawString("Tap a band to turn it on or off, then SAVE.", 20, 342);
  lcd.setFont(&fonts::FreeSansBold9pt7b);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.setTextColor(C_TXT);
  ui3d::button(lcd, 20, 404, 150, 60, 8, C_BTN, C_BG);
  lcd.drawString("ALL", 95, 434);
  ui3d::button(lcd, 182, 404, 150, 60, 8, C_BTN, C_BG);
  lcd.drawString("NONE", 257, 434);
  ui3d::button(lcd, 400, 404, 180, 60, 8, C_GREEN, C_BG);
  lcd.drawString("SAVE", 490, 434);
  ui3d::button(lcd, 600, 404, 180, 60, 8, C_RED, C_BG);
  lcd.drawString("CANCEL", 690, 434);
  while (true) {
    int tx, ty; waitTap(tx, ty);
    for (int i = 0; i < NB; i++) {
      int x = 26 + (i % 5) * 152, y = 70 + (i / 5) * 82;
      if (tx >= x && tx < x + 140 && ty >= y && ty < y + 70) { m ^= (1u << i); bandBtn(i, (m >> i) & 1); }
    }
    if (ty >= 404 && ty < 464) {
      if (tx >= 20 && tx < 170) { m = 0x3FFF; for (int i = 0; i < NB; i++) bandBtn(i, true); }
      else if (tx >= 182 && tx < 332) { m = 0; for (int i = 0; i < NB; i++) bandBtn(i, false); }
      else if (tx >= 400 && tx < 580) { cfgBands = m; saveCfg(); return; }
      else if (tx >= 600 && tx < 780) return;
    }
  }
}

// ------------------------------------------------------------------ commutatore d'antenna (pagina ANT)
// Il commutatore (TTGO T-Display, progetto Antenna_Switch_IU6CWS) tiene nomi, tabella delle bande e antenna attiva:
// il display li legge con  GET /api/status?fmt=txt  e manda i comandi con /api/select, /api/mode, /api/map, /api/name.
// In AUTO l'antenna la sceglie il commutatore stesso dalla frequenza che MacLoggerDX trasmette in rete.
// Quando l'amplificatore TAURUS e' in ON AIR il display lo segnala al commutatore (/api/tx), che non commuta in trasmissione.
static const int ANT_N = 5, ANT_NB = 11;   // 5 antenne, bande da 160M a 6M (i primi 11 nomi di BANDN)
struct AntState { int ant, autoM, pending, tx, band; uint32_t freq; String radio; String name[ANT_N]; uint8_t map[ANT_NB];
  int src = -1, rigPort = 4532, rigLink = 0; String rigHost; };   // src: 0 messaggi UDP N1MM, 1 rigctld, -1 commutatore da aggiornare
static AntState antStart() { AntState a; a.ant = a.autoM = 1; a.pending = a.tx = 0; a.band = -1; a.freq = 0; memset(a.map, 0, sizeof a.map); return a; }
static AntState an = antStart();
static uint8_t antLink = 5;        // 0 commutatore non raggiungibile, 2 collegato, 5 non ancora interrogato
static bool antSeen = false;       // il commutatore ha risposto almeno una volta da quando il display e' acceso
static uint32_t antOkAt = 0, antNext = 0, antWait = 3000;
static String antHdrSig, antFrqSig, antTileSig[ANT_N], antBandSig[ANT_NB], antModeSig, antMsgSig;
static int antHold = -1;           // tessera antenna tenuta premuta (tenuta 1,5 s = rinomina)
static uint32_t antHoldT = 0;
static bool antHoldDone = false;
static const uint32_t ANT_HOLD_MS = 1500;
// geometria
static const int AT_Y = 64, AT_W = 144, AT_H = 150, AT_DX = 152;          // tessere antenne
static const int AM_Y = 226, AM_H = 56, AM_W = 180;                       // AUTO / MANUAL
static const int AB_Y = 318, AB_H = 66, AB_W = 62, AB_DX = 68;            // tabella bande
static const int AS_X = 24, AS_Y = 400, AS_W = 150, AS_H = 52;            // SETUP

static int antTileX(int i) { return 24 + i * AT_DX; }
static int antBandX(int i) { return 24 + i * AB_DX; }

static String urlEnc(const String &s) {
  String o;
  const char *hex = "0123456789ABCDEF";
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isalnum((uint8_t)c) || c == '-' || c == '_' || c == '.') o += c;
    else { o += '%'; o += hex[(c >> 4) & 15]; o += hex[c & 15]; }
  }
  return o;
}

// GET al commutatore; restituisce il codice HTTP (0 = nessuna risposta) e il testo della risposta.
// Tempi brevi: il commutatore e' nella rete di casa; se non risponde si riprova sempre piu' di rado.
static int antHttp(const String &path, String &body) {
  body = "";
  if (WiFi.status() != WL_CONNECTED) return 0;
  WiFiClient c;
  if (!c.connect(cfgAntIp.c_str(), 80, 600)) return 0;
  c.setNoDelay(true);
  c.print("GET " + path + " HTTP/1.0\r\nHost: " + cfgAntIp + "\r\nConnection: close\r\n\r\n");
  String r;
  r.reserve(512);
  uint32_t t = millis();
  while (millis() - t < 1000) {
    while (c.available()) r += (char)c.read();
    if (!c.connected() && !c.available()) break;
    delay(1);
  }
  c.stop();
  int code = r.startsWith("HTTP/") ? r.substring(r.indexOf(' ') + 1).toInt() : 0;
  int p = r.indexOf("\r\n\r\n");
  if (p >= 0) body = r.substring(p + 4);
  return code;
}

static bool antParse(const String &b) {
  if (b.indexOf("end=1") < 0) return false;
  int s = 0;
  while (s < (int)b.length()) {
    int e = b.indexOf('\n', s);
    if (e < 0) e = b.length();
    String l = b.substring(s, e);
    s = e + 1;
    int q = l.indexOf('=');
    if (q < 1) continue;
    String k = l.substring(0, q), v = l.substring(q + 1);
    if (k == "ant") an.ant = v.toInt();
    else if (k == "auto") an.autoM = v.toInt();
    else if (k == "pending") an.pending = v.toInt();
    else if (k == "tx") an.tx = v.toInt();
    else if (k == "freq") an.freq = strtoul(v.c_str(), nullptr, 10);
    else if (k == "band") an.band = v.toInt();
    else if (k == "radio") an.radio = v;
    else if (k == "fsrc") an.src = v.toInt();
    else if (k == "righ") an.rigHost = v;
    else if (k == "rigp") an.rigPort = v.toInt();
    else if (k == "rigl") an.rigLink = v.toInt();
    else if (k.length() == 2 && k[0] == 'n' && k[1] >= '1' && k[1] <= '5') an.name[k[1] - '1'] = v;
    else if (k == "map") {
      int i = 0, a = 0;
      while (i < ANT_NB && a <= (int)v.length()) {
        int z = v.indexOf(',', a);
        if (z < 0) z = v.length();
        an.map[i++] = (uint8_t)v.substring(a, z).toInt();
        a = z + 1;
      }
    }
  }
  return true;
}

// invia un comando (o la sola lettura) e aggiorna lo stato; restituisce il codice HTTP
static int antCmd(const String &path) {
  String b;
  int code = antHttp(path + (path.indexOf('?') >= 0 ? "&" : "?") + "fmt=txt", b);
  if (code && antParse(b)) {
    antLink = 2; antOkAt = millis(); antWait = 3000; antSeen = true;
  } else {
    antLink = 0;
    antWait = antWait * 2 > 30000 ? 30000 : antWait * 2;
    antNext = millis() + antWait;
    code = 0;
  }
  return code;
}

static void antPoll() { antCmd("/api/status"); }

static void antSelect(int n) {
  if (tzFresh() && tz.tx) { String b; antHttp("/api/tx?on=1", b); }   // prima avvisa che l'amplificatore e' in aria
  int code = antCmd("/api/select?ant=" + String(n));
  if (!code) say("Antenna switch not responding");
  else if (code == 409) say("On air: ANTENNA " + String(n) + " after TX");
}

static void antSetName(int n, String v) {
  v.trim();
  if (!antCmd("/api/name?n=" + String(n) + "&v=" + urlEnc(v))) say("Antenna switch not responding");
}

// in sottofondo: il commutatore sa quando l'amplificatore trasmette (TAURUS > MORE > MONITOR deve essere ON)
static void antTxTick(uint32_t now) {
  static bool sentOn = false;
  static uint32_t lastSend = 0;
  // finche' il commutatore non ha mai risposto lo cerchiamo una volta al minuto (al massimo 5 volte):
  // se non c'e' (o non e' acceso) il display non perde tempo in tentativi di connessione
  static uint32_t lastProbe = 0;
  static uint8_t probes = 0;
  if (!antSeen) {
    if (probes < 5 && WiFi.status() == WL_CONNECTED && now > 15000 && (lastProbe == 0 || now - lastProbe >= 60000)) {
      lastProbe = now; probes++;
      antPoll();
    }
    return;
  }
  bool want = tzFresh() && tz.tx;
  if (!want && !sentOn) return;
  if (antLink == 0 && now < antNext) return;    // commutatore spento o non raggiungibile: non blocchiamo il display
  if (want && now - lastSend < 1000) return;
  String b;
  lastSend = now;
  if (antHttp(String("/api/tx?on=") + (want ? "1" : "0"), b)) sentOn = want;
  else { antLink = 0; antWait = antWait * 2 > 30000 ? 30000 : antWait * 2; antNext = now + antWait; }
}

// Tessera antenna: pulsante 3D con il disegno dell'antenna sullo sfondo (scelto dal nome: YAGI / LZA,
// VERTICAL, DIPOLE, INV V, WINDOM / OCF, QUAD / LOOP, END FED / LONG WIRE, LOG), numero nella pastiglia
// in alto a sinistra, nome e bande sotto. Si disegna in uno sprite e si manda allo schermo in un colpo.
static LGFX_Sprite antSpr(&lcd);
static m3d::Canvas cvAnt;
static void antTile(int i, bool pressed, bool force) {
  bool on = antLink == 2 && an.ant == i + 1, wait = antLink == 2 && an.pending == i + 1;
  String bands;
  for (int b = 0; b < ANT_NB; b++) if (an.map[b] == i + 1) { if (bands.length()) bands += ' '; bands += String(BANDN[b]).substring(0, String(BANDN[b]).length() - 1); }
  String sig = String(on) + wait + pressed + an.name[i] + "|" + bands + antLink;
  if (!force && sig == antTileSig[i]) return;
  antTileSig[i] = sig;
  int x = antTileX(i);
  if (!antSpr.getBuffer()) {
    antSpr.setColorDepth(16);
    antSpr.setPsram(true);
    antSpr.createSprite(AT_W, AT_H);
    cvAnt = cvMap; cvAnt.p = (uint16_t *)antSpr.getBuffer(); cvAnt.w = AT_W; cvAnt.h = AT_H; cvAnt.clipAll();
  }
  if (!antSpr.getBuffer()) return;
  LGFX_Sprite &s = antSpr;
  int oy = pressed ? 2 : 0;   // premuta: il corpo scende di 2 punti
  ui3d::button(s, 0, 0, AT_W, AT_H, 12, on ? C_GREEN : C_BTN, C_BG, pressed);
  if (wait) { s.drawRoundRect(0, oy, AT_W, AT_H - 3, 12, C_AMBER); s.drawRoundRect(1, oy + 1, AT_W - 2, AT_H - 5, 11, C_AMBER); s.drawRoundRect(2, oy + 2, AT_W - 4, AT_H - 7, 10, C_AMBER); }
  // disegno dell'antenna (sfondo della tessera)
  ui3d::Ant t = ui3d::antType(an.name[i].c_str());
  cvAnt.clip(4, 4 + oy, AT_W - 5, AT_H - 8 + oy);
  if (on) ui3d::antIcon(cvAnt, t, 34, 16 + oy, 98, 68, 215, 255, 225, 0.62f);
  else ui3d::antIcon(cvAnt, t, 34, 16 + oy, 98, 68, 160, 195, 240, antLink == 2 ? 0.55f : 0.30f);
  // numero nella pastiglia
  m3d::disc(cvAnt, 22.5f, 22.5f + oy, 15, 0, 0, 0, 0.38f);
  m3d::ring(cvAnt, 22.5f, 22.5f + oy, 15, 1.4f, 255, 255, 255, 0.28f);
  s.setTextDatum(textdatum_t::middle_center);
  s.setFont(&fonts::FreeSansBold18pt7b);
  s.setTextColor(antLink == 2 ? C_TXT : C_DIM);
  s.drawString(String(i + 1), 23, 23 + oy);
  // nome
  s.setFont(&fonts::FreeSansBold12pt7b);
  String nm = an.name[i].length() ? an.name[i] : String("---");
  if (s.textWidth(nm) > AT_W - 10) s.setFont(&fonts::FreeSansBold9pt7b);
  while (nm.length() > 1 && s.textWidth(nm) > AT_W - 10) nm.remove(nm.length() - 1);
  s.setTextColor(lcd.color565(0, 0, 0)); s.drawString(nm, AT_W / 2 + 1, 106 + oy);
  s.setTextColor(antLink == 2 ? C_TXT : C_DIM); s.drawString(nm, AT_W / 2, 105 + oy);
  // bande
  s.setFont(&fonts::Font2);
  s.setTextColor(on ? C_TXT : C_DIM);
  while (bands.length() > 1 && s.textWidth(bands) > AT_W - 8) bands.remove(bands.length() - 1);
  s.drawString(bands, AT_W / 2, 130 + oy);
  lcdClip(x, AT_Y, AT_W, AT_H);
  s.pushSprite(&lcd, x, AT_Y);
  lcdUnclip();
}

static void antModeBtns(bool force) {
  String sig = String(antLink) + an.autoM;
  if (!force && sig == antModeSig) return;
  antModeSig = sig;
  for (int k = 0; k < 2; k++) {
    bool sel = antLink == 2 && (k == 0 ? an.autoM : !an.autoM);
    int x = 24 + k * (AM_W + 8);
    ui3d::button(lcd, x, AM_Y, AM_W, AM_H, 10, sel ? C_AMBER : C_BTN, C_BG);
    lcd.setFont(&fonts::FreeSansBold12pt7b);
    lcd.setTextDatum(textdatum_t::middle_center);
    btnText(k == 0 ? "AUTO" : "MANUAL", x + AM_W / 2, ui3d::btnCY(AM_Y, AM_H, false), sel ? C_BG : C_TXT, !sel);
  }
}

static void antBandBtn(int i, bool force) {
  bool cur = antLink == 2 && an.band == i;
  String sig = String(cur) + an.map[i] + antLink;
  if (!force && sig == antBandSig[i]) return;
  antBandSig[i] = sig;
  int x = antBandX(i);
  if (an.map[i]) ui3d::button(lcd, x, AB_Y, AB_W, AB_H, 8, C_BTNB, C_BG);   // banda con antenna: in rilievo
  else ui3d::well(lcd, x, AB_Y, AB_W, AB_H, 8, C_PANEL, C_BG);             // senza antenna: incassata
  if (cur) { lcd.drawRoundRect(x, AB_Y, AB_W, AB_H - 3, 8, C_AMBER); lcd.drawRoundRect(x + 1, AB_Y + 1, AB_W - 2, AB_H - 5, 7, C_AMBER); }
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.setFont(&fonts::FreeSansBold9pt7b);
  lcd.setTextColor(cur ? C_AMBER : C_DIM);
  lcd.drawString(BANDN[i], x + AB_W / 2, AB_Y + 18);
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  lcd.setTextColor(an.map[i] ? C_TXT : C_DIM);
  lcd.drawString(an.map[i] ? String(an.map[i]) : String("-"), x + AB_W / 2, AB_Y + 46);
}

static void drawAnt(bool force) {
  if (force) {
    lcd.fillScreen(C_BG);
    lcd.setFont(&fonts::FreeSansBold18pt7b);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.setTextColor(C_AMBER);
    lcd.drawString("ANTENNA", 24, 26);
    drawNav();
    lcd.drawFastHLine(24, 52, 752, C_GRID);
    lcd.setFont(&fonts::FreeSans9pt7b);
    lcd.setTextColor(C_DIM);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.drawString("AUTO: antenna for each band  (tap a band to change it)", 24, 302);
    ui3d::button(lcd, AS_X, AS_Y, AS_W, AS_H, 10, C_BTNB, C_BG);
    lcd.setFont(&fonts::FreeSansBold12pt7b);
    lcd.setTextDatum(textdatum_t::middle_center);
    lcd.setTextColor(C_TXT);
    lcd.drawString("SETUP", AS_X + AS_W / 2, AS_Y + AS_H / 2);
    antModeSig = antHdrSig = antFrqSig = antMsgSig = "";
  }
  // intestazione: stato del collegamento, trasmissione, modo
  String hs; uint16_t hc;
  if (antLink == 5) { hs = "CONNECTING"; hc = C_AMBER; }
  else if (antLink != 2) { hs = "NO LINK"; hc = C_RED; }
  else if (an.tx) { hs = "ON AIR"; hc = C_RED; }
  else if (an.autoM) { hs = "AUTO"; hc = lcd.color565(90, 220, 120); }
  else { hs = "MANUAL"; hc = C_AMBER; }
  clkBox(antHdrSig, hs, 210, 6, NAV_X0 - 6 - 210, 40, &fonts::FreeSansBold18pt7b, 1.0f, hc, textdatum_t::middle_left, force);

  for (int i = 0; i < ANT_N; i++) antTile(i, antHold == i && !antHoldDone, force);
  antModeBtns(force);
  // frequenza ricevuta dal commutatore (da MacLoggerDX)
  String f;
  if (antLink != 2) f = "";
  else if (!an.freq) f = "no frequency";
  else {
    char b[24];
    snprintf(b, sizeof(b), "%lu.%03lu MHz", (unsigned long)(an.freq / 1000000UL), (unsigned long)((an.freq / 1000UL) % 1000UL));
    f = b;
    if (an.band >= 0 && an.band < ANT_NB) f += String("   ") + BANDN[an.band];
  }
  clkBox(antFrqSig, f, 404, AM_Y, 372, AM_H, &fonts::FreeSans18pt7b, 1.0f, an.freq ? C_BEAM : C_DIM, textdatum_t::middle_right, force);
  for (int i = 0; i < ANT_NB; i++) antBandBtn(i, force);
  // riga in basso: messaggio, nome della radio o suggerimento
  String m; uint16_t mc = C_DIM;
  if (toast.length() && millis() - toastT < 6000) { m = toast; mc = C_TXT; }
  else if (antLink == 0) { m = "Switch " + cfgAntIp + " not responding - check SETUP"; mc = C_RED; }
  else if (antLink == 2 && an.pending) { m = "On air: ANTENNA " + String(an.pending) + " after TX"; mc = C_AMBER; }
  else if (antLink == 2 && an.radio.length()) m = an.radio + "  -  hold an antenna 1.5 s to rename it";
  else m = "Hold an antenna 1.5 s to rename it";
  clkBox(antMsgSig, m, 190, AS_Y + 8, 586, 36, &fonts::FreeSans12pt7b, 1.0f, mc, textdatum_t::middle_left, force);
}

// SETUP della pagina ANT: indirizzo del commutatore e nomi delle 5 antenne
// SETUP della pagina METER: luminosita' del display (vale per tutte le pagine)
static void brightnessScreen() {
  FullScreen fs;
  int old = cfgBright, v = cfgBright;
  static const int PR[5] = {10, 25, 50, 75, 100};
  bool full = true;
  while (true) {
    if (full) {
      full = false;
      lcd.fillScreen(C_BG);
      lcd.setFont(&fonts::FreeSansBold18pt7b);
      lcd.setTextDatum(textdatum_t::middle_left);
      lcd.setTextColor(C_AMBER);
      lcd.drawString("SETUP", 24, 30);
      lcd.setFont(&fonts::FreeSans12pt7b);
      lcd.setTextColor(C_DIM);
      lcd.drawString("Display brightness - all pages", 150, 32);
      lcd.drawFastHLine(24, 60, 752, C_GRID);
      lcd.setFont(&fonts::FreeSansBold24pt7b);
      lcd.setTextDatum(textdatum_t::middle_center);
      for (int k = 0; k < 2; k++) {
        int x = k ? 660 : 24;
        ui3d::button(lcd, x, 90, 116, 100, 12, C_BTN, C_BG);
        lcd.setTextColor(C_TXT);
        lcd.drawString(k ? "+" : "-", x + 58, 138);
      }
      lcd.setFont(&fonts::FreeSansBold12pt7b);
      for (int i = 0; i < 5; i++) {
        int x = 24 + i * 152;
        ui3d::button(lcd, x, 250, 144, 64, 10, C_BTN, C_BG);
        lcd.setTextColor(C_TXT);
        lcd.drawString(String(PR[i]) + " %", x + 72, 282);
      }
      ui3d::button(lcd, 440, 404, 160, 60, 8, C_GREEN, C_BG);
      ui3d::button(lcd, 616, 404, 160, 60, 8, C_RED, C_BG);
      lcd.drawString("SAVE", 520, 434);
      lcd.drawString("CANCEL", 696, 434);
      lcd.setFont(&fonts::Font2);
      lcd.setTextDatum(textdatum_t::top_left);
      lcd.setTextColor(C_DIM);
      lcd.drawString("Needs a board change: R114 removed and pad P1", 24, 404);
      lcd.drawString("wired to Sensor AD (GPIO6) - see LEGGIMI.", 24, 424);
      lcd.drawString("Without it the backlight stays at 100 %.", 24, 444);
    }
    // valore e barra
    lcd.fillRect(150, 90, 500, 140, C_BG);
    lcd.setFont(&fonts::FreeSansBold24pt7b);
    lcd.setTextDatum(textdatum_t::middle_center);
    lcd.setTextColor(C_BEAM);
    lcd.drawString(String(v) + " %", 400, 126);
    ui3d::well(lcd, 160, 190, 480, 26, 6, C_PANEL, C_BG);
    lcd.fillRoundRect(162, 192, 476 * v / 100, 22, 5, C_AMBER);
    blSet(v);   // si vede subito
    int tx, ty; waitTap(tx, ty);
    if (ty >= 404 && ty < 464 && tx >= 616) { cfgBright = old; blSet(old); return; }
    if (ty >= 404 && ty < 464 && tx >= 440 && tx < 600) { cfgBright = v; saveCfg(); say("Brightness " + String(v) + " %"); return; }
    if (ty >= 90 && ty < 190 && tx < 140) v = max(5, v - 5);
    if (ty >= 90 && ty < 190 && tx >= 660) v = min(100, v + 5);
    if (ty >= 180 && ty < 226 && tx >= 160 && tx < 640) v = constrain((tx - 160) * 100 / 480, 5, 100);
    if (ty >= 250 && ty < 314) for (int i = 0; i < 5; i++) if (tx >= 24 + i * 152 && tx < 168 + i * 152) v = PR[i];
  }
}

// riga di stato del SETUP: collegamento e frequenza che il commutatore sta ricevendo
static void antSetupStatus(const String &err) {
  String l1, l2;
  uint16_t c1 = C_TXT, c2 = C_TXT;
  if (antLink != 2) { l1 = "Switch not connected"; c1 = C_RED; }
  else l1 = "Switch connected";
  if (err.length()) { l2 = err; c2 = C_RED; }
  else if (antLink == 2) {
    if (an.freq) l2 = "Frequency: " + String(an.freq / 1e6, 3) + " MHz" + (an.band >= 0 && an.band < ANT_NB ? String("  ") + BANDN[an.band] : String(""));
    else { l2 = an.src == 1 && !an.rigLink ? "rigctld not responding" : "No frequency received"; c2 = C_AMBER; }
  }
  lcd.fillRect(16, 404, 376, 64, C_BG);
  lcd.setTextDatum(textdatum_t::top_left);
  lcd.setFont(&fonts::FreeSans9pt7b);
  lcd.setTextColor(c1); lcd.drawString(l1, 20, 410);
  lcd.setTextColor(c2); lcd.drawString(l2, 20, 438);
}

static void antSetupScreen() {
  FullScreen fs;
  static const int Y0 = 46, DY = 44, H = 38;
  String ip = cfgAntIp, nm[ANT_N], host, port, err;
  bool edited[ANT_N] = {}, srcEdited = false;   // si manda solo cio' che e' cambiato qui: con NO LINK i valori letti sono vuoti
  int src = 0;
  auto leggi = [&]() {     // valori del commutatore, senza toccare quelli modificati
    for (int i = 0; i < ANT_N; i++) if (!edited[i]) nm[i] = an.name[i];
    if (!srcEdited) { src = an.src == 1 ? 1 : 0; host = an.rigHost; port = String(an.rigPort); }
  };
  leggi();
  while (true) {
    lcd.fillScreen(C_BG);
    lcd.setFont(&fonts::FreeSansBold12pt7b);
    lcd.setTextDatum(textdatum_t::top_left);
    lcd.setTextColor(C_TXT);
    lcd.drawString("ANTENNA SWITCH SETUP", 20, 12);
    lcd.setFont(&fonts::FreeSans12pt7b);
    for (int i = 0; i < 8; i++) {
      int y = Y0 + i * DY;
      lcd.setTextColor(C_DIM);
      lcd.drawString(i == 0 ? String("Switch IP") : i <= ANT_N ? "Antenna " + String(i) : i == 6 ? String("Frequency from") : String("rigctld IP / port"), 20, y + 8);
      if (i == 6) ui3d::button(lcd, 220, y, 400, H, 6, C_BTN, C_BG);
      else ui3d::well(lcd, 220, y, i == 7 ? 270 : 400, H, 6, C_PANEL, C_BG);
      if (i == 7) ui3d::well(lcd, 500, y, 120, H, 6, C_PANEL, C_BG);
      lcd.setTextColor(i == 7 && !src ? C_DIM : C_TXT);
      if (i == 7) { lcd.drawString(host.length() ? host : String("---"), 234, y + 8); lcd.drawString(port, 514, y + 8); }
      else lcd.drawString(i == 0 ? ip : i <= ANT_N ? nm[i - 1] : an.src < 0 && antLink == 2 ? String("update the switch first") : src ? String("rigctld (Hamlib)") : String("N1MM UDP, port 12060"), 234, y + 8);
    }
    lcd.setFont(&fonts::FreeSansBold9pt7b);
    lcd.setTextColor(C_TXT);
    lcd.setTextDatum(textdatum_t::middle_center);
    ui3d::button(lcd, 400, 404, 180, 60, 8, C_GREEN, C_BG);
    lcd.drawString("SAVE", 490, 434);
    ui3d::button(lcd, 600, 404, 180, 60, 8, C_RED, C_BG);
    lcd.drawString("CANCEL", 690, 434);
    antSetupStatus(err);

    // attende il tocco; intanto aggiorna la frequenza ricevuta ogni 2 s
    int tx, ty;
    bool ridisegna = false;
    waitRelease();
    uint32_t t = millis();
    while (!touchRaw(tx, ty)) {
      if (millis() - t > 2000) {
        uint8_t prima = antLink;
        int primaSrc = an.src;
        antPoll();
        t = millis();
        if (antLink != prima || an.src != primaSrc) { leggi(); ridisegna = true; break; }
        antSetupStatus(err);
      }
      delay(10);
    }
    if (ridisegna) continue;
    waitRelease();
    err = "";
    if (ty >= 404 && ty < 464 && tx >= 600) return;
    if (ty >= 404 && ty < 464 && tx >= 400 && tx < 580) {
      ip.trim(); host.trim();
      int p = port.toInt();
      if (srcEdited && src && !host.length()) { err = "Enter the rigctld IP address"; continue; }
      if (srcEdited && (p < 1 || p > 65535)) { err = "Port: 1 to 65535"; continue; }
      bool ipChanged = ip != cfgAntIp;
      if (ipChanged) { cfgAntIp = ip; saveCfg(); antLink = 5; antWait = 3000; }
      antPoll();
      if (antLink != 2) { say("Switch " + cfgAntIp + " not responding"); return; }
      for (int i = 0; i < ANT_N; i++) if (edited[i] && nm[i] != an.name[i]) antSetName(i + 1, nm[i]);
      if (srcEdited) {
        if (an.src < 0) say("Update the switch firmware first");
        else if (!antCmd("/api/rig?on=" + String(src) + "&host=" + urlEnc(host) + "&port=" + String(p))) say("Antenna switch not responding");
      }
      return;
    }
    int i = (ty - Y0) / DY;
    if (ty < Y0 || i > 7 || (ty - Y0) % DY >= H || tx < 220 || tx >= 620) continue;
    if (i == 0) editText("IP of the antenna switch (e.g. 192.168.1.40)", ip, 2);
    else if (i <= ANT_N) {
      String prima = nm[i - 1];
      editText(("Name of antenna " + String(i)).c_str(), nm[i - 1], 1);
      if (nm[i - 1] != prima) edited[i - 1] = true;
    } else if (antLink == 2 && an.src >= 0) {
      if (i == 6) { src = !src; srcEdited = true; }
      else if (tx < 490) { String prima = host; editText("IP of the computer running rigctld", host, 2); if (host != prima) srcEdited = true; }
      else if (tx >= 500) { String prima = port; editText("rigctld TCP port (usually 4532)", port, 2); if (port != prima) srcEdited = true; }
    } else err = antLink == 2 ? "Update the switch firmware first" : "Connect the switch first";
  }
}

static void antPress(int x, int y) {
  if (y >= AT_Y && y < AT_Y + AT_H) {
    for (int i = 0; i < ANT_N; i++) {
      if (x >= antTileX(i) && x < antTileX(i) + AT_W) {
        antHold = i; antHoldT = millis() ? millis() : 1; antHoldDone = false;
        antTile(i, true, false);
        return;
      }
    }
    return;
  }
  if (y >= AM_Y && y < AM_Y + AM_H && x >= 24 && x < 24 + 2 * AM_W + 8) {
    bool wantAuto = x < 24 + AM_W;
    if (!antCmd(String("/api/mode?auto=") + (wantAuto ? "1" : "0"))) say("Antenna switch not responding");
    drawAnt(false);
    return;
  }
  if (y >= AB_Y && y < AB_Y + AB_H) {
    for (int i = 0; i < ANT_NB; i++) {
      if (x >= antBandX(i) && x < antBandX(i) + AB_W) {   // - -> 1 -> 2 -> 3 -> 4 -> 5 -> -
        if (antLink != 2) { say("Antenna switch not connected"); drawAnt(false); return; }
        int a = (an.map[i] + 1) % (ANT_N + 1);
        if (!antCmd("/api/map?band=" + String(i) + "&ant=" + String(a))) say("Antenna switch not responding");
        drawAnt(false);
        return;
      }
    }
    return;
  }
  if (x >= AS_X && x < AS_X + AS_W && y >= AS_Y && y < AS_Y + AS_H) {
    antSetupScreen();
    redrawAll();
  }
}

static void antRelease() {
  int i = antHold;
  antHold = -1;
  if (i < 0) return;
  if (!antHoldDone) antSelect(i + 1);
  antHoldDone = false;
  drawAnt(false);
  antTile(i, false, false);
}

static void antLoop(uint32_t now) {
  if (antHold >= 0 && !antHoldDone && millis() - antHoldT >= ANT_HOLD_MS) {   // tenuta lunga: rinomina
    antHoldDone = true;
    int i = antHold;
    String v = an.name[i];
    if (editText(("Name of antenna " + String(i + 1)).c_str(), v, 1)) antSetName(i + 1, v);
    redrawAll();
    return;
  }
  static uint32_t lastPoll = 0;
  if (antHold < 0 && now - lastPoll >= 1000 && (antLink != 0 || now >= antNext)) {
    lastPoll = now;
    antPoll();
  }
  static uint32_t lastDraw = 0;
  if (now - lastDraw >= 250) { lastDraw = now; drawAnt(false); }
}

// ------------------------------------------------------------------ azioni
static void setTarget(int k, bool tap, double bear, double c) {
  tgtLP = false;
  if (k >= 0) {
    double az, cc;
    azDist(DXCC[k].lat / 100.0, DXCC[k].lon / 100.0, az, cc);
    tgtPfx = DXCC[k].pfx; tgtName = DXCC[k].name;
    tgtBear = az; tgtKm = cc * EARTH_KM;
    tgtX = dxX[k]; tgtY = dxY[k];
  } else {
    tgtPfx = ""; tgtName = "";
    tgtBear = bear; tgtKm = c * EARTH_KM;
  }
  (void)tap;
}

static void mapTap(int x, int y) {
  int dx = x - MAP_CX, dy = y - MAP_CY;
  double r = sqrt((double)dx * dx + (double)dy * dy);
  if (r > MAP_R) return;
  // prima gli spot del cluster disegnati sulla mappa: il piu' vicino entro 14 pixel
  int sb = -1; long sd = 14 * 14;
  for (int i = 0; i < mdotN; i++) {
    long d = (long)(mdot[i].x - x) * (mdot[i].x - x) + (long)(mdot[i].y - y) * (mdot[i].y - y);
    if (d < sd) { sd = d; sb = i; }
  }
  if (sb >= 0) {
    const MapDot &q = mdot[sb];
    setTarget(-1, false, q.az % 360, 0);
    tgtPfx = q.call; tgtName = q.name;
    tgtKm = q.km;
    tgtX = q.x; tgtY = q.y;
    say(String("Spot ") + q.call + "  " + String(q.freq, 1) + " kHz - press ROTATE");
    return;
  }
  int best = -1; long bd = 18 * 18;
  for (int i = 0; i < DXCC_N; i++) {
    long d = (long)(dxX[i] - x) * (dxX[i] - x) + (long)(dxY[i] - y) * (dxY[i] - y);
    if (d < bd) { bd = d; best = i; }
  }
  double az = atan2((double)dx, (double)-dy) * RAD_TO_DEG;
  if (az < 0) az += 360;
  setTarget(best, true, az, r / MAP_R * M_PI);
  if (best < 0) { tgtX = x; tgtY = y; }
}

static int holdBtn = -1;

// cambia pagina (barra di navigazione, avvisi)
static void goPage(int p) {
  if (p == page) return;
  page = p;
  if (p == 2) { cxLast = 0; cxOff = 0; }
  if (p == 4) { tzLast = 0; if (tzLink != 2) tzLink = 5; }
  if (p == 3) { tzSet = 0; tzOffT = 0; tzLast = 0; if (tzLink != 2) tzLink = 5; }
  if (p == 5) { antHold = -1; if (antLink != 2) { antLink = 5; antWait = 3000; } antNext = 0; }
  redrawAll();
}

static void onPress(int x, int y) {
  if (ampBanOn && y < 64) {  // tocco sull'avviso dell'amplificatore: lo chiude e apre la pagina TAURUS
    ampDismiss = ampBanCode;
    ampBanOn = false;
    goPage(3);
    return;
  }
  if (bannerOn && page != 2 && y >= BAN_Y - 4) {  // tocco sull'avviso NEW DXCC: l'antenna ruota verso quello spot
    bannerOn = false;
    setTarget(-1, false, banner.az % 360, 0);
    tgtKm = banner.km;
    goAz(physFor(banner.az % 360));
    redrawAll();
    return;
  }
  int nv = navHit(x, y);   // barra di navigazione, uguale su tutte le pagine
  if (nv >= 0) { goPage(nv); return; }
  if (page == 3) { tzPress(x, y); return; }  // pagina amplificatore TAURUS
  if (page == 4) { mtPress(x, y); return; }  // pagina METER: OPERATE e INPUT
  if (page == 5) { antPress(x, y); return; } // pagina ANT: commutatore d'antenna
  if (page == 1) return;                     // pagina orologio: solo la barra di navigazione
  if (page == 2) {  // pagina DX cluster: BANDS, PREV/NEXT, oppure tocco su uno spot per ruotare l'antenna
    if (y >= CX_BY && y < CX_BY + CX_BH && x >= CX_BANDX && x < CX_BANDX + CX_BW) {
      bandsScreen(); cxFilter(); mapDotsUpdate(); drawCluster(true);
      return;
    }
    if (y >= CX_PY && y < CX_PY + CX_PH) {
      if (x >= CX_PVX && x < CX_PVX + CX_PW && cxOff >= CX_ROWS) { cxOff -= CX_ROWS; drawCluster(false); }
      else if (x >= CX_NXX && x < CX_NXX + CX_PW && cxOff + CX_ROWS < cxN) { cxOff += CX_ROWS; drawCluster(false); }
      return;
    }
    if (y >= CX_RY && y < CX_RY + CX_ROWS * CX_RH) {
      int i = (y - CX_RY) / CX_RH + cxOff;
      if (i < cxN) {
        setTarget(-1, false, cx[i].az % 360, 0);
        tgtKm = cx[i].km;
        goAz(physFor(cx[i].az % 360));
      }
    }
    return;
  }
  if (x < PX) {
    if (x >= CS_X && x < CS_X + CS_W && y >= CS_Y && y < CS_Y + CS_H) {  // velocita': -- -> 1 -> 2 -> 3 -> 4 -> --
      cfgSpeed = (cfgSpeed + 1) % 5;
      saveCfg();
      speedApply();
      renderMap();
      mapFull = true;
      drawMapArea();
      drawInfo();
      return;
    }
    mapTap(x, y); drawMapArea(); drawInfo(); return;
  }
  int b = hitButton(x, y);
  if (b < 0) return;
  drawButton(b, true);
  switch (b) {
    case B_CCW:
    case B_CW:
      if (txLocked()) say("Blocked: amplifier is on air");
      else if (rotCmd(b == B_CCW ? "M 8 -1" : "M 16 -1")) { holdBtn = b; cmdAz = NAN; }
      break;
    case B_STOP: if (rotCmd("S")) { cmdAz = NAN; say("STOP"); } break;
    case B_GO:
      if (isnan(tgtBear)) say("Pick a target on the map first");
      else goAz(physFor(tgtBear));
      break;
    case B_LP:
      if (!isnan(tgtBear)) {
        tgtBear = fmod(tgtBear + 180, 360);
        tgtKm = 40030 - tgtKm;
        tgtLP = !tgtLP;
      }
      break;
    case B_DEG: {
      String v = isnan(curAz) ? String("") : String((int)lround(curAz));
      if (editText("Direction in degrees (0-450)", v, 2)) {
        v.trim();
        if (v.length()) {
          float d = v.toFloat();
          setTarget(-1, false, fmod(d, 360), 0);
          tgtKm = 0;
          goAz(d <= 360 ? physFor(fmod(d, 360)) : d);
        }
      }
      redrawAll();
      return;
    }
    case B_HOME:   // non muove subito: decide al rilascio (tocco breve) o dopo 3 s (memorizza)
      homeT = millis() ? millis() : 1;
      homeDone = false;
      return;
    case B_SET:
      settingsScreen();
      redrawAll();
      return;
    default:
      break;
  }
  drawMapArea();
  drawInfo();
}

// rilascio di HOME: se non e' stata memorizzata, l'antenna va alla posizione HOME
static void homeRelease() {
  homeT = 0;
  if (homeDone) return;
  if (cfgHome < 0) { say("Hold HOME 3 s to save the position"); return; }
  setTarget(-1, false, fmodf(cfgHome, 360), 0);
  tgtPfx = "HOME"; tgtName = "";
  tgtKm = 0;
  goAz(cfgHome);   // posizione fisica esatta (anche oltre 360)
  drawMapArea();
  drawInfo();
}

// HOME tenuto premuto: barra di avanzamento e, dopo 3 s, memorizzazione della posizione attuale
static void homeLoop(uint32_t now) {
  if (!homeT || homeDone) return;
  uint32_t held = millis() - homeT;
  if (held >= HOME_HOLD_MS) {
    homeDone = true;
    if (isnan(curAz)) say("Rotor position unknown: HOME not saved");
    else {
      cfgHome = curAz;
      saveCfg();
      say("HOME saved: " + String((int)lround(cfgHome)) + " deg");
    }
    drawButton(B_HOME, false);
    drawInfo();
    return;
  }
  static uint32_t lp = 0;
  if (now - lp >= 80) { lp = now; drawButton(B_HOME, true, held / (float)HOME_HOLD_MS); }
}

static void onRelease() {
  if (holdBtn >= 0) { rotCmd("S"); holdBtn = -1; }
  if (homeT && page == 0) homeRelease();
  homeT = 0;
  if (page == 3) { tzRelease(); return; }
  if (page == 4) { mtRelease(); return; }
  if (page == 5) { antRelease(); return; }
  if (page != 0) return;
  for (int i = 0; i < B_N; i++) drawButton(i);
}

static void redrawPage();
static void redrawAll() {
  applyClip();
  redrawPage();
  bannerDirty = ampBanDirty = true;   // gli avvisi si ridisegnano sopra nel prossimo giro di loop()
}

static void redrawPage() {
  if (page == 1) { drawClock(true); return; }
  if (page == 2) { drawCluster(true); return; }
  if (page == 3) { drawTaurus(true); return; }
  if (page == 4) { drawMeters(true); return; }
  if (page == 5) { drawAnt(true); return; }
  lcd.fillScreen(C_BG);
  lcd.fillRect(PX, 0, 320, INFO_Y, C_PANEL);
  drawNav();
  mapFull = true;
  drawMapArea();
  drawInfo(true);
  drawAllButtons();
}

// ------------------------------------------------------------------ avvio
void setup() {
  Serial.begin(115200);
  // reset touch + LCD tramite CH422G; INT=0 durante il reset -> indirizzo GT911 0x5D
  Wire.begin(8, 9, 400000);
  pinMode(4, OUTPUT); digitalWrite(4, LOW);
  ch422(0x1C);  // LCD_RST=1, retroilluminazione=1, SD_CS=1, TP_RST=0
  delay(100);
  ch422(0x1E);  // TP_RST=1
  delay(200);
  pinMode(4, INPUT);
  uint8_t ta = 0x5D;
  Wire.beginTransmission(0x5D);
  if (Wire.endTransmission() != 0) { Wire.beginTransmission(0x14); if (Wire.endTransmission() == 0) ta = 0x14; }
  Wire.end();
  lcd.setTouchAddr(ta);

  lcd.init();
  lcd.setColorDepth(16);
  C_BG = lcd.color565(14, 18, 26);
  C_PANEL = lcd.color565(24, 30, 42);
  C_OCEAN = lcd.color565(10, 30, 58);
  C_LAND = lcd.color565(90, 200, 110);
  C_GRID = lcd.color565(48, 66, 92);
  C_TXT = lcd.color565(235, 238, 245);
  C_DIM = lcd.color565(140, 150, 170);
  C_AMBER = lcd.color565(255, 135, 0);   // sul pannello 255,180,40 sembrava giallo-verde: piu' rosso, meno verde
  C_RED = lcd.color565(200, 50, 50);
  C_GREEN = lcd.color565(40, 150, 80);
  C_BEAM = lcd.color565(80, 210, 255);
  C_BTN = lcd.color565(44, 56, 78);
  C_BTNB = lcd.color565(70, 70, 110);

  for (auto *s : {&mapSpr, &frame}) { s->setPsram(true); s->setColorDepth(16); s->createSprite(PX, 480); }
  map3dInit();
  // pannello info (142 KB) in RAM interna, per non competere con lo schermo sulla PSRAM; se non ci sta, PSRAM
  info.setColorDepth(16);
  info.setPsram(false);
  if (!info.createSprite(320, INFO_H)) { info.setPsram(true); info.createSprite(320, INFO_H); }

  clk.setColorDepth(16);
  clk.setPsram(true);
  clk.createSprite(760, 100);

  loadCfg();
  blInit();
  blSet(cfgBright);
  double la, lo;
  if (!locToLL(cfgLoc, la, lo)) { cfgLoc = "JN72IB"; locToLL(cfgLoc, la, lo); }
  setCenter(la, lo);
  renderMap();
  layoutButtons();
  wifiStart();
  redrawAll();
  if (!cfgSsid.length()) { settingsScreen(); redrawAll(); }
}

static bool wasDown = false;
static int relCount = 0;
static uint32_t lastInfo = 0;
static float shownAz = -1000;
static bool shownOk = false;
static bool wasMoving = false;

static bool otaOn = false;
static const char *OTA_HOST = "rotor-panel";   // nome del display in rete (rotor-panel.local)
static const char *OTA_PASS = "CHANGE_ME";        // password per aggiornare il display via WiFi (stessa in platformio.ini)

void loop() {
  int x, y;
  bool down = touchRaw(x, y);
  if (down) {
    relCount = 0;
    if (!wasDown) { wasDown = true; onPress(x, y); }
  } else if (wasDown && ++relCount >= 4) {
    wasDown = false;
    onRelease();
  }

  uint32_t now = millis();
  // aggiornamento via WiFi (OTA): parte appena il WiFi e' collegato
  if (!otaOn && WiFi.status() == WL_CONNECTED) {
    ArduinoOTA.setHostname(OTA_HOST);
    ArduinoOTA.setPassword(OTA_PASS);
    ArduinoOTA.onStart([]() {
      fullScr++; applyClip();
      lcd.fillScreen(C_BG);
      lcd.setFont(&fonts::FreeSansBold18pt7b);
      lcd.setTextDatum(textdatum_t::middle_center);
      lcd.setTextColor(C_AMBER);
      lcd.drawString("UPDATING...", 400, 190);
      lcd.drawRect(98, 258, 604, 28, C_TXT);
    });
    ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
      lcd.fillRect(100, 260, (int)(600.0f * done / total), 24, C_GREEN);
    });
    ArduinoOTA.onError([](ota_error_t) { fullScr = 0; redrawAll(); });
    ArduinoOTA.begin();
    otaOn = true;
  }
  if (otaOn) ArduinoOTA.handle();
  if (rotOk && !rc.connected()) { rotDrop(); say("rotctld closed the connection"); }
  if (!rotOk && WiFi.status() == WL_CONNECTED && now - lastConn > connWait) {
    lastConn = now;
    if (rotConnect()) { say("Connected to rotctld"); speedApply(); }
  }
  if (rotOk && now - lastPoll > 400) {
    lastPoll = now;
    rotPoll();
  }
  bool okNow = rotOk && !isnan(curAz);
  // quando il rotore e' fermo, una lettura che salta di 1 grado avanti e indietro non ridisegna nulla
  bool moving = holdBtn >= 0 || (okNow && !isnan(cmdAz) && fabsf(cmdAz - curAz) > 3);
  float thr = moving ? 1 : 2;
  bool stopped = wasMoving && !moving;
  wasMoving = moving;
  if ((okNow && (fabsf(curAz - shownAz) >= thr || (stopped && curAz != shownAz))) || okNow != shownOk) {
    shownAz = okNow ? curAz : -1000;
    dispAz = okNow ? curAz : NAN;
    shownOk = okNow;
    drawMapArea();
    drawInfo();
    lastInfo = now;
  }
  // ora da internet: parte appena il WiFi e' collegato
  if (!ntpOn && WiFi.status() == WL_CONNECTED) {
    configTzTime(TZ_STR, "pool.ntp.org", "time.google.com");
    ntpOn = true;
  }
  if (page == 1) {
    static uint32_t lastClk = 0;
    if (now - lastClk >= 100) { lastClk = now; drawClock(); }
  }
  // spot del cluster: ogni 8 s sulla pagina cluster, ogni 20 s sulle altre (piu' di rado se lo script non risponde)
  {
    uint32_t iv = cxOk ? (page == 2 ? 8000u : 20000u) : (page == 2 ? 20000u : 60000u);
    if (WiFi.status() == WL_CONNECTED && (cxLast == 0 || now - cxLast >= iv)) {
      cxLast = now ? now : 1;
      cxOk = cxFetch();
      if (cxOk) { cxFilter(); cxAlert(); mapDotsUpdate(); }
    }
  }
  if (page == 2) {
    static uint32_t lastCx = 0;
    if (now - lastCx >= 300) { lastCx = now; drawCluster(false); }
  }
  // amplificatore: lo stato si legge in sottofondo (tzTick); la pagina TAURUS lo mostra (tzLoop)
  tzTick(now);
  if (page == 3) tzLoop(now);
  // commutatore d'antenna: pagina ANT e avviso "in trasmissione" quando l'amplificatore e' in ON AIR
  if (page == 5) antLoop(now);
  antTxTick(now);
  if (page == 4) {   // strumenti a lancetta: 25 aggiornamenti al secondo (si ridisegnano solo se qualcosa cambia)
    static uint32_t lastMt = 0;
    if (now - lastMt >= 40) { lastMt = now; drawMeters(false); }
  }
  if (page == 0) {
    homeLoop(now);
    static uint32_t lastOa = 0;
    if (now - lastOa >= 200) { lastOa = now; drawOnAir(); }
    // zona notte: la mappa si ridisegna quando arriva l'ora da internet e poi ogni 10 minuti
    if (!wasDown && holdBtn < 0 && time(nullptr) > 1700000000 && (mapSunT == 0 || now - mapSunT > 600000UL)) {
      renderMap();
      mapFull = true;
      drawMapArea();
    }
  }
  // avviso dell'amplificatore (allarme o avviso importante): resta finche' dura, un tocco lo chiude
  {
    int c = ampCode();
    if (c == 0) ampDismiss = 0;
    bool want = c != 0 && page != 3 && page != 4 && c != ampDismiss;   // su METER l'allarme e' nella riga di stato
    if (want) {
      if (!ampBanOn || c != ampBanCode) { ampBanOn = true; ampBanCode = c; ampBanDirty = true; applyClip(); }
      if (ampBanDirty) { ampBanDirty = false; drawAmpBanner(); }
    } else if (ampBanOn) {
      ampBanOn = false;
      applyClip();
      if (page != 3) redrawAll();
    }
  }
  // avviso NEW DXCC: dura BAN_MS (60 s), poi la pagina si ridisegna
  if (bannerOn) {
    if (page == 2) { bannerOn = false; applyClip(); }
    else if (millis() - bannerT > BAN_MS) { bannerOn = false; redrawAll(); }   // millis() e non 'now': l'avviso puo' essere nato in questo stesso giro
    else if (bannerDirty) { bannerDirty = false; drawBanner(); }   // una volta sola: la pagina non puo' piu' coprirlo
  }
  // controlliamo spesso, ma drawInfo() ridisegna solo se e' cambiato qualcosa (es. e' scaduto un messaggio)
  if (now - lastInfo > 250) { lastInfo = now; drawInfo(); }
  delay(10);
}
