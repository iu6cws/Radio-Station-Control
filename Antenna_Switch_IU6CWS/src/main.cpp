// Commutatore d'antenna 5 uscite - IU6CWS (QTH Cupello, JN72ib) (c) 2026
// Scheda: LilyGO TTGO T-Display ESP32 (display ST7789 135x240, tasti GPIO0 e GPIO35)
//
// Cosa fa:
//  - comanda 5 relè (uno solo acceso alla volta, prima spegne tutti e poi accende quello nuovo)
//  - sul display mostra "ANTENNA x" (verde = AUTO, ambra = MANUAL) e sotto l'indirizzo IP in rete
//  - in AUTO sceglie l'antenna dalla banda: ascolta i messaggi RadioInfo che MacLoggerDX
//    trasmette in rete sulla porta UDP 12060 (casella "N1MM UDP" nelle Station Prefs)
//  - oppure legge frequenza e trasmissione da un rigctld (Hamlib) su Mac, Windows o Linux:
//    si sceglie nel SETUP della pagina ANT o nella pagina web; allora i messaggi UDP vengono ignorati
//  - si comanda dalla pagina ANT del pannello Radio Station Control IU6CWS e da qualunque
//    browser: http://antenna-switch.local  (oppure l'indirizzo IP)
//  - non commuta mai mentre si trasmette: la commutazione resta in attesa e parte a fine TX
//
// Uscite relè: GPIO 25, 26, 27, 32, 33 (connettore destro della scheda)
// Ingresso blocco TX (facoltativo): GPIO 37, vedi TX_INHIBIT_PIN

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "rig.h"

// ------------------------------------------------------------------ hardware
static const int NUM_ANT = 5;
static const int RELAY_PIN[NUM_ANT] = {25, 26, 27, 32, 33};
// La maggior parte delle schede relè a 5 V con optoisolatore si accende con l'ingresso a LOW.
// Se i tuoi relè si accendono al contrario, metti false.
static const bool RELAY_ACTIVE_LOW = true;

static const int BTN_NEXT = 35;    // tasto: antenna successiva (passa in MANUAL)
static const int BTN_MODE = 0;     // tasto: AUTO <-> MANUAL

// Blocco TX via filo (consigliato con l'amplificatore): -1 = non usato.
// Esempio: 37 collegato tramite fotoaccoppiatore all'uscita TX-GND / PTT della radio.
// GPIO 37 e' solo ingresso e non ha pull-up interno: serve una resistenza da 10k verso 3V.
static const int TX_INHIBIT_PIN = -1;
static const bool TX_INHIBIT_ACTIVE_LOW = true;

static const uint16_t UDP_PORT = 12060;         // RadioInfo di MacLoggerDX (formato N1MM)
static const char *HOSTNAME = "antenna-switch"; // antenna-switch.local
static const char *OTA_PASS = "CHANGE_ME";         // aggiornamento via WiFi (stessa password in platformio.ini)
static const char *AP_NAME = "ANTENNA-SWITCH-SETUP";

// ------------------------------------------------------------------ display
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 panel;
  lgfx::Bus_SPI bus;
  lgfx::Light_PWM light;

 public:
  LGFX() {
    {
      auto c = bus.config();
      c.spi_host = SPI3_HOST;
      c.spi_mode = 0;
      c.freq_write = 40000000;
      c.freq_read = 16000000;
      c.pin_sclk = 18;
      c.pin_mosi = 19;
      c.pin_miso = -1;
      c.pin_dc = 16;
      c.dma_channel = SPI_DMA_CH_AUTO;
      bus.config(c);
      panel.setBus(&bus);
    }
    {
      auto c = panel.config();
      c.pin_cs = 5;
      c.pin_rst = 23;
      c.pin_busy = -1;
      c.panel_width = 135;
      c.panel_height = 240;
      c.offset_x = 52;
      c.offset_y = 40;
      c.invert = true;
      c.rgb_order = false;
      c.readable = false;
      c.bus_shared = false;
      panel.config(c);
    }
    {
      auto c = light.config();
      c.pin_bl = 4;
      c.invert = false;
      c.freq = 12000;
      c.pwm_channel = 7;
      light.config(c);
      panel.setLight(&light);
    }
    setPanel(&panel);
  }
};
static LGFX lcd;

// ------------------------------------------------------------------ bande
struct Band { const char *name; uint32_t lo, hi; };
static const Band BANDS[] = {
    {"160M", 1800000, 2000000},   {"80M", 3500000, 4000000},    {"60M", 5250000, 5450000},
    {"40M", 7000000, 7300000},    {"30M", 10100000, 10150000},  {"20M", 14000000, 14350000},
    {"17M", 18068000, 18168000},  {"15M", 21000000, 21450000},  {"12M", 24890000, 24990000},
    {"10M", 28000000, 29700000},  {"6M", 50000000, 54000000},
};
static const int NBAND = sizeof(BANDS) / sizeof(BANDS[0]);

static int bandOf(uint32_t hz) {
  for (int i = 0; i < NBAND; i++) if (hz >= BANDS[i].lo && hz <= BANDS[i].hi) return i;
  return -1;
}

// ------------------------------------------------------------------ stato e impostazioni
static Preferences prefs;
static String cfgSsid, cfgPass;
static String antName[NUM_ANT];
static uint8_t bandMap[NBAND];     // antenna per ogni banda (0 = nessun cambio)
static int curAnt = 1;
static bool autoMode = true;
static int pendingAnt = 0;         // commutazione in attesa della fine della trasmissione

static uint32_t freqHz = 0, freqAt = 0;   // ultima frequenza ricevuta e quando
static int curBand = -1;
static String radioName;
static bool udpTx = false;                 // IsTransmitting nel RadioInfo
static bool remTx = false;                 // trasmissione segnalata dal pannello (amplificatore TAURUS in ON AIR)
static uint32_t remTxAt = 0;
static bool apMode = false;
// Quanto resta valido "in trasmissione" dopo l'ultimo messaggio. N1MM+ ripete ogni ~10 s, MacLoggerDX ogni ~5 s.
static const uint32_t TX_HOLD_MS = 15000;
static bool rigOn = false;         // sorgente della frequenza: false = messaggi UDP N1MM, true = rigctld
static String rigHost;             // indirizzo di rigctld
static uint16_t rigPort = 4532;

static String cleanName(String s) {
  String o;
  for (unsigned i = 0; i < s.length() && o.length() < 15; i++) {
    char c = s[i];
    if (c >= 32 && c < 127 && c != '"' && c != '\\' && c != '<' && c != '>' && c != '&' && c != '|' && c != '\n') o += c;
  }
  o.trim();
  return o;
}

static void loadCfg() {
  prefs.begin("antsw", true);
  cfgSsid = prefs.getString("ssid", "");
  cfgPass = prefs.getString("pass", "");
  curAnt = prefs.getUChar("ant", 1);
  autoMode = prefs.getBool("auto", true);
  const char *def[NUM_ANT] = {"YAGI", "QUAD", "VERTICAL", "DIPOLE", "LOOP"};
  for (int i = 0; i < NUM_ANT; i++) antName[i] = prefs.getString(("n" + String(i + 1)).c_str(), def[i]);
  if (prefs.getBytes("map", bandMap, NBAND) != (size_t)NBAND) memset(bandMap, 0, NBAND);
  rigOn = prefs.getBool("rigon", false);
  rigHost = prefs.getString("righ", "");
  rigPort = prefs.getUShort("rigp", 4532);
  prefs.end();
  if (curAnt < 1 || curAnt > NUM_ANT) curAnt = 1;
}
static void saveState() {   // si scrive solo quando qualcosa cambia davvero
  prefs.begin("antsw", false);
  prefs.putUChar("ant", curAnt);
  prefs.putBool("auto", autoMode);
  prefs.end();
}
static void saveNames() {
  prefs.begin("antsw", false);
  for (int i = 0; i < NUM_ANT; i++) prefs.putString(("n" + String(i + 1)).c_str(), antName[i]);
  prefs.end();
}
static void saveMap() {
  prefs.begin("antsw", false);
  prefs.putBytes("map", bandMap, NBAND);
  prefs.end();
}
static void saveRig() {
  prefs.begin("antsw", false);
  prefs.putBool("rigon", rigOn);
  prefs.putString("righ", rigHost);
  prefs.putUShort("rigp", rigPort);
  prefs.end();
}
static void saveWifi() {
  prefs.begin("antsw", false);
  prefs.putString("ssid", cfgSsid);
  prefs.putString("pass", cfgPass);
  prefs.end();
}

// ------------------------------------------------------------------ trasmissione in corso?
static bool hwTx() {
  if (TX_INHIBIT_PIN < 0) return false;
  bool lv = digitalRead(TX_INHIBIT_PIN);
  return TX_INHIBIT_ACTIVE_LOW ? !lv : lv;
}
static bool isTx() {
  uint32_t now = millis();
  if (hwTx()) return true;
  if (udpTx && now - freqAt < TX_HOLD_MS) return true;
  if (remTx && now - remTxAt < 2500) return true;       // il pannello lo ripete ogni secondo
  return false;
}

// ------------------------------------------------------------------ display
// riga in basso: indirizzo IP con cui il commutatore e' in rete, oppure stato del WiFi
static String netShown;            // testo ora sul display

static String netText() {
  if (WiFi.status() == WL_CONNECTED) {
    IPAddress ip = WiFi.localIP();
    if (ip != IPAddress(0, 0, 0, 0)) return "IP " + ip.toString();
  }
  return "NO WIFI";
}

static void drawNet() {
  netShown = netText();
  bool ok = netShown.startsWith("IP ");
  lcd.fillRect(0, 98, 240, 37, TFT_BLACK);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.setFont(&fonts::Font4);
  lcd.setTextColor(ok ? (uint16_t)TFT_WHITE : lcd.color565(255, 80, 80));
  lcd.drawString(netShown, 120, 116);
}

// ridisegna la riga solo quando l'indirizzo o lo stato del WiFi cambia
static void netLoop() {
  static uint32_t t = 0;
  if (millis() - t < 500) return;
  t = millis();
  if (netText() != netShown) drawNet();
}

static void drawScreen() {
  lcd.fillScreen(TFT_BLACK);
  lcd.setTextDatum(textdatum_t::middle_center);
  if (apMode) {
    lcd.setFont(&fonts::FreeSansBold12pt7b);
    lcd.setTextColor(lcd.color565(255, 180, 40));
    lcd.drawString("WIFI SETUP", 120, 40);
    lcd.setFont(&fonts::Font2);
    lcd.setTextColor(TFT_WHITE);
    lcd.drawString(AP_NAME, 120, 80);
    lcd.drawString("http://192.168.4.1", 120, 104);
    return;
  }
  lcd.setFont(&fonts::FreeSansBold18pt7b);
  uint16_t col = autoMode ? lcd.color565(60, 220, 110) : lcd.color565(255, 180, 40);
  lcd.setTextColor(col);
  lcd.drawString("ANTENNA " + String(curAnt), 120, 52);
  drawNet();
}

// ------------------------------------------------------------------ relè
static void relayWrite(int i, bool on) { digitalWrite(RELAY_PIN[i], (on ^ RELAY_ACTIVE_LOW) ? HIGH : LOW); }

static void applyRelays() {
  for (int i = 0; i < NUM_ANT; i++) relayWrite(i, false);  // prima spegne tutto (break-before-make)
  delay(30);
  relayWrite(curAnt - 1, true);
}

// cambia antenna; se si sta trasmettendo la mette in attesa e restituisce false
static bool selectAnt(int n) {
  if (n < 1 || n > NUM_ANT) return false;
  if (n == curAnt) { pendingAnt = 0; return true; }
  if (isTx()) { pendingAnt = n; Serial.printf("TX in corso: antenna %d in attesa\n", n); return false; }
  curAnt = n;
  pendingAnt = 0;
  applyRelays();
  saveState();
  drawScreen();
  Serial.printf("Antenna %d (%s)\n", curAnt, antName[curAnt - 1].c_str());
  return true;
}

static void applyAuto() {
  if (!autoMode || curBand < 0) return;
  int a = bandMap[curBand];
  if (a >= 1 && a <= NUM_ANT && a != curAnt) selectAnt(a);
}

static void setAuto(bool on) {
  if (autoMode == on) return;
  autoMode = on;
  if (!on) pendingAnt = 0;
  saveState();
  drawScreen();
  applyAuto();
}

static void onFrequency(uint32_t hz, bool tx, const String &rn) {
  freqHz = hz;
  freqAt = millis();
  udpTx = tx;
  if (rn.length()) radioName = rn;
  curBand = bandOf(hz);
  applyAuto();
}

// ------------------------------------------------------------------ RadioInfo da MacLoggerDX (UDP 12060)
static WiFiUDP udp;

static String xmlTag(const char *xml, const char *tag) {
  String o = String("<") + tag + ">", c = String("</") + tag + ">";
  const char *a = strstr(xml, o.c_str());
  if (!a) return "";
  a += o.length();
  const char *b = strstr(a, c.c_str());
  if (!b || b - a > 64) return "";
  return String(a).substring(0, b - a);
}

// ------------------------------------------------------------------ rigctld (in un task a parte: la rete lenta non blocca i tasti)
struct RigIo {
  WiFiClient &c;
  bool scrivi(const char *t) { return c.connected() && c.print(t) == strlen(t); }
  int leggi() { return c.available() ? c.read() : -1; }
  bool vivo() { return c.connected(); }
  uint32_t ora() { return millis(); }
  void pausa() { delay(2); }
};
static SemaphoreHandle_t rigMux;
static uint32_t rigGen = 0;                         // cambia a ogni nuova impostazione
static struct { uint32_t hz, n, gen; bool tx; } rigNew = {0, 0, 0, false};
static volatile int rigStato = RIG_KO;

static void rigTask(void *) {
  WiFiClient c;
  uint32_t gen = 0xFFFFFFFF;
  String host;
  uint16_t port = 0;
  while (true) {
    xSemaphoreTake(rigMux, portMAX_DELAY);
    if (gen != rigGen) { gen = rigGen; host = rigOn ? String(rigHost.c_str()) : String(); port = rigPort; c.stop(); rigStato = RIG_KO; }
    xSemaphoreGive(rigMux);
    if (!host.length() || WiFi.status() != WL_CONNECTED) { c.stop(); rigStato = RIG_KO; delay(300); continue; }
    if (!c.connected() && !c.connect(host.c_str(), port, 2000)) { rigStato = RIG_KO; delay(3000); continue; }
    RigIo io{c};
    uint32_t hz = 0;
    bool tx = false;
    RigEsito e = rigLeggi(io, hz, tx);
    if (e == RIG_KO) { c.stop(); rigStato = RIG_KO; delay(1000); continue; }   // si ricollega: niente risposte sfasate
    xSemaphoreTake(rigMux, portMAX_DELAY);
    if (gen == rigGen) { rigNew.hz = hz; rigNew.tx = tx; rigNew.gen = gen; rigNew.n++; rigStato = e; }
    xSemaphoreGive(rigMux);
    delay(300);
  }
}

static void rigLoop() {
  static uint32_t visto = 0;
  uint32_t hz = 0;
  bool tx = false, nuovo = false;
  xSemaphoreTake(rigMux, portMAX_DELAY);
  if (rigNew.n != visto) { visto = rigNew.n; nuovo = rigNew.gen == rigGen; hz = rigNew.hz; tx = rigNew.tx; }
  xSemaphoreGive(rigMux);
  if (nuovo) onFrequency(hz, tx, "rigctld");
}

static void setRig(bool on, String h, int p) {
  String o;
  for (unsigned i = 0; i < h.length() && o.length() < 60; i++) if (isalnum((unsigned char)h[i]) || h[i] == '.' || h[i] == '-') o += h[i];
  if (p < 1 || p > 65535) p = 4532;
  xSemaphoreTake(rigMux, portMAX_DELAY);
  if (!o.length()) on = false;
  bool diverso = on != rigOn || o != rigHost || p != rigPort;
  if (diverso) { rigOn = on; rigHost = o; rigPort = p; rigGen++; }
  xSemaphoreGive(rigMux);
  if (diverso) saveRig();
}

static void udpLoop() {
  static char buf[2048];
  int n = udp.parsePacket();
  if (n <= 0) return;
  int len = udp.read(buf, sizeof(buf) - 1);
  if (len <= 0 || rigOn) return;   // con rigctld scelto vale solo quello
  buf[len] = 0;
  if (!strstr(buf, "<RadioInfo")) return;
  String f = xmlTag(buf, "Freq");      // decine di Hz (1420000 = 14.200 MHz)
  if (!f.length()) return;
  uint32_t hz = (uint32_t)(f.toDouble() * 10.0 + 0.5);
  String t = xmlTag(buf, "IsTransmitting");
  t.toLowerCase();
  onFrequency(hz, t == "true", xmlTag(buf, "RadioName"));
}

// ------------------------------------------------------------------ web
static WebServer server(80);

static String jsonStatus() {
  uint32_t now = millis();
  bool fresh = freqAt && now - freqAt < 15000;
  String j = "{";
  j += "\"ant\":" + String(curAnt);
  j += ",\"auto\":" + String(autoMode ? "true" : "false");
  j += ",\"pending\":" + String(pendingAnt);
  j += ",\"tx\":" + String(isTx() ? "true" : "false");
  j += ",\"freq\":" + String(fresh ? freqHz : 0);
  j += ",\"band\":\"" + String(fresh && curBand >= 0 ? BANDS[curBand].name : "") + "\"";
  j += ",\"radio\":\"" + cleanName(radioName) + "\"";
  j += ",\"rig\":{\"on\":" + String(rigOn ? "true" : "false") + ",\"host\":\"" + rigHost + "\",\"port\":" + String(rigPort) + ",\"link\":" + String((int)rigStato) + "}";
  j += ",\"names\":[";
  for (int i = 0; i < NUM_ANT; i++) j += String(i ? "," : "") + "\"" + antName[i] + "\"";
  j += "],\"bands\":[";
  for (int i = 0; i < NBAND; i++) j += String(i ? "," : "") + "\"" + BANDS[i].name + "\"";
  j += "],\"map\":[";
  for (int i = 0; i < NBAND; i++) j += String(i ? "," : "") + String(bandMap[i]);
  j += "]}";
  return j;
}

// formato semplice per il pannello (una voce per riga, chiave=valore)
static String txtStatus() {
  uint32_t now = millis();
  bool fresh = freqAt && now - freqAt < 15000;
  String s;
  s += "ant=" + String(curAnt) + "\n";
  s += "auto=" + String(autoMode ? 1 : 0) + "\n";
  s += "pending=" + String(pendingAnt) + "\n";
  s += "tx=" + String(isTx() ? 1 : 0) + "\n";
  s += "freq=" + String(fresh ? freqHz : 0) + "\n";
  s += "band=" + String(fresh ? curBand : -1) + "\n";
  s += "radio=" + cleanName(radioName) + "\n";
  for (int i = 0; i < NUM_ANT; i++) s += "n" + String(i + 1) + "=" + antName[i] + "\n";
  s += "map=";
  for (int i = 0; i < NBAND; i++) s += String(i ? "," : "") + String(bandMap[i]);
  s += "\nfsrc=" + String(rigOn ? 1 : 0) + "\nrigh=" + rigHost + "\nrigp=" + String(rigPort) + "\nrigl=" + String((int)rigStato);
  s += "\nend=1\n";
  return s;
}

static void sendStatus(int code = 200) {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Cache-Control", "no-store");
  if (server.arg("fmt") == "txt") server.send(code, "text/plain", txtStatus());
  else server.send(code, "application/json", jsonStatus());
}

static const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Antenna Switch IU6CWS</title>
<style>
:root{--bg:#0e121a;--panel:#181e2a;--btn:#2c384e;--grid:#30425c;--txt:#ebeef5;--dim:#8c96aa;--amber:#ffb428;--green:#289650;--red:#c83232}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--txt);font-family:-apple-system,Helvetica,Arial,sans-serif}
header{display:flex;align-items:center;justify-content:space-between;padding:14px 20px;border-bottom:1px solid var(--grid)}
h1{margin:0;font-size:22px;color:var(--amber);letter-spacing:1px}
#st{font-size:15px;color:var(--dim)}#st b{color:var(--txt)}
main{padding:18px 20px;max-width:980px;margin:auto}
.ants{display:grid;grid-template-columns:repeat(5,1fr);gap:12px}
.ant{background:var(--btn);border:2px solid var(--grid);border-radius:12px;padding:14px 6px;text-align:center;cursor:pointer;user-select:none}
.ant .n{font-size:44px;font-weight:700}.ant .l{font-size:16px;margin-top:4px;min-height:20px}.ant .b{font-size:12px;color:var(--dim);margin-top:6px;min-height:15px}
.ant.on{background:var(--green);border-color:#6fdc96}.ant.on .b{color:#d8ffe4}
.ant.wait{border-color:var(--amber)}
.row{display:flex;gap:12px;align-items:center;margin:18px 0;flex-wrap:wrap}
button{background:var(--btn);color:var(--txt);border:1px solid var(--grid);border-radius:10px;font-size:16px;font-weight:700;padding:12px 26px;cursor:pointer}
button.sel{background:var(--amber);color:var(--bg);border-color:var(--amber)}
#tx{padding:8px 14px;border-radius:8px;background:var(--red);font-weight:700;display:none}
h2{font-size:15px;color:var(--dim);font-weight:600;margin:26px 0 10px;border-top:1px solid var(--grid);padding-top:16px}
.map{display:grid;grid-template-columns:repeat(11,1fr);gap:6px}
.map div{background:var(--panel);border-radius:8px;padding:6px 2px;text-align:center}
.map span{display:block;font-size:13px;font-weight:700;margin-bottom:4px}
.map div.cur{outline:2px solid var(--amber)}
select,input{background:var(--panel);color:var(--txt);border:1px solid var(--grid);border-radius:6px;font-size:15px;padding:6px}
.map select{width:100%;padding:4px 0}
.names{display:grid;grid-template-columns:repeat(5,1fr);gap:8px}.names input{width:100%}
small{color:var(--dim)}
@media(max-width:700px){.ants{grid-template-columns:repeat(3,1fr)}.map{grid-template-columns:repeat(4,1fr)}.names{grid-template-columns:1fr 1fr}}
</style></head><body>
<header><h1>ANTENNA SWITCH</h1><div id="st">connecting...</div></header>
<main>
<div class="ants" id="ants"></div>
<div class="row"><button id="bA">AUTO</button><button id="bM">MANUAL</button><span id="tx">ON AIR - switching on hold</span></div>
<h2>AUTO: antenna for each band (frequency from rigctld or N1MM UDP)</h2>
<div class="map" id="map"></div>
<h2>ANTENNA NAMES</h2>
<div class="names" id="names"></div>
<div class="row"><button id="bS">SAVE NAMES</button><small>IU6CWS antenna switch</small></div>
<h2>FREQUENCY SOURCE</h2>
<div class="row"><select id="rO"><option value="0">N1MM UDP (port 12060)</option><option value="1">rigctld (Hamlib)</option></select><input id="rH" maxlength="60" placeholder="IP address"><input id="rP" type="number" min="1" max="65535" style="width:90px"><button id="bR">SAVE</button><small id="rS"></small></div>
</main>
<script>
let S=null,built=false;
const $=i=>document.getElementById(i);
async function api(p){try{const r=await fetch(p,{cache:'no-store'});S=await r.json();draw();}catch(e){$('st').textContent='no connection';}}
function build(){
 let a='',m='',n='';
 for(let i=1;i<=5;i++){a+=`<div class="ant" id="a${i}" onclick="api('/api/select?ant=${i}')"><div class="n">${i}</div><div class="l" id="l${i}"></div><div class="b" id="b${i}"></div></div>`;
  n+=`<input id="n${i}" maxlength="15">`;}
 S.bands.forEach((b,i)=>{m+=`<div id="m${i}"><span>${b}</span><select id="s${i}" onchange="api('/api/map?band=${i}&ant='+this.value)"></select></div>`});
 $('ants').innerHTML=a;$('map').innerHTML=m;$('names').innerHTML=n;
 for(let i=1;i<=5;i++)$('n'+i).value=S.names[i-1];
 $('rO').value=S.rig.on?1:0;$('rH').value=S.rig.host;$('rP').value=S.rig.port;
 $('bR').onclick=()=>api('/api/rig?on='+$('rO').value+'&host='+encodeURIComponent($('rH').value.trim())+'&port='+$('rP').value);
 built=true;
}
function draw(){
 if(!built)build();
 const f=S.freq?(S.freq/1e6).toFixed(3)+' MHz':'---';
 $('st').innerHTML=`<b>${S.auto?'AUTO':'MANUAL'}</b> &nbsp; ${f} &nbsp; <b>${S.band||''}</b> &nbsp; ${S.radio||''}`;
 for(let i=1;i<=5;i++){
  const e=$('a'+i);e.className='ant'+(S.ant==i?' on':'')+(S.pending==i?' wait':'');
  $('l'+i).textContent=S.names[i-1];
  $('b'+i).textContent=S.bands.filter((b,k)=>S.map[k]==i).join(' ');
 }
 S.bands.forEach((b,i)=>{const s=$('s'+i);
  if(document.activeElement!==s){let o='<option value="0">-</option>';for(let k=1;k<=5;k++)o+=`<option value="${k}">${k} ${S.names[k-1]}</option>`;
   if(s.innerHTML!==o)s.innerHTML=o;s.value=S.map[i];}
  $('m'+i).className=(S.band==b)?'cur':'';});
 $('bA').className=S.auto?'sel':'';$('bM').className=S.auto?'':'sel';
 $('tx').style.display=S.tx?'inline-block':'none';
 $('rS').textContent=!S.rig.on?(S.freq?'receiving':'no frequency'):['not responding','connected - this radio does not report TX','connected'][S.rig.link];
}
$('bA').onclick=()=>api('/api/mode?auto=1');
$('bM').onclick=()=>api('/api/mode?auto=0');
$('bS').onclick=async()=>{for(let i=1;i<=5;i++)await fetch('/api/name?n='+i+'&v='+encodeURIComponent($('n'+i).value));api('/api/status');};
api('/api/status');setInterval(()=>api('/api/status'),1000);
</script></body></html>)HTML";

static const char WIFI_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Antenna Switch WiFi</title><style>body{background:#0e121a;color:#ebeef5;font-family:Helvetica,Arial;padding:24px}
input,button{font-size:18px;padding:10px;margin:8px 0;width:100%;max-width:360px;border-radius:8px;border:1px solid #30425c;background:#181e2a;color:#ebeef5}
button{background:#289650;font-weight:700}</style></head><body><h2 style="color:#ffb428">ANTENNA SWITCH - WiFi</h2>
<form method="POST" action="/wifi"><div>Network (SSID)</div><input name="s" maxlength="32"><div>Password</div><input name="p" type="password" maxlength="64">
<button type="submit">SAVE AND RESTART</button></form></body></html>)HTML";

static void webSetup() {
  server.on("/", HTTP_GET, []() {
    if (apMode) server.send_P(200, "text/html", WIFI_PAGE);
    else server.send_P(200, "text/html", PAGE);
  });
  server.on("/wifi", HTTP_GET, []() { server.send_P(200, "text/html", WIFI_PAGE); });
  server.on("/wifi", HTTP_POST, []() {
    cfgSsid = server.arg("s");
    cfgPass = server.arg("p");
    cfgSsid.trim();
    saveWifi();
    server.send(200, "text/html", "<body style='background:#0e121a;color:#ebeef5;font-family:Arial'><h2>Saved. Restarting...</h2></body>");
    delay(800);
    ESP.restart();
  });
  server.on("/api/status", HTTP_GET, []() { sendStatus(); });
  server.on("/api/select", HTTP_GET, []() {   // scelta manuale: passa anche in MANUAL
    int n = server.arg("ant").toInt();
    if (n < 1 || n > NUM_ANT) { sendStatus(400); return; }
    if (autoMode) { autoMode = false; saveState(); }
    bool ok = selectAnt(n);
    drawScreen();
    sendStatus(ok ? 200 : 409);
  });
  server.on("/api/mode", HTTP_GET, []() {
    setAuto(server.arg("auto") == "1");
    sendStatus();
  });
  server.on("/api/name", HTTP_GET, []() {
    int n = server.arg("n").toInt();
    if (n < 1 || n > NUM_ANT) { sendStatus(400); return; }
    String v = cleanName(server.arg("v"));
    if (!v.length()) v = "ANT " + String(n);
    if (v != antName[n - 1]) { antName[n - 1] = v; saveNames(); }
    sendStatus();
  });
  server.on("/api/map", HTTP_GET, []() {
    int b = server.arg("band").toInt(), a = server.arg("ant").toInt();
    if (!server.hasArg("band") || b < 0 || b >= NBAND || a < 0 || a > NUM_ANT) { sendStatus(400); return; }
    if (bandMap[b] != a) { bandMap[b] = a; saveMap(); }
    applyAuto();
    sendStatus();
  });
  // frequenza inviata da un altro programma (alternativa a MacLoggerDX): /api/freq?hz=14205000&tx=0
  server.on("/api/freq", HTTP_GET, []() {
    uint32_t hz = strtoul(server.arg("hz").c_str(), nullptr, 10);
    if (hz) onFrequency(hz, server.arg("tx") == "1", server.arg("radio"));
    sendStatus();
  });
  // trasmissione segnalata dal pannello (amplificatore in ON AIR): /api/tx?on=1, ripetuto ogni secondo
  server.on("/api/tx", HTTP_GET, []() {
    remTx = server.arg("on") == "1";
    remTxAt = millis();
    sendStatus();
  });
  server.on("/api/rig", HTTP_GET, []() {    // on=1 rigctld, on=0 messaggi UDP
    if (!server.hasArg("on") || !server.hasArg("host")) { sendStatus(400); return; }
    setRig(server.arg("on") == "1", server.arg("host"), server.arg("port").toInt());
    sendStatus();
  });
  server.onNotFound([]() { server.send(404, "text/plain", "not found"); });
  server.begin();
}

// ------------------------------------------------------------------ tasti
struct Btn { int pin; bool last; uint32_t t; };
static Btn bNext = {BTN_NEXT, true, 0}, bMode = {BTN_MODE, true, 0};

static bool pressed(Btn &b) {   // fronte di discesa con antirimbalzo
  bool v = digitalRead(b.pin);
  uint32_t now = millis();
  if (v != b.last && now - b.t > 40) {
    b.last = v;
    b.t = now;
    return !v;
  }
  return false;
}

// ------------------------------------------------------------------ avvio
static bool otaOn = false;

void setup() {
  Serial.begin(115200);
  // relè spenti prima di tutto, poi l'antenna memorizzata
  for (int i = 0; i < NUM_ANT; i++) { relayWrite(i, false); pinMode(RELAY_PIN[i], OUTPUT); relayWrite(i, false); }
  pinMode(BTN_NEXT, INPUT);          // la scheda ha gia' la resistenza di pull-up
  pinMode(BTN_MODE, INPUT_PULLUP);
  if (TX_INHIBIT_PIN >= 0) pinMode(TX_INHIBIT_PIN, INPUT);

  loadCfg();
  applyRelays();

  lcd.init();
  lcd.setRotation(1);   // orizzontale, 240x135
  lcd.setBrightness(200);

  // tasto GPIO35 premuto all'accensione = nuova configurazione WiFi
  bool forceAp = digitalRead(BTN_NEXT) == LOW;

  WiFi.setHostname(HOSTNAME);
  if (cfgSsid.length() && !forceAp) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);          // senza risparmio energetico arrivano anche i pacchetti broadcast
    WiFi.setAutoReconnect(true);
    WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
  } else {
    apMode = true;
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_NAME);
  }
  drawScreen();
  rigMux = xSemaphoreCreateMutex();
  webSetup();
  udp.begin(UDP_PORT);
  if (!apMode) xTaskCreatePinnedToCore(rigTask, "rig", 6144, nullptr, 1, nullptr, 0);
  Serial.println("Commutatore d'antenna IU6CWS pronto");
}

void loop() {
  server.handleClient();
  if (!apMode) {
    if (!otaOn && WiFi.status() == WL_CONNECTED) {
      ArduinoOTA.setHostname(HOSTNAME);
      ArduinoOTA.setPassword(OTA_PASS);
      ArduinoOTA.onStart([]() {
        lcd.fillScreen(TFT_BLACK);
        lcd.setFont(&fonts::FreeSansBold12pt7b);
        lcd.setTextColor(TFT_WHITE);
        lcd.drawString("UPDATING...", 120, 68);
      });
      ArduinoOTA.begin();          // avvia anche mDNS: antenna-switch.local
      MDNS.addService("http", "tcp", 80);
      otaOn = true;
      Serial.print("IP: ");
      Serial.println(WiFi.localIP());
    }
    if (otaOn) ArduinoOTA.handle();
    netLoop();
    udpLoop();
    rigLoop();
  }

  // commutazione rimasta in attesa: parte appena finisce la trasmissione
  if (pendingAnt && !isTx()) selectAnt(pendingAnt);

  if (pressed(bNext)) {
    if (autoMode) { autoMode = false; saveState(); }
    selectAnt(curAnt % NUM_ANT + 1);
    drawScreen();
  }
  if (pressed(bMode)) setAuto(!autoMode);
  delay(2);
}
