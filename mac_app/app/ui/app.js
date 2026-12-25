// Radio Station Control IU6CWS - interfaccia della app per Mac (stessa grafica del display 800x480)
// Tutto e' disegnato su un canvas di 800x480 punti, ingrandito per riempire la finestra.
// Lo stato arriva da rsc_app.py (/api/state), i comandi vanno a /api/cmd.
'use strict';

// roundRect per le versioni di Safari/WebKit che non lo hanno ancora (macOS 12)
if (!CanvasRenderingContext2D.prototype.roundRect) {
  CanvasRenderingContext2D.prototype.roundRect = function (x, y, w, h, r) {
    const a = Array.isArray(r) ? r : [r, r, r, r];
    const [tl, tr, br, bl] = a.length === 4 ? a : [a[0], a[0], a[0], a[0]];
    this.moveTo(x + tl, y); this.lineTo(x + w - tr, y); this.arcTo(x + w, y, x + w, y + tr, tr);
    this.lineTo(x + w, y + h - br); this.arcTo(x + w, y + h, x + w - br, y + h, br);
    this.lineTo(x + bl, y + h); this.arcTo(x, y + h, x, y + h - bl, bl);
    this.lineTo(x, y + tl); this.arcTo(x, y, x + tl, y, tl); this.closePath();
  };
}

const W = 800, H = 480;
const C = {
  bg: '#0e121a', panel: '#181e2a', ocean: '#0a1e3a', land: '#5ac86e', grid: '#30425c', txt: '#ebeef5', dim: '#8c96aa',
  amber: '#ffb428', red: '#c83232', green: '#289650', beam: '#50d2ff', btn: '#2c384e', btnb: '#46466e', ok: '#5adc78',
};
const FF = '"Helvetica Neue", Helvetica, Arial, sans-serif';
const F = (px, bold) => (bold ? 'bold ' : '') + px + 'px ' + FF;
const BANDN = ['160M', '80M', '60M', '40M', '30M', '20M', '17M', '15M', '12M', '10M', '6M', '4M', '2M', '70CM'];
const NAV_L = ['MAP', 'CLOCK', 'DX', 'TAURUS', 'METER', 'ANT'];
// come sul display: larghezze adatte alle scritte, barra da x = 396 a 796
const NAV_X = [396, 452, 531, 574, 665, 745], NAV_W = [53, 76, 40, 88, 77, 51], NAV_X0 = 396;
const MAP_CX = 240, MAP_CY = 240, MAP_R = 232, PX = 480;
const EARTH_KM = 6371, D2R = Math.PI / 180;

const cv = document.getElementById('cv');
const ctx = cv.getContext('2d');
let S = null;                 // ultimo stato dal programma
let cfg = null;               // impostazioni (dal programma)
let page = 0;
let toast = '', toastT = 0;
let hits = [];                // zone cliccabili del fotogramma attuale
let down = null;              // zona premuta
let modalOpen = false;
let MAP = null, DXCC = null;  // coste e paesi
let dxXY = [];
let mapImg = null, mapKey = '', mapAt = 0;

function say(s) { toast = s; toastT = Date.now(); }
function toastOn() { return toast && Date.now() - toastT < 6000; }

// ------------------------------------------------------------------ dimensioni della finestra
let scale = 1;
function fit() {
  const ww = window.innerWidth, wh = window.innerHeight;
  scale = Math.min(ww / W, wh / H);
  const dpr = window.devicePixelRatio || 1;
  cv.style.width = Math.floor(W * scale) + 'px';
  cv.style.height = Math.floor(H * scale) + 'px';
  cv.width = Math.round(W * scale * dpr);
  cv.height = Math.round(H * scale * dpr);
  ctx.setTransform(scale * dpr, 0, 0, scale * dpr, 0, 0);
  mapKey = '';
}
window.addEventListener('resize', fit);

// ------------------------------------------------------------------ disegno di base
function rr(x, y, w, h, r, fill, stroke, lw) {
  ctx.beginPath();
  ctx.roundRect(x, y, w, h, r);
  if (fill) { ctx.fillStyle = fill; ctx.fill(); }
  if (stroke) { ctx.strokeStyle = stroke; ctx.lineWidth = lw || 1; ctx.stroke(); }
}
function text(s, x, y, font, color, align, base) {
  ctx.font = font; ctx.fillStyle = color;
  ctx.textAlign = align || 'left'; ctx.textBaseline = base || 'middle';
  ctx.fillText(s, x, y);
}
function fitText(s, font, maxW) {
  ctx.font = font;
  while (s.length > 1 && ctx.measureText(s).width > maxW) s = s.slice(0, -1);
  return s;
}
function hit(x, y, w, h, o) { hits.push(Object.assign({ x, y, w, h }, o)); }
function isDown(id) { return down && down.id === id; }

// ------------------------------------------------------------------ pulsanti 3D (come include/ui3d.h del display)
function hexRGB(c) { const n = parseInt(c.slice(1), 16); return [(n >> 16) & 255, (n >> 8) & 255, n & 255]; }
// k < 1 scurisce, k > 1 schiarisce verso il bianco
function shade(c, k, a) {
  let [r, g, b] = hexRGB(c);
  if (k <= 1) { r *= k; g *= k; b *= k; } else { const t = (k - 1) * 0.55; r += (255 - r) * t; g += (255 - g) * t; b += (255 - b) * t; }
  return 'rgba(' + Math.round(r) + ',' + Math.round(g) + ',' + Math.round(b) + ',' + (a == null ? 1 : a) + ')';
}
// corpo in rilievo con riflesso e ombra; premuto: scende di 2 punti, luce invertita. Restituisce il centro verticale.
function btn3d(x, y, w, h, r, col, pr) {
  const bh = h - 3, by = pr ? y + 2 : y;
  r = Math.min(r, bh / 2);
  if (!pr) { rr(x + 1, y + 3, w - 1, bh, r, 'rgba(0,0,0,.55)'); rr(x + 2, y + 2, w - 3, bh, r, 'rgba(0,0,0,.30)'); }
  const g = ctx.createLinearGradient(0, by, 0, by + bh);
  if (pr) { g.addColorStop(0, shade(col, 0.80)); g.addColorStop(1, shade(col, 1.10)); }
  else { g.addColorStop(0, shade(col, 1.40)); g.addColorStop(0.46, shade(col, 1.16)); g.addColorStop(0.461, shade(col, 1.02)); g.addColorStop(1, shade(col, 0.78)); }
  rr(x, by, w, bh, r, g);
  if (!pr) { ctx.fillStyle = shade(col, 1.75, 0.9); ctx.fillRect(x + r * 0.6 + 1, by + 1, w - 2 * (r * 0.6 + 1), 1); }
  rr(x + .5, by + .5, w - 1, bh - 1, r, null, shade(col, 0.45));
  return by + bh / 2;
}
// campo incassato: ombra interna in alto, luce in basso
function well(x, y, w, h, r, col) {
  rr(x, y, w, h, r, shade(col, 0.55));
  rr(x + 1, y + 2, w - 2, h - 3, r, col);
  ctx.fillStyle = shade(col, 1.45); ctx.fillRect(x + r, y + h - 1, w - 2 * r, 1);
  rr(x + .5, y + .5, w - 1, h - 1, r, null, shade(col, 0.70));
}
// scritta chiara con una leggera ombra
function textSh(s, x, y, font, color, align, sh) {
  if (sh !== false) text(s, x + 1, y + 1, font, 'rgba(0,0,0,.85)', align);
  text(s, x, y, font, color, align);
}

// pulsante come sul display; o: {id, onDown, onUp, onClick, hold, color, font}
function button(x, y, w, h, label, o) {
  o = o || {};
  const pr = isDown(o.id);
  const cy = btn3d(x, y, w, h, o.r || 8, pr ? C.amber : (o.color || C.btn), pr);
  textSh(label, x + w / 2, cy - (o.prog != null ? 4 : 0), o.font || F(15, true), pr ? C.bg : (o.tc || C.txt), 'center', !pr);
  if (o.prog != null) { ctx.fillStyle = C.bg; ctx.fillRect(x + 8, y + h - 10, (w - 16) * Math.min(1, o.prog), 5); }
  if (o.id) hit(x, y, w, h, o);
}

function navBox(i) {
  if (page === 0) return { x: PX + 7 + (i % 3) * 106, y: 6 + Math.floor(i / 3) * 52, w: 100, h: 46 };
  return { x: NAV_X[i], y: 4, w: NAV_W[i], h: 42 };
}
function drawNav() {
  for (let i = 0; i < 6; i++) {
    const b = navBox(i), cur = page === i;
    const pr = isDown('nav' + i);
    const cy = btn3d(b.x, b.y, b.w, b.h, 8, cur || pr ? C.amber : C.btn, pr);
    textSh(NAV_L[i], b.x + b.w / 2, cy, F(page === 0 ? 19 : 14, true), cur || pr ? C.bg : C.txt, 'center', !(cur || pr));
    hit(b.x, b.y, b.w, b.h, { id: 'nav' + i, onClick: () => goPage(i) });
  }
}
// scritta di stato nell'intestazione, che non deve arrivare alla barra delle pagine
function hdrText(s, x, col) {
  ctx.font = F(28, true);
  const f = ctx.measureText(s).width > NAV_X0 - 8 - x ? F(20, true) : F(28, true);
  text(s, x, 26, f, col);
}
function title(s) {
  text(s, 24, 26, F(28, true), C.amber);
  ctx.fillStyle = C.grid; ctx.fillRect(24, 52, 752, 1);
}
function goPage(p) {
  page = p;
  if (p === 3) tzSet = 0;
  poll();
}

// ------------------------------------------------------------------ comandi
async function api(path, body) {
  try {
    const r = await fetch(path, body === undefined ? { cache: 'no-store' } : { method: 'POST', body: JSON.stringify(body) });
    return await r.json();
  } catch (e) { return { ok: false, msg: 'App backend not responding' }; }
}
async function cmd(o) { const r = await api('/api/cmd', o); if (!r.ok && r.msg) say(r.msg); return r; }
async function setCfg(o) { const r = await api('/api/config', o); if (r.cfg) { cfg = r.cfg; } return r; }

// ------------------------------------------------------------------ geografia
let myLat = 42, myLon = 14, sLat0 = 0, cLat0 = 1;
function locToLL(l) {
  l = (l || '').trim().toUpperCase();
  const n = l.length;
  if (![4, 6, 8].includes(n) || !/^[A-R]{2}[0-9]{2}([A-X]{2}([0-9]{2})?)?$/.test(l)) return null;
  let lon = (l.charCodeAt(0) - 65) * 20 - 180 + (+l[2]) * 2, lat = (l.charCodeAt(1) - 65) * 10 - 90 + (+l[3]);
  if (n === 4) return [lat + .5, lon + 1];
  lon += (l.charCodeAt(4) - 65) * (2 / 24); lat += (l.charCodeAt(5) - 65) * (1 / 24);
  if (n === 6) return [lat + .5 / 24, lon + 1 / 24];
  return [lat + (+l[7]) / 240 + .5 / 240, lon + (+l[6]) * (2 / 240) + 1 / 240];
}
function fmtLoc(l) { l = (l || '').trim().toUpperCase(); return l.length >= 6 ? l.slice(0, 4) + l.slice(4, 6).toLowerCase() + l.slice(6) : l; }
function setCenter(lat, lon) { myLat = lat; myLon = lon; sLat0 = Math.sin(lat * D2R); cLat0 = Math.cos(lat * D2R); }
function azDist(lat, lon) {
  const p2 = lat * D2R, dl = (lon - myLon) * D2R, s2 = Math.sin(p2), c2 = Math.cos(p2), cdl = Math.cos(dl);
  let cc = sLat0 * s2 + cLat0 * c2 * cdl; cc = Math.max(-1, Math.min(1, cc));
  let az = Math.atan2(Math.sin(dl) * c2, cLat0 * s2 - sLat0 * c2 * cdl) / D2R;
  if (az < 0) az += 360;
  return [az, Math.acos(cc)];
}
function polar(az, r) { const a = az * D2R; return [MAP_CX + Math.round(r * Math.sin(a)), MAP_CY - Math.round(r * Math.cos(a))]; }
function proj(lat, lon) { const [az, c] = azDist(lat, lon); return polar(az, MAP_R * c / Math.PI); }

function sunPos() {
  const d = new Date(), n = (Date.UTC(d.getUTCFullYear(), d.getUTCMonth(), d.getUTCDate()) - Date.UTC(d.getUTCFullYear(), 0, 0)) / 864e5;
  const h = d.getUTCHours() + d.getUTCMinutes() / 60 + d.getUTCSeconds() / 3600;
  const lat = -23.44 * Math.cos(2 * Math.PI / 365 * (n + 10));
  const b = 2 * Math.PI * (n - 81) / 364, eot = 9.87 * Math.sin(2 * b) - 7.53 * Math.cos(b) - 1.5 * Math.sin(b);
  let lon = -15 * (h - 12 + eot / 60);
  while (lon < -180) lon += 360; while (lon > 180) lon -= 360;
  return [lat, lon];
}

// ------------------------------------------------------------------ grafica 3D della mappa (come include/map3d.h del display)
// Globo ombreggiato, continenti pieni in rilievo, zona notte morbida, cornice metallica.
const clamp = (v, a, b) => v < a ? a : v > b ? b : v;
const smooth = (e0, e1, x) => { const t = clamp((x - e0) / (e1 - e0), 0, 1); return t * t * (3 - 2 * t); };
const LW = 1440, LH = 720;          // continenti in lat/lon a 0.25 gradi
let landLL = null;
function buildLandRaster() {
  landLL = new Uint8Array(LW * LH);
  const pts = MAP.pts, seg = MAP.seg, xs = [];
  for (let j = 0; j < LH; j++) {
    const lat = 90 - (j + 0.5) * 0.25;
    xs.length = 0;
    for (let s = 0; s + 1 < seg.length; s++) {
      const a = seg[s], z = seg[s + 1];
      if (z - a < 3) continue;
      for (let i = a; i < z; i++) {
        const k = i + 1 < z ? i + 1 : a;
        const la1 = pts[i][0] / 100, lo1 = pts[i][1] / 100, la2 = pts[k][0] / 100, lo2 = pts[k][1] / 100;
        if ((la1 > lat) !== (la2 > lat)) xs.push(lo1 + (lat - la1) * (lo2 - lo1) / (la2 - la1));
      }
    }
    xs.sort((a, b) => a - b);
    for (let q = 0; q + 1 < xs.length; q += 2) {
      const i0 = Math.max(0, Math.ceil((xs[q] + 180) * 4 - 0.5)), i1 = Math.min(LW - 1, Math.floor((xs[q + 1] + 180) * 4 - 0.5));
      landLL.fill(1, j * LW + i0, j * LW + i1 + 1);
    }
  }
}
function landAt(lat, lon) {
  lon = ((lon + 180) % 360 + 360) % 360 - 180;
  const i = clamp(Math.floor((lon + 180) * 4), 0, LW - 1), j = clamp(Math.floor((90 - lat) * 4), 0, LH - 1);
  return landLL[j * LW + i];
}
// maschera proiettata (0 fuori, 1 mare, 2 terra) a k punti per unita': si rifa' solo se cambia il locatore
let pmask = null, pmaskKey = '';
function buildProjMask(k) {
  const N = 480 * k, cx = MAP_CX * k, cy = MAP_CY * k, R = MAP_R * k, s0 = sLat0, c0 = cLat0;
  pmask = new Uint8Array(N * N);
  for (let y = 0; y < N; y++) for (let x = 0; x < N; x++) {
    const dx = x + 0.5 - cx, dy = y + 0.5 - cy, r = Math.hypot(dx, dy);
    if (r > R + 0.5) continue;
    const c = r / R * Math.PI, sa = r > 0 ? dx / r : 0, ca = r > 0 ? -dy / r : 1, sc = Math.sin(c), cc = Math.cos(c);
    const sl = clamp(s0 * cc + c0 * sc * ca, -1, 1);
    const lat = Math.asin(sl) / D2R, lon = myLon + Math.atan2(sa * sc * c0, cc - s0 * sl) / D2R;
    pmask[y * N + x] = landAt(lat, lon) ? 2 : 1;
  }
}

// mappa di sfondo in un canvas a parte: si rifa' quando cambia il locatore o ogni 10 minuti
function renderMap() {
  const k = 2;   // il doppio dei punti: nitida anche sullo schermo Retina
  const N = 480 * k, cx = MAP_CX * k, cy = MAP_CY * k, R = MAP_R * k, BEZ = 6 * k, RO = R + BEZ;
  if (!landLL) buildLandRaster();
  const key = myLat + ',' + myLon + ',' + k;
  if (pmaskKey !== key) { buildProjMask(k); pmaskKey = key; }
  const mk = (x, y) => (x < 0 || y < 0 || x >= N || y >= N) ? 0 : pmask[y * N + x];
  // sole
  const [sa0, so0] = sunPos(), la = myLat * D2R, lo = myLon * D2R, sa = sa0 * D2R, so = so0 * D2R;
  const Sv = [Math.cos(sa) * Math.cos(so), Math.cos(sa) * Math.sin(so), Math.sin(sa)];
  const cs = Math.cos(la) * Math.cos(lo) * Sv[0] + Math.cos(la) * Math.sin(lo) * Sv[1] + Math.sin(la) * Sv[2];
  const ns = -Math.sin(la) * Math.cos(lo) * Sv[0] - Math.sin(la) * Math.sin(lo) * Sv[1] + Math.cos(la) * Sv[2];
  const es = -Math.sin(lo) * Sv[0] + Math.cos(lo) * Sv[1];
  // luce in alto a sinistra
  let Lx = -0.42, Ly = -0.56, Lz = 0.71, ln = Math.hypot(Lx, Ly, Lz); Lx /= ln; Ly /= ln; Lz /= ln;
  let Hx = Lx, Hy = Ly, Hz = Lz + 1; ln = Math.hypot(Hx, Hy, Hz); Hx /= ln; Hy /= ln; Hz /= ln;
  const rings = [5000, 10000, 15000].map(km => R * km / 20015);
  const bg = [14, 18, 26];
  const c = document.createElement('canvas'); c.width = N; c.height = N;
  const g = c.getContext('2d');
  const img = g.createImageData(N, N), px = img.data;
  for (let y = 0; y < N; y++) for (let x = 0; x < N; x++) {
    const dx = x + 0.5 - cx, dy = y + 0.5 - cy, r = Math.hypot(dx, dy);
    // sfondo con l'ombra del globo
    const sh = 1 - 0.55 * (1 - smooth(RO - 4 * k, RO + 12 * k, Math.hypot(dx - 4 * k, dy - 7 * k)));
    let fr = bg[0] * sh, fg = bg[1] * sh, fb = bg[2] * sh;
    if (r < RO + 1) {   // cornice metallica
      const nx = r > 0 ? dx / r : 0, ny = r > 0 ? dy / r : 0;
      const l = -(nx * -0.6 + ny * -0.8), t = clamp((r - R) / BEZ, 0, 1), prof = 1 - 2 * t;
      const m = 118 + 62 * l * prof + 34 * (1 - Math.abs(2 * t - 1)) - 20 * ny;
      const a = clamp(RO + 0.5 - r, 0, 1);
      fr += (m * 0.86 - fr) * a; fg += (m * 0.93 - fg) * a; fb += (m * 1.06 - fb) * a;
    }
    if (r < R + 0.5) {
      const rn = r / R, nx = dx / R, ny = dy / R, nz = Math.sqrt(clamp(1 - rn * rn, 0, 1));
      const dif = clamp(nx * Lx + ny * Ly + nz * Lz, 0, 1);
      const spec = Math.pow(clamp(nx * Hx + ny * Hy + nz * Hz, 0, 1), 32);
      const v = pmask[y * N + x];
      let gr, gg, gb;
      if (v === 2) {   // terra in rilievo
        let emb = 0;
        if (mk(x - k, y - k) === 1 || mk(x - 2 * k, y - 2 * k) === 1) emb += 0.38;
        if (mk(x + k, y + k) === 1 || mk(x + 2 * k, y + 2 * k) === 1) emb -= 0.42;
        const kk = (0.38 + 0.78 * dif) * (1 + emb);
        gr = 70 * kk + 25 * spec; gg = 150 * kk + 30 * spec; gb = 92 * kk + 25 * spec;
      } else {         // mare
        const kk = Math.pow(dif, 1.25);
        gr = 4 + 16 * kk; gg = 18 + 58 * kk; gb = 44 + 104 * kk;
        const o = 2 * k;
        if (mk(x + o, y) === 2 || mk(x - o, y) === 2 || mk(x, y + o) === 2 || mk(x, y - o) === 2) { gr += 8; gg += 22; gb += 22; }
        gr += 70 * spec; gg += 95 * spec; gb += 120 * spec;
      }
      for (const rq of rings) {
        const e = Math.abs(r - rq);
        if (e < 1.2 * k) { const a = 0.22 * (1 - e / (1.2 * k)); gr += (150 - gr) * a; gg += (200 - gg) * a; gb += (255 - gb) * a; }
      }
      // notte morbida con "grey line"
      const cc = rn * Math.PI;
      let d = Math.cos(cc) * cs;
      if (r > 0) d += Math.sin(cc) * ((-dy / r) * ns + (dx / r) * es);
      const nf = smooth(0.06, -0.10, d), gl = 0.6 * (1 - clamp(Math.abs(d + 0.02) / 0.07, 0, 1));
      gr = gr * (1 - 0.66 * nf) + 2 * nf + 26 * gl * gl;
      gg = gg * (1 - 0.62 * nf) + 6 * nf + 12 * gl * gl;
      gb = gb * (1 - 0.50 * nf) + 20 * nf;
      if (rn > 0.86) { const a = ((rn - 0.86) / 0.14) ** 2; gr += 16 * a; gg += 70 * a; gb += 135 * a; }
      const a = clamp(R + 0.5 - r, 0, 1);
      fr += (gr - fr) * a; fg += (gg - fg) * a; fb += (gb - fb) * a;
    }
    const o = (y * N + x) * 4;
    px[o] = fr; px[o + 1] = fg; px[o + 2] = fb; px[o + 3] = 255;
  }
  g.putImageData(img, 0, 0);
  g.scale(k, k);
  g.lineCap = 'round';
  // raggi ogni 30 gradi
  for (let a = 0; a < 360; a += 30) {
    const [x0, y0] = polarF(a, 16), [x1, y1] = polarF(a, MAP_R - 30);
    g.strokeStyle = 'rgba(150,200,255,' + (a % 90 ? 0.13 : 0.22) + ')'; g.lineWidth = 1;
    g.beginPath(); g.moveTo(x0, y0); g.lineTo(x1, y1); g.stroke();
  }
  // tacche sul bordo, con ombra
  for (let a = 0; a < 360; a += 5) {
    const l = a % 30 === 0 ? 11 : a % 10 === 0 ? 7 : 4, w = a % 30 ? 1.2 : 2;
    const [x0, y0] = polarF(a, MAP_R - 1), [x1, y1] = polarF(a, MAP_R - 1 - l);
    g.lineWidth = w; g.lineCap = 'butt';
    g.strokeStyle = 'rgba(0,0,0,.45)'; g.beginPath(); g.moveTo(x0 + 0.7, y0 + 1); g.lineTo(x1 + 0.7, y1 + 1); g.stroke();
    g.strokeStyle = 'rgba(225,235,250,' + (a % 10 ? 0.55 : 0.9) + ')'; g.beginPath(); g.moveTo(x0, y0); g.lineTo(x1, y1); g.stroke();
  }
  // numeri dei gradi
  g.textAlign = 'center'; g.textBaseline = 'middle';
  for (let a = 0; a < 360; a += 30) {
    const [x, y] = polarF(a, MAP_R - 22), nm = { 0: 'N', 90: 'E', 180: 'S', 270: 'W' }[a];
    g.font = nm ? F(14, true) : F(10, true);
    g.fillStyle = '#000'; g.fillText(nm || String(a), x + 1, y + 1);
    g.fillStyle = nm ? C.txt : '#bed2eb'; g.fillText(nm || String(a), x, y);
  }
  // paesi
  g.font = F(9, true); g.textAlign = 'left';
  dxXY = DXCC.map(d => proj(d[2] / 100, d[3] / 100));
  DXCC.forEach((d, i) => {
    if (!d[4]) return;
    const [x, y] = dxXY[i];
    dot3d(g, x, y, 2.2, [255, 180, 40]);
    g.fillStyle = '#000'; g.fillText(d[0], x + 6, y + 1);
    g.fillStyle = C.amber; g.fillText(d[0], x + 5, y);
  });
  dot3d(g, MAP_CX, MAP_CY, 4, [220, 40, 50]);
  g.font = F(15, true); g.textBaseline = 'top';
  g.fillStyle = '#000'; g.fillText(fmtLoc(cfg.locator), 7, 6);
  g.fillStyle = C.txt; g.fillText(fmtLoc(cfg.locator), 6, 5);
  mapImg = c; mapAt = Date.now();
}

function polarF(az, r) { const a = az * D2R; return [MAP_CX + r * Math.sin(a), MAP_CY - r * Math.cos(a)]; }
const rgba = (c, a) => 'rgba(' + c[0] + ',' + c[1] + ',' + c[2] + ',' + a + ')';
// punto con alone e riflesso (paesi e spot)
function dot3d(g, x, y, rad, c) {
  g.fillStyle = 'rgba(0,0,0,.55)'; g.beginPath(); g.arc(x + 0.8, y + 1.2, rad + 0.6, 0, 7); g.fill();
  g.fillStyle = rgba(c, 0.18); g.beginPath(); g.arc(x, y, rad + 2.5, 0, 7); g.fill();
  g.fillStyle = rgba(c, 1); g.beginPath(); g.arc(x, y, rad, 0, 7); g.fill();
  g.fillStyle = 'rgba(255,255,255,.55)'; g.beginPath(); g.arc(x - rad * 0.3, y - rad * 0.35, rad * 0.45, 0, 7); g.fill();
}
function tri(g, a, b, c, col) { g.fillStyle = col; g.beginPath(); g.moveTo(a[0], a[1]); g.lineTo(b[0], b[1]); g.lineTo(c[0], c[1]); g.closePath(); g.fill(); }

// bersaglio: linea tratteggiata ambra, mirino sul punto e indice sulla cornice
function drawTarget(g, az, havePt, px, py) {
  const [ex, ey] = polarF(az, MAP_R - 4), [sx, sy] = polarF(az, 16);
  g.save();
  g.lineCap = 'butt'; g.setLineDash([7, 6]); g.lineWidth = 2;
  g.strokeStyle = 'rgba(0,0,0,.35)'; g.beginPath(); g.moveTo(sx + 1, sy + 1.5); g.lineTo(ex + 1, ey + 1.5); g.stroke();
  g.strokeStyle = 'rgba(255,186,50,.95)'; g.beginPath(); g.moveTo(sx, sy); g.lineTo(ex, ey); g.stroke();
  g.setLineDash([]);
  if (havePt) {
    g.lineWidth = 2; g.strokeStyle = 'rgba(0,0,0,.35)'; g.beginPath(); g.arc(px + 1, py + 1.5, 7, 0, 7); g.stroke();
    g.lineWidth = 1.8; g.strokeStyle = '#ffba32'; g.beginPath(); g.arc(px, py, 7, 0, 7); g.stroke();
    g.lineWidth = 1.4; g.beginPath();
    g.moveTo(px - 11, py); g.lineTo(px - 4, py); g.moveTo(px + 4, py); g.lineTo(px + 11, py);
    g.moveTo(px, py - 11); g.lineTo(px, py - 4); g.moveTo(px, py + 4); g.lineTo(px, py + 11); g.stroke();
    g.fillStyle = '#ffdc78'; g.beginPath(); g.arc(px, py, 1.8, 0, 7); g.fill();
  }
  tri(g, polarF(az, MAP_R - 2), polarF(az - 2.2, MAP_R + 6.5), polarF(az + 2.2, MAP_R + 6.5), '#ffba32');
  g.restore();
}

// lancetta d'antenna: fascio traslucido, ombra, due facce (una in luce), coda metallica, mozzo a cupola
const BEAM_FAN = true;   // false = solo lancetta, senza fascio
function drawNeedle(g, az) {
  const R = MAP_R, cx = MAP_CX, cy = MAP_CY, FAN = 15, TAIL = 36, NW = 8;
  const ux = Math.sin(az * D2R), uy = -Math.cos(az * D2R), vx = -uy, vy = ux;
  const tip = [cx + ux * (R - 10), cy + uy * (R - 10)], tail = [cx - ux * TAIL, cy - uy * TAIL];
  const rgt = [cx + vx * NW, cy + vy * NW], lft = [cx - vx * NW, cy - vy * NW], ctr = [cx, cy];
  const th = (az - 90) * D2R;
  g.save();
  if (BEAM_FAN) {
    for (const [f, a0] of [[FAN + 3, 0.10], [FAN, 0.20]]) {
      const gr = g.createRadialGradient(cx, cy, 14, cx, cy, R);
      gr.addColorStop(0, 'rgba(70,210,255,0)'); gr.addColorStop(0.08, rgba([70, 210, 255], a0 * 1.5));
      gr.addColorStop(1, rgba([70, 210, 255], a0 * 0.35));
      g.fillStyle = gr; g.beginPath(); g.moveTo(cx, cy); g.arc(cx, cy, R - 1, th - f * D2R, th + f * D2R); g.closePath(); g.fill();
    }
  }
  // ombra
  g.fillStyle = 'rgba(0,0,0,.42)';
  g.beginPath(); g.moveTo(tip[0] + 5, tip[1] + 7); g.lineTo(rgt[0] + 5, rgt[1] + 7); g.lineTo(tail[0] + 5, tail[1] + 7); g.lineTo(lft[0] + 5, lft[1] + 7); g.closePath(); g.fill();
  g.beginPath(); g.arc(cx + 5, cy + 7, 13, 0, 7); g.fill();
  // facce: la luce viene dall'alto a sinistra
  const lr = clamp(0.5 + 0.5 * (vx * -0.6 + vy * -0.8), 0, 1), kr = 0.45 + 0.55 * lr, kl = 0.45 + 0.55 * (1 - lr);
  const col = (k, a, b, c, d, e, f) => 'rgb(' + Math.round(a + b * k) + ',' + Math.round(c + d * k) + ',' + Math.round(e + f * k) + ')';
  tri(g, ctr, tip, rgt, col(kr, 70, 110, 150, 95, 200, 55));
  tri(g, ctr, tip, lft, col(kl, 70, 110, 150, 95, 200, 55));
  tri(g, ctr, tail, rgt, col(kr, 70, 90, 76, 92, 88, 96));
  tri(g, ctr, tail, lft, col(kl, 70, 90, 76, 92, 88, 96));
  g.lineCap = 'round';
  g.strokeStyle = 'rgba(235,250,255,.75)'; g.lineWidth = 1; g.beginPath(); g.moveTo(cx, cy); g.lineTo(tip[0], tip[1]); g.stroke();
  g.strokeStyle = 'rgba(10,40,70,.55)'; g.lineWidth = 0.8;
  g.beginPath(); g.moveTo(rgt[0], rgt[1]); g.lineTo(tip[0], tip[1]); g.lineTo(lft[0], lft[1]); g.stroke();
  // punta luminosa
  g.fillStyle = 'rgba(120,230,255,.25)'; g.beginPath(); g.arc(tip[0], tip[1], 6, 0, 7); g.fill();
  g.fillStyle = '#e6faff'; g.beginPath(); g.arc(tip[0], tip[1], 2.4, 0, 7); g.fill();
  // indice sulla cornice
  const a1 = polarF(az, R - 3), b1 = polarF(az - 2.6, R + 6.5), c1 = polarF(az + 2.6, R + 6.5);
  tri(g, [a1[0] + 1.5, a1[1] + 2], [b1[0] + 1.5, b1[1] + 2], [c1[0] + 1.5, c1[1] + 2], 'rgba(0,0,0,.45)');
  tri(g, a1, b1, c1, '#50d7ff');
  // mozzo metallico
  const hg = g.createRadialGradient(cx - 4, cy - 5, 0.5, cx, cy, 12.5);
  hg.addColorStop(0, '#ffffff'); hg.addColorStop(0.25, '#c9ced8'); hg.addColorStop(0.75, '#5a606c'); hg.addColorStop(1, '#262a32');
  g.fillStyle = hg; g.beginPath(); g.arc(cx, cy, 12.5, 0, 7); g.fill();
  g.fillStyle = '#961419'; g.beginPath(); g.arc(cx, cy, 3.6, 0, 7); g.fill();
  g.fillStyle = 'rgba(255,120,120,.9)'; g.beginPath(); g.arc(cx - 0.9, cy - 1.1, 1.6, 0, 7); g.fill();
  g.restore();
}

// ------------------------------------------------------------------ rotore
let tgt = null;               // {bear, km, pfx, name, lp, x, y}
let cmdAz = null;
let holdRot = false, homeT = 0, homeDone = false;
const curAz = () => (S && S.rot.ok && S.rot.az != null) ? S.rot.az : null;
function physFor(b) {
  const c = curAz();
  if (c == null) return b;
  return (b + 360 <= 450 && Math.abs(b + 360 - c) < Math.abs(b - c)) ? b + 360 : b;
}
async function goAz(p) {
  if (p < 0 || p > 450) { say('Direction must be 0 to 450'); return; }
  const r = await cmd({ t: 'rot', cmd: 'P ' + p.toFixed(1) + ' 0' });
  if (r.ok) { cmdAz = p; say('Rotating to ' + Math.round(p) + ' deg'); }
}
function setTargetPoint(bear, km, pfx, name, x, y) { tgt = { bear, km, pfx: pfx || '', name: name || '', lp: false, x: x == null ? -1 : x, y }; }

function mapDots() {
  const out = [];
  if (!S || !S.cx.ok) return out;
  const mask = cfg.bands;
  for (const q of S.cx.spots) {
    if (out.length >= 30) break;
    if ((q.st !== 'N' && q.st !== 'B') || q.b < 0 || !((mask >> q.b) & 1)) continue;
    const rr2 = Math.min(MAP_R * q.km / 20015, MAP_R - 6);
    const [x, y] = polar(q.az, rr2);
    if (out.some(d => Math.abs(d.x - x) < 6 && Math.abs(d.y - y) < 6)) continue;
    out.push(Object.assign({ x, y }, q));
  }
  return out;
}

function mapClick(x, y) {
  const dx = x - MAP_CX, dy = y - MAP_CY, r = Math.hypot(dx, dy);
  if (r > MAP_R) return;
  let sb = null, sd = 14 * 14;
  for (const d of mapDots()) { const e = (d.x - x) ** 2 + (d.y - y) ** 2; if (e < sd) { sd = e; sb = d; } }
  if (sb) {
    setTargetPoint(sb.az % 360, sb.km, sb.call, sb.name, sb.x, sb.y);
    say('Spot ' + sb.call + '  ' + sb.freq.toFixed(1) + ' kHz - press ROTATE');
    return;
  }
  let best = -1, bd = 18 * 18;
  dxXY.forEach(([px, py], i) => { const e = (px - x) ** 2 + (py - y) ** 2; if (e < bd) { bd = e; best = i; } });
  if (best >= 0) {
    const d = DXCC[best], [az, c] = azDist(d[2] / 100, d[3] / 100);
    setTargetPoint(az, c * EARTH_KM, d[0], d[1], dxXY[best][0], dxXY[best][1]);
  } else {
    let az = Math.atan2(dx, -dy) / D2R; if (az < 0) az += 360;
    setTargetPoint(az, r / MAP_R * Math.PI * EARTH_KM, '', '', x, y);
  }
}

function drawMapPage() {
  const key = cfg.locator + '|' + scale;
  if (!mapImg || mapKey !== key || Date.now() - mapAt > 600000) { const ll = locToLL(cfg.locator) || [42.4, 14.6]; setCenter(ll[0], ll[1]); renderMap(); mapKey = key; }
  ctx.drawImage(mapImg, 0, 0, 480, 480);
  hit(0, 0, 480, 480, { id: 'map', onClick: (x, y) => mapClick(x, y) });
  // spot del cluster
  ctx.font = F(9, true); ctx.textAlign = 'left'; ctx.textBaseline = 'middle';
  for (const d of mapDots()) {
    const nw = d.st === 'N';
    dot3d(ctx, d.x, d.y, 4, nw ? [110, 255, 150] : [255, 180, 40]);
    if (nw) { ctx.fillStyle = '#000'; ctx.fillText(d.call, d.x + 10, d.y + 1); ctx.fillStyle = '#6eff96'; ctx.fillText(d.call, d.x + 9, d.y); }
  }
  // bersaglio
  if (tgt) drawTarget(ctx, tgt.bear, tgt.x >= 0 && !tgt.lp, tgt.x, tgt.y);
  // antenna
  const az = curAz();
  if (az != null) drawNeedle(ctx, az % 360);
  // velocita' del rotore
  button(6, 434, 100, 40, cfg.speed ? 'SPEED ' + cfg.speed : 'SPEED --', { id: 'speed', onClick: () => setCfg({ speed: (cfg.speed + 1) % 5 }) });
  // indicatore dell'amplificatore
  const st = ampFresh() ? S.amp.st : null;
  if (st && (st.tx || st.op)) {
    btn3d(388, 436, 88, 40, 8, st.tx ? C.red : '#146432');
    text(st.tx ? 'ON AIR' : 'AMP', 432, 447, F(15, true), C.txt, 'center');
    text(st.tx ? st.pout + ' W' : 'READY', 432, 465, F(15, true), C.txt, 'center');
  }

  // pannello di destra
  ctx.fillStyle = C.panel; ctx.fillRect(PX, 0, 320, 480);
  drawNav();
  drawInfo(PX, 112);
  const bw = 100, bh = 52, gx = 6, gy = 7, x0 = PX + 7, y0 = 304;
  const bx = i => x0 + (i % 3) * (bw + gx), by = i => y0 + Math.floor(i / 3) * (bh + gy);
  button(bx(0), by(0), bw, bh, '<< CCW', { id: 'ccw', onDown: () => rotHold('M 8 -1'), onUp: rotRelease });
  button(bx(1), by(1), bw, bh, 'STOP', { id: 'stop', color: C.red, onClick: async () => { if ((await cmd({ t: 'rot', cmd: 'S' })).ok) { cmdAz = null; say('STOP'); } } });
  button(bx(2), by(2), bw, bh, 'CW >>', { id: 'cw', onDown: () => rotHold('M 16 -1'), onUp: rotRelease });
  button(bx(3), by(3), bw, bh, 'ROTATE', { id: 'go', color: C.green, onClick: () => tgt ? goAz(physFor(tgt.bear)) : say('Pick a target on the map first') });
  button(bx(4), by(4), bw, bh, 'SP / LP', { id: 'lp', onClick: () => { if (tgt) { tgt.bear = (tgt.bear + 180) % 360; tgt.km = 40030 - tgt.km; tgt.lp = !tgt.lp; } } });
  button(bx(5), by(5), bw, bh, 'DEGREES', { id: 'deg', onClick: degreesDialog });
  let hl = cfg.home < 0 ? 'HOME (hold 3 s)' : 'HOME  ' + Math.round(cfg.home) + ' deg', prog = null;
  if (homeT && !homeDone) { prog = (Date.now() - homeT) / 3000; if (prog >= 1) homeSave(); }
  button(bx(6), by(6), 2 * bw + gx, bh, hl, { id: 'home', color: C.btnb, prog, onDown: () => { homeT = Date.now(); homeDone = false; }, onUp: homeRelease });
  button(x0 + 2 * (bw + gx), by(7), bw, bh, 'SETUP', { id: 'set', color: C.btnb, onClick: setupDialog });
}
async function rotHold(c) { const r = await cmd({ t: 'rot', cmd: c }); if (r.ok) { holdRot = true; cmdAz = null; } }
async function rotRelease() { if (holdRot) { holdRot = false; await cmd({ t: 'rot', cmd: 'S' }); } }
async function homeSave() {
  homeDone = true;
  const c = curAz();
  if (c == null) { say('Rotor position unknown: HOME not saved'); return; }
  await setCfg({ home: c });
  say('HOME saved: ' + Math.round(c) + ' deg');
}
function homeRelease() {
  const was = homeT; homeT = 0;
  if (!was || homeDone) return;
  if (cfg.home < 0) { say('Hold HOME 3 s to save the position'); return; }
  setTargetPoint(cfg.home % 360, 0, 'HOME', '', -1);
  goAz(cfg.home);
}

function drawInfo(x0, y0) {
  const az = curAz();
  ctx.save(); ctx.translate(x0, y0);
  let s, c;
  if (!S) { s = 'Starting...'; c = C.amber; }
  else if (!S.rot.ok) { s = 'Rotor bridge ' + cfg.host + ':' + cfg.rot_port + ' - no connection'; c = C.red; }
  else if (az == null) { s = 'Bridge ok - GS-232 not responding'; c = C.amber; }
  else { s = 'Rotor bridge ' + cfg.host + ' - connected'; c = '#5adc78'; }
  text(fitText(s, F(13), 304), 8, 9, F(13), c);
  text('ANTENNA', 8, 30, F(15), C.dim);
  text(az == null ? '---' : String(Math.round(az % 360) % 360), 150, 64, F(56, true), az == null ? C.dim : C.beam, 'right');
  ctx.strokeStyle = az == null ? C.dim : C.beam; ctx.lineWidth = 2; ctx.beginPath(); ctx.arc(162, 46, 5.5, 0, 7); ctx.stroke();
  if (az != null && az > 360) text('OVERLAP ' + Math.round(az), 178, 50, F(15), C.amber);
  if (cmdAz != null && az != null && Math.abs(cmdAz - az) > 3) text('to ' + Math.round(cmdAz % 360), 178, 74, F(15), C.amber);
  if (cmdAz != null && az != null && Math.abs(cmdAz - az) <= 1) cmdAz = null;
  ctx.fillStyle = C.grid; ctx.fillRect(8, 90, 304, 1);
  text('TARGET', 8, 104, F(15), C.dim);
  if (!tgt) text('tap the map', 8, 128, F(15), C.dim);
  else {
    let t = tgt.pfx ? (tgt.pfx + '  ' + tgt.name) : 'map point';
    if (tgt.lp) t = 'LP: ' + t;
    text(fitText(t, F(15, true), 210), 100, 104, F(15, true), C.amber);
    text(Math.round(tgt.bear) % 360 + ' deg   ' + Math.round(tgt.km) + ' km', 8, 132, F(20), C.txt);
  }
  if (toastOn()) text(fitText(toast, F(13), 304), 8, 162, F(13), C.txt);
  ctx.restore();
}

// ------------------------------------------------------------------ pagina CLOCK
const GIORNI = ['SUN', 'MON', 'TUE', 'WED', 'THU', 'FRI', 'SAT'];
const p2 = n => String(n).padStart(2, '0');
// pulsante giallo "Buy me a Coffee": apre la pagina Ko-fi di IU6CWS nel browser
function openKofi() { api('/api/kofi', {}); }
function coffeeButton(x, y, w, h) {
  const pr = isDown('kofi'), cy = btn3d(x, y, w, h, 18, '#ffdd00', pr);
  text('\u2615 Buy me a Coffee', x + w / 2, cy, F(16, true), '#000000', 'center');
  hit(x, y, w, h, { id: 'kofi', onClick: openKofi });
}
function drawClock() {
  ctx.fillStyle = C.bg; ctx.fillRect(0, 0, W, H);
  text(cfg.call, 24, 36, F(40, true), C.amber, 'left');
  ctx.font = F(40, true); const w = ctx.measureText(cfg.call).width;
  ctx.font = F(40, true);
  const big = 24 + w + 24 + ctx.measureText(cfg.name || '').width < NAV_X0 - 8;
  text(cfg.name || '', 24 + w + 24, big ? 36 : 40, F(big ? 40 : 28, true), C.dim, 'left');
  drawNav();
  ctx.fillStyle = C.grid; ctx.fillRect(24, 66, 752, 1); ctx.fillRect(24, 244, 752, 1);
  text('UTC', 24, 134, F(28, true), C.dim); text('LOCAL', 24, 296, F(28, true), C.dim);
  const d = new Date();
  text(p2(d.getUTCHours()) + ':' + p2(d.getUTCMinutes()) + ':' + p2(d.getUTCSeconds()), 400, 132, F(104, true), C.beam, 'center');
  text(GIORNI[d.getUTCDay()] + '  ' + p2(d.getUTCDate()) + '-' + p2(d.getUTCMonth() + 1) + '-' + d.getUTCFullYear(), 400, 206, F(28), C.dim, 'center');
  text(p2(d.getHours()) + ':' + p2(d.getMinutes()) + ':' + p2(d.getSeconds()), 400, 292, F(56, true), C.txt, 'center');
  text(GIORNI[d.getDay()] + '  ' + p2(d.getDate()) + '-' + p2(d.getMonth() + 1) + '-' + d.getFullYear(), 400, 350, F(28), C.dim, 'center');
  const az = curAz();
  text(az == null ? 'ANTENNA ---' : 'ANTENNA ' + Math.round(az % 360) % 360 + ' deg', 772, 442, F(28), az == null ? C.dim : C.beam, 'right');
  text('Time from this Mac', 24, 442, F(20), C.dim);
  coffeeButton(236, 424, 196, 38);
}

// ------------------------------------------------------------------ pagina DX cluster
let cxOff = 0;
function cxList() { const m = cfg.bands; return S && S.cx.ok ? S.cx.spots.filter(q => q.b >= 0 && ((m >> q.b) & 1)) : []; }
function drawCluster() {
  ctx.fillStyle = C.bg; ctx.fillRect(0, 0, W, H);
  text('DX CLUSTER', 24, 24, F(28, true), C.amber);
  button(282, 4, 106, 42, 'BANDS', { id: 'bands', onClick: bandsDialog });
  drawNav();
  ctx.fillStyle = C.grid; ctx.fillRect(24, 58, 752, 1);
  text('FREQ kHz', 26, 70, F(14), C.dim); text('CALL', 150, 70, F(14), C.dim); text('COUNTRY', 320, 70, F(14), C.dim);
  text('AZ', 616, 70, F(14), C.dim, 'right'); text('KM', 710, 70, F(14), C.dim, 'right');
  const L = cxList(), N = L.length;
  if (cxOff >= N) cxOff = N ? Math.floor((N - 1) / 8) * 8 : 0;
  for (let i = 0; i < 8; i++) {
    const k = i + cxOff, y = 82 + i * 44;
    if (k >= N) continue;
    const q = L[k];
    let bg = C.bg, tc = C.txt;
    if (q.st === 'N') bg = '#0a552d'; else if (q.st === 'B') bg = '#553e08'; else if (q.st === 'C') bg = '#102c5c'; else tc = C.dim;
    ctx.fillStyle = bg; ctx.fillRect(20, y + 1, 760, 42);
    text(q.freq.toFixed(1), 26, y + 22, F(20, true), tc);
    text(q.call, 150, y + 22, F(20, true), q.st === 'N' ? '#96ffb4' : q.st === 'C' ? '#96c8ff' : q.st === 'B' ? C.amber : tc);
    text(fitText(q.name, F(17), 230), 320, y + 22, F(17), tc);
    text(String(q.az), 616, y + 22, F(20, true), tc, 'right');
    text(String(q.km), 710, y + 22, F(17), tc, 'right');
    text(q.min + "'", 772, y + 22, F(13), C.dim, 'right');
    ctx.fillStyle = C.grid; ctx.fillRect(20, y + 43, 760, 1);
    hit(20, y, 760, 44, { id: 'cx' + k, onClick: () => { setTargetPoint(q.az % 360, q.km, q.call, q.name, -1); goAz(physFor(q.az % 360)); } });
  }
  button(600, 438, 88, 38, '< PREV', { id: 'prev', onClick: () => { cxOff = Math.max(0, cxOff - 8); } });
  button(692, 438, 88, 38, 'NEXT >', { id: 'next', onClick: () => { if (cxOff + 8 < N) cxOff += 8; } });
  let s, c = C.dim;
  if (toastOn()) { s = toast; c = C.amber; }
  else if (!S || !S.cx.ok) { s = 'Cluster script not reachable (port ' + cfg.cx_port + ')'; c = C.red; }
  else if (!N) s = S.cx.spots.length ? 'No spots on the selected bands' : 'Waiting for spots...';
  else s = (cxOff + 1) + '-' + Math.min(cxOff + 8, N) + ' of ' + N + '   ' + L.filter(q => q.st === 'N').length + ' new DXCC, ' + L.filter(q => q.st === 'B').length + ' new band';
  text(fitText(s, F(20), 560), 24, 457, F(20), c);
}

// ------------------------------------------------------------------ amplificatore
const TZ_BANDS = ['160m', '80m', '60m', '40m', '30m', '20m', '17m', '15m', '12m', '10m', '6m', '4m'];
const WARN = { M: 'ALARM AMPLIFIER', A: 'NO SELECTED ANTENNA', S: 'SWR ANTENNA', B: 'NO VALID BAND', P: 'POWER LIMIT EXCEEDED', O: 'OVERHEATING',
  Y: 'ATU NOT AVAILABLE', W: 'TUNING WITH NO POWER', K: 'ATU BYPASSED', R: 'POWER SWITCH HELD BY REMOTE', T: 'COMBINER OVERHEATING', C: 'COMBINER FAULT' };
const ALARM = { S: 'SWR EXCEEDING LIMITS', A: 'AMPLIFIER PROTECTION', D: 'INPUT OVERDRIVING', H: 'EXCESS OVERHEATING', C: 'COMBINER FAULT' };
const warnText = c => WARN[c] || 'WARNING', alarmText = c => ALARM[c] || 'ALARM';
function ampFresh() { return S && S.amp.link === 2 && S.amp.st && S.now - S.amp.at < 5; }
let pwS = [];   // letture di potenza dell'ultimo secondo e mezzo (PEP = massima, AVG = media)
function pwrRead(avg, now) {
  const v = pwS.filter(x => Date.now() - x[0] <= 1500).map(x => x[1]);
  if (!v.length) return now;
  return avg ? Math.round(v.reduce((a, b) => a + b, 0) / v.length) : Math.max(...v);
}
let tzPeak = 0, tzPeakT = 0, tzSet = 0, offT = 0, lastStAt = 0;
function peakUpdate() {
  if (!ampFresh() || S.amp.at === lastStAt) return;
  lastStAt = S.amp.at;
  const p = S.amp.st.pout;
  pwS.push([Date.now(), p]);
  while (pwS.length && Date.now() - pwS[0][0] > 1500) pwS.shift();
  if (p >= tzPeak) { tzPeak = p; tzPeakT = Date.now(); } else if (Date.now() - tzPeakT > 1500) { tzPeak = p; tzPeakT = Date.now(); }
}
const tzNum = v => v === Math.floor(v) ? String(v) : v.toFixed(1);
function tzBar(y, lab, value, minv, maxv, txt, amb, red, peak) {
  const seg = v => Math.round(Math.max(0, Math.min(1, maxv > minv ? (v - minv) / (maxv - minv) : 0)) * 40);
  const on = seg(value), pk = peak >= minv ? seg(peak) : 0;
  const BX = 134, BW = 520, BY = y + 2, BH = 26;
  text(lab, 24, BY + BH / 2, F(20, true), C.dim);
  ctx.strokeStyle = C.grid; ctx.lineWidth = 1; ctx.strokeRect(BX - 1.5, BY - 1.5, BW + 3, BH + 3);
  for (let i = 0; i < 40; i++) {
    let c = i < on ? (i < amb ? C.green : i < red ? C.amber : C.red) : C.panel;
    if (pk > on && i === pk - 1) c = C.txt;
    ctx.fillStyle = c; ctx.fillRect(BX + i * 13 + 1, BY, 11, BH);
  }
  for (let q = 0; q <= 4; q++) text(tzNum(minv + (maxv - minv) * q / 4), BX + q * BW / 4, y + 40, F(13), C.dim, 'center');
  text(txt, 774, BY + BH / 2, F(20, true), C.txt, 'right');
}
function tzTile(x, y, w, h, lab, val, col) {
  well(x, y, w, h, 8, C.panel);
  text(lab, x + w / 2, y + 11, F(13), C.dim, 'center');
  const f = val.length > 30 ? F(15, true) : val.length > 8 ? F(20, true) : F(28, true);
  text(fitText(val, f, w - 8), x + w / 2, y + h - 17, f, col, 'center');
}
const TZA = [[24, 332, 118, 'INPUT', 1], [151, 332, 118, 'ANT', 4], [278, 332, 118, '< BAND', 2], [405, 332, 118, 'BAND >', 3], [532, 332, 118, 'TUNE', 9],
  [659, 332, 118, 'POWER', 11], [24, 390, 245, 'OPERATE', 13], [278, 390, 118, 'ON', 'ON'], [405, 390, 245, 'OFF (hold 1 s)', 'OFF'], [659, 390, 118, 'MORE', 'MORE']];
const TZC = [[24, 332, 118, 'L -', 5], [151, 332, 118, 'L +', 6], [278, 332, 118, 'C -', 7], [405, 332, 118, 'C +', 8], [532, 332, 118, '< UP', 15],
  [659, 332, 118, 'DOWN >', 16], [24, 390, 118, 'SET', 17], [151, 390, 245, '', 'MON'], [405, 390, 245, '', 'LOCK'], [659, 390, 118, 'BACK', 'BACK']];
async function ampKey(k) {
  if (k === 'ON') { if ((await cmd({ t: 'amp', cmd: 'ON' })).ok) say('Power-on sequence sent'); return; }
  await cmd({ t: 'amp', cmd: 'KEY ' + k });
}
function drawTaurus() {
  ctx.fillStyle = C.bg; ctx.fillRect(0, 0, W, H);
  title('TAURUS'); drawNav();
  peakUpdate();
  const ok = ampFresh(), st = ok ? S.amp.st : null, link = S ? S.amp.link : 5;
  let hs, hc;
  if (!ok) { hs = link === 5 ? 'CONNECTING' : 'NO DATA'; hc = C.amber; }
  else if (st.alarm !== 'N') { hs = 'ALARM'; hc = C.red; }
  else if (st.tx) { hs = 'ON AIR'; hc = C.red; }
  else if (st.op) { hs = 'OPERATE'; hc = C.ok; }
  else { hs = 'STANDBY'; hc = C.dim; }
  hdrText(hs, 194, hc);
  const pmax = ok && st.level === 'H' ? 2000 : ok && st.level === 'M' ? 1000 : 500, tx = ok && st.tx;
  tzBar(58, 'PA OUT', ok ? st.pout : 0, 0, pmax, ok ? st.pout + ' W' : '---', 28, 36, ok ? tzPeak : -1);
  tzBar(108, 'I PA', ok ? st.ipa : 0, 0, 50, ok ? st.ipa.toFixed(1) + ' A' : '---', 28, 36, -1);
  tzBar(158, 'SWR', tx && st.swrAnt >= 1 ? st.swrAnt : 1, 1, 3, tx && st.swrAnt > 0 ? st.swrAnt.toFixed(2) : '-.--', 10, 20, -1);
  const X = c => 24 + c * 127, lv = !ok ? '--' : st.level === 'H' ? 'HIGH' : st.level === 'M' ? 'MID' : 'LOW';
  tzTile(X(0), 210, 118, 54, 'INPUT', ok ? st.input : '--', C.txt);
  tzTile(X(1), 210, 118, 54, 'ANT', ok ? st.ant : '--', C.txt);
  tzTile(X(2), 210, 118, 54, 'BAND', ok && st.band >= 0 && st.band < 12 ? TZ_BANDS[st.band] : '--', C.txt);
  tzTile(X(3), 210, 118, 54, 'BANK', ok ? st.bank : '--', C.txt);
  tzTile(X(4), 210, 118, 54, 'OUT LEVEL', lv, C.txt);
  tzTile(X(5), 210, 118, 54, 'TEMP', ok ? st.temp + 'C' : '--', C.txt);
  tzTile(X(0), 270, 118, 54, 'V PA', ok && st.vpa > 0 ? st.vpa.toFixed(1) + 'V' : '--', C.txt);
  tzTile(X(1), 270, 118, 54, 'SWR ATU', tx && st.swrAtu > 0 ? st.swrAtu.toFixed(2) : '-.--', !tx ? C.dim : st.swrAtu >= 3 ? C.red : st.swrAtu >= 2 ? C.amber : C.txt);
  let m = '--', mc = C.dim;
  if (ok) {
    if (st.alarm !== 'N') { m = 'ALARM: ' + alarmText(st.alarm); mc = C.red; }
    else if (st.warn !== 'N') { m = warnText(st.warn); mc = C.amber; }
    else if (st.tx) { m = 'ON AIR'; mc = C.red; }
    else if (st.op) { m = 'READY'; mc = C.ok; }
    else { m = 'STANDBY'; }
  }
  tzTile(X(2), 270, 499, 54, 'STATUS', m, mc);
  for (const [x, y, w, l, k] of (tzSet ? TZC : TZA)) {
    let lab = l, col = C.btn, o = { id: 'tz' + tzSet + k };
    if (k === 13) { if (ok && st.op) { lab = 'STANDBY'; col = '#965f0a'; } else { lab = 'OPERATE'; col = '#146432'; } }
    if (k === 'OFF') col = '#822323';
    if (k === 'MON') { lab = cfg.ampmon ? 'MONITOR: ON' : 'MONITOR: OFF'; if (cfg.ampmon) col = '#146432'; }
    if (k === 'LOCK') { lab = cfg.txlock ? 'TX LOCK: ON' : 'TX LOCK: OFF'; if (cfg.txlock) col = '#146432'; }
    if (k === 'MORE' || k === 'BACK') col = C.btnb;
    o.color = col; o.font = F(20, true);
    if (k === 'MORE' || k === 'BACK') o.onClick = () => { tzSet = k === 'MORE' ? 1 : 0; };
    else if (k === 'MON') o.onClick = () => setCfg({ ampmon: !cfg.ampmon });
    else if (k === 'LOCK') o.onClick = () => setCfg({ txlock: !cfg.txlock });
    else if (k === 'OFF') {
      o.onDown = () => { offT = Date.now(); };
      o.onUp = () => { offT = 0; };
      if (offT && isDown(o.id)) {
        o.prog = (Date.now() - offT) / 900;
        if (o.prog >= 1) { offT = 0; cmd({ t: 'amp', cmd: 'OFF' }).then(r => { if (r.ok) say('Amplifier switched off'); }); }
      }
    } else o.onClick = () => ampKey(k);
    button(x, y, w, 52, lab, o);
  }
  let s, sc = C.dim;
  const model = !st ? '' : st.id === '13K' ? 'Expert 1.3K-FA' : (st.id === '15K' || st.id === '15T') ? 'Expert 1.5K-FA' : st.id === '20K' ? 'Expert 2K-FA' : 'Expert ' + st.id;
  if (toastOn()) { s = toast; sc = C.amber; }
  else if (link === 0) { s = 'Amplifier bridge not reachable (port ' + cfg.amp_port + ')'; sc = C.red; }
  else if (link === 1) { s = 'Amplifier not responding - is it switched on?'; sc = C.amber; }
  else if (link === 3) { s = 'USB port busy - close SPE Expert Control on the Mac'; sc = C.amber; }
  else if (link === 4) { s = 'Bridge error: ' + S.amp.err; sc = C.red; }
  else if (link === 5) s = 'Connecting to the amplifier...';
  else if (tzSet === 1) s = "SET menu and L/C values are shown on the amplifier's own display";
  else s = 'Connected - ' + model;
  text(fitText(s, F(15), 752), 24, 462, F(15), sc);
}

// ------------------------------------------------------------------ pagina METER (strumenti vintage)
const MT_W = 380, MT_H = 350, MT_Y = 60, MT_X = [14, 406], MT_CX = 190, MT_CY = 292, MT_R = 200, MT_PL = 252;
const mtDeg = f => 225 + 90 * f;
const mtSwrPos = s => s <= 1 ? 0 : (s - 1) / (s + 1);
let mtFace = [null, null], mtPm = 0, mtVal = [0, 0];
function mtFaceDraw(m, pmax) {
  const k = 2, c = document.createElement('canvas'); c.width = MT_W * k; c.height = MT_H * k;
  const g = c.getContext('2d'); g.scale(k, k);
  const ink = '#19120a', tit = '#5f2d0a';
  g.beginPath(); g.roundRect(0, 0, MT_W, MT_H, 16); g.fillStyle = '#22242a'; g.fill();
  // quadrante arancione retroilluminato, piu' chiaro al centro come una lampadina dietro la scala
  const grd = g.createRadialGradient(MT_CX, MT_CY - 70, 30, MT_CX, MT_CY - 70, 320);
  grd.addColorStop(0, '#ffbf62'); grd.addColorStop(1, '#ec9530');
  g.beginPath(); g.roundRect(8, 8, MT_W - 16, MT_H - 16, 12); g.fillStyle = grd; g.fill();
  const arc = (f0, f1, col) => { g.beginPath(); g.arc(MT_CX, MT_CY, MT_R - 3, mtDeg(f0) * D2R, mtDeg(f1) * D2R); g.lineWidth = 8; g.strokeStyle = col; g.stroke(); };
  const tick = (f, major, lbl) => {
    const a = mtDeg(f) * D2R, cs = Math.cos(a), sn = Math.sin(a), r0 = major ? MT_R - 18 : MT_R - 9;
    g.beginPath(); g.moveTo(MT_CX + r0 * cs, MT_CY + r0 * sn); g.lineTo(MT_CX + MT_R * cs, MT_CY + MT_R * sn);
    g.lineWidth = major ? 2 : 1; g.strokeStyle = ink; g.stroke();
    if (!lbl) return;
    const x = MT_CX + (MT_R + 19) * cs, y = MT_CY + (MT_R + 19) * sn;
    g.fillStyle = ink; g.font = F(15, true); g.textAlign = 'center'; g.textBaseline = 'middle';
    g.fillText(lbl === 'inf' ? '∞' : lbl, x, y);
  };
  if (m === 0) {
    arc(mtSwrPos(1), mtSwrPos(2), '#147d2d');   // verde 1..2
    arc(mtSwrPos(2), mtSwrPos(3), '#f5d732');   // giallo 2..3
    arc(mtSwrPos(3), 1, '#961414');             // rosso da 3
    [[1, '1'], [1.5, '1.5'], [2, '2'], [3, '3'], [5, '5']].forEach(([v, l]) => tick(mtSwrPos(v), true, l));
    tick(1, true, 'inf');
    [1.1, 1.2, 1.3, 1.4, 1.6, 1.7, 1.8, 1.9, 2.25, 2.5, 2.75, 4, 10].forEach(v => tick(mtSwrPos(v), false));
  } else {
    const step = pmax >= 2000 ? 500 : pmax / 5, minor = step / 5;
    for (let v = 0; v <= pmax; v += minor) tick(v / pmax, v % step === 0, v % step === 0 ? String(v) : null);
  }
  g.beginPath(); g.arc(MT_CX, MT_CY, MT_R - 1, mtDeg(0) * D2R, mtDeg(1) * D2R); g.lineWidth = 2; g.strokeStyle = ink; g.stroke();
  g.fillStyle = tit; g.textAlign = 'center'; g.textBaseline = 'middle';
  g.font = F(30, true); g.fillText(m === 0 ? 'SWR' : 'WATTS', MT_CX, 196);
  g.font = F(14); g.fillText(m === 0 ? 'ANTENNA' : (pmax >= 2000 ? 'HIGH' : pmax >= 1000 ? 'MID' : 'LOW') + ' POWER', MT_CX, 226);
  g.fillStyle = '#1e2026'; g.beginPath(); g.roundRect(8, MT_PL, MT_W - 16, MT_H - 8 - MT_PL, [0, 0, 12, 12]); g.fill();
  return c;
}
function mtTip(f) { const a = mtDeg(f) * D2R; return [MT_CX + (MT_R - 4) * Math.cos(a), MT_CY + (MT_R - 4) * Math.sin(a)]; }
function wedge(x0, y0, x1, y1, w0, w1, col) {
  const a = Math.atan2(y1 - y0, x1 - x0), nx = -Math.sin(a), ny = Math.cos(a);
  ctx.beginPath();
  ctx.moveTo(x0 + nx * w0, y0 + ny * w0); ctx.lineTo(x1 + nx * w1, y1 + ny * w1); ctx.lineTo(x1 - nx * w1, y1 - ny * w1); ctx.lineTo(x0 - nx * w0, y0 - ny * w0);
  ctx.closePath(); ctx.fillStyle = col; ctx.fill();
}
function drawMeters() {
  ctx.fillStyle = C.bg; ctx.fillRect(0, 0, W, H);
  title('METER');
  ctx.font = F(28, true);
  text('TAURUS', 24 + ctx.measureText('METER').width + 12, 28, F(14), C.dim);   // piccolo: finisce prima di PEP
  button(244, 4, 70, 42, cfg.pwravg ? 'AVG' : 'PEP', { id: 'pep', color: '#143c8c', onClick: () => setCfg({ pwravg: !cfg.pwravg }) });
  button(320, 4, 70, 42, 'SETUP', { id: 'mset', color: C.btnb, onClick: brightDialog });
  drawNav();
  peakUpdate();
  const ok = ampFresh(), st = ok ? S.amp.st : null, tx = ok && st.tx;
  const pm = ok && st.level === 'H' ? 2000 : ok && st.level === 'M' ? 1000 : 500;
  if (!mtFace[0]) mtFace[0] = mtFaceDraw(0, 0);
  if (!mtFace[1] || pm !== mtPm) { mtFace[1] = mtFaceDraw(1, pm); mtPm = pm; }
  const pw = ok ? pwrRead(cfg.pwravg, st.pout) : 0;   // PEP o AVG, come scelto con il pulsante in alto
  const tg = [tx && st.swrAnt >= 1 ? mtSwrPos(st.swrAnt) : 0, ok ? pw / pm : 0];
  const big = [tx && st.swrAnt > 0 ? st.swrAnt.toFixed(2) : '-.--', ok ? pw + ' W' : '--- W'];
  const sm = [tx && st.swrAtu > 0 ? 'ATU  ' + st.swrAtu.toFixed(2) : (ok ? 'transmit to measure' : 'no data'), ok ? (cfg.pwravg ? 'AVG' : 'PEP') + '   peak ' + tzPeak + ' W' : 'no data'];
  for (let m = 0; m < 2; m++) {
    const t = Math.max(0, Math.min(1.04, tg[m]));
    mtVal[m] += (t - mtVal[m]) * 0.3;          // inerzia della lancetta
    if (Math.abs(t - mtVal[m]) < 0.002) mtVal[m] = t;
    ctx.save(); ctx.translate(MT_X[m], MT_Y);
    ctx.drawImage(mtFace[m], 0, 0, MT_W, MT_H);
    if (m === 1 && ok && tzPeak > 0) {           // segno di picco: blu
      const a = mtDeg(Math.min(1.04, tzPeak / pm)) * D2R, c = Math.cos(a), n = Math.sin(a), r1 = MT_R + 2, r2 = MT_R - 12;
      ctx.beginPath(); ctx.moveTo(MT_CX + r2 * c, MT_CY + r2 * n); ctx.lineTo(MT_CX + r1 * c - 6 * n, MT_CY + r1 * n + 6 * c);
      ctx.lineTo(MT_CX + r1 * c + 6 * n, MT_CY + r1 * n - 6 * c); ctx.closePath(); ctx.fillStyle = '#143cc8'; ctx.fill();
    }
    ctx.save(); ctx.beginPath(); ctx.rect(0, 0, MT_W, MT_PL); ctx.clip();
    const [x, y] = mtTip(mtVal[m]);
    wedge(MT_CX + 4, MT_CY + 4, x + 4, y + 4, 2.4, 0.6, 'rgba(120,60,10,.45)');   // ombra
    wedge(MT_CX, MT_CY, x, y, 2.4, 0.6, '#e10000');                               // lancetta rossa
    ctx.restore();
    ctx.beginPath(); ctx.arc(MT_CX, MT_PL, 16, 0, 7); ctx.fillStyle = '#1e2026'; ctx.fill();
    ctx.beginPath(); ctx.arc(MT_CX, MT_PL, 7, 0, 7); ctx.fillStyle = '#5a5c64'; ctx.fill();
    text(big[m], MT_CX, MT_PL + 40, F(38, true), C.txt, 'center');
    text(sm[m], MT_CX, MT_PL + 76, F(14), C.dim, 'center');
    ctx.restore();
  }
  const MB = [[4, 13], [152, 4], [508, 11], [656, 1]];
  MB.forEach(([x, k], i) => {
    let l, col = C.btn;
    if (i === 0) { if (ok && st.op) { l = 'STANDBY'; col = '#965f0a'; } else { l = 'OPERATE'; col = '#146432'; } }
    else if (i === 1) l = ok ? 'ANT ' + st.ant : 'ANT';
    else if (i === 2) l = ok ? (st.level === 'H' ? 'PWR HIGH' : st.level === 'M' ? 'PWR MID' : 'PWR LOW') : 'PWR';
    else l = ok ? 'INPUT ' + st.input : 'INPUT';
    button(x, 418, 140, 56, l, { id: 'mb' + i, color: col, font: F(20, true), onClick: () => ampKey(k) });
  });
  let s, sc = C.dim;
  const link = S ? S.amp.link : 5;
  if (!ok) { s = link === 5 ? 'Connecting...' : link === 1 ? 'Amplifier off?' : link === 3 ? 'USB port busy' : 'Bridge not reachable'; sc = link === 5 ? C.dim : C.amber; }
  else {
    const b = st.band >= 0 && st.band < 12 ? TZ_BANDS[st.band] : '--';
    if (st.alarm !== 'N') { s = 'ALARM: ' + alarmText(st.alarm); sc = C.red; }
    else if (st.warn !== 'N') { s = warnText(st.warn) + '  ' + b; sc = C.amber; }
    else if (st.tx) { s = 'ON AIR  ' + b; sc = C.red; }
    else if (st.op) { s = 'OPERATE  ' + b; sc = C.ok; }
    else s = 'STANDBY  ' + b;
  }
  if (toastOn()) { s = toast; sc = C.amber; }
  const f = s.length > 14 ? F(15, true) : F(20, true);
  text(fitText(s, f, 200), 400, 446, f, sc, 'center');
}

// ------------------------------------------------------------------ pagina ANT (commutatore d'antenna)
let antHold = -1, antHoldT = 0, antHoldDone = false;
async function antCmd(path) { const r = await cmd({ t: 'ant', path }); return r; }
// ------------------------------------------------------------------ disegni delle antenne (come ui3d.h)
function antType(nm) {
  const u = nm.toUpperCase(), h = (...k) => k.some(t => u.includes(t));
  if (h('WINDOM', 'OCF', 'FD4', 'FD3', 'CAROLINA')) return 'windom';
  if (h('INV')) return 'invv';
  if (h('LOG', 'LPDA')) return 'logp';
  if (h('QUAD', 'LOOP', 'DELTA', 'HEX')) return 'quad';
  if (h('YAGI', 'LZA', 'BEAM', 'MOXON', 'EL ', 'ELE')) return 'yagi';
  if (h('VERT', 'GP', 'GROUND', 'R7', 'R8', 'HF6', 'GAP', 'WHIP')) return 'vertical';
  if (h('END', 'EFHW', 'LONG', 'WIRE', 'RANDOM', 'LW')) return 'endfed';
  if (h('DIP', 'G5RV', 'ZS6BKW', 'TRAP', 'FAN')) return 'dipole';
  return 'generic';
}
function antIcon(t, bx, by, bw, bh, col, a) {
  const W = 2.2, cx = bx + bw / 2, yb = by + bh, g = ctx;
  g.save(); g.globalAlpha = a; g.strokeStyle = col; g.fillStyle = col; g.lineCap = 'round';
  const L = (x0, y0, x1, y1, w) => { g.lineWidth = w; g.beginPath(); g.moveTo(x0, y0); g.lineTo(x1, y1); g.stroke(); };
  const D = (x, y, r) => { g.beginPath(); g.arc(x, y, r, 0, 7); g.fill(); };
  const B = (x0, y0, x1, y1, w) => { g.lineCap = 'butt'; L(x0, y0, x1, y1, w); g.lineCap = 'round'; };
  if (t === 'yagi' || t === 'logp') {
    const y0 = by + bh * 0.40, x0 = bx + 6, x1 = bx + bw - 6;
    L(cx, y0, cx, yb, W); L(x0, y0, x1, y0, W + 0.6);
    const n = t === 'yagi' ? 6 : 8, hl = [0.40, 0.36, 0.33, 0.31, 0.29, 0.27];
    for (let i = 0; i < n; i++) {
      const x = x0 + 3 + (x1 - x0 - 6) * i / (n - 1), h = bh * (t === 'yagi' ? hl[i] : 0.42 - 0.035 * i);
      L(x, y0 - h, x, y0 + h, t === 'yagi' ? W : W - 0.6);
    }
  } else if (t === 'vertical') {
    const yf = yb - bh * 0.18;
    L(cx, yf, cx, by + 2, W + 0.4);
    for (let k = 0; k < 4; k++) L(cx - 4, by + bh * 0.42 + k * 3.2, cx + 4, by + bh * 0.42 + k * 3.2 + 1.6, 1.6);
    L(cx, yf, bx + 8, yb - 1, W - 0.4); L(cx, yf, bx + bw - 8, yb - 1, W - 0.4);
    L(cx, yf, cx - bw * 0.20, yb + 1, W - 0.8); L(cx, yf, cx + bw * 0.20, yb + 1, W - 0.8);
    D(cx, by + 2, 2.6);
  } else if (t === 'dipole' || t === 'windom') {
    const yw = by + bh * 0.22, x0 = bx + 4, x1 = bx + bw - 4, xf = t === 'windom' ? x0 + (x1 - x0) * 0.34 : cx;
    L(x0, yw, x0, yb, 1.4); L(x1, yw, x1, yb, 1.4);
    L(x0 + 4, yw, xf - 4, yw + 3, W); L(xf + 4, yw + 3, x1 - 4, yw, W);
    if (t === 'windom') B(xf - 5, yw + 2, xf + 5, yw + 2, 9); else B(xf - 4, yw, xf + 4, yw + 6, 6);
    L(xf, yw + 6, xf + 2, yb, 1.6);
    D(x0 + 3, yw, 2.2); D(x1 - 3, yw, 2.2);
  } else if (t === 'invv') {
    const ya = by + 3;
    L(cx, ya, cx, yb, W); L(cx, ya, bx + 6, yb - bh * 0.30, W); L(cx, ya, bx + bw - 6, yb - bh * 0.30, W);
    D(bx + 6, yb - bh * 0.30, 2.2); D(bx + bw - 6, yb - bh * 0.30, 2.2); B(cx - 3, ya + 2, cx + 3, ya + 8, 6);
  } else if (t === 'quad') {
    const s = bh * 0.62, y0 = by + 2, q = [[cx - s * 0.62, y0, s], [cx - s * 0.32 + 8, y0 + 4, s - 8]];
    L(cx, y0 + s / 2, cx, yb, W);
    g.lineWidth = W; for (const [x, y, ss] of q) g.strokeRect(x, y, ss, ss);
    L(q[0][0] + s / 2, y0 + s / 2, q[1][0] + (s - 8) / 2, q[1][1] + (s - 8) / 2, W);
  } else if (t === 'endfed') {
    const xt = bx + bw - 8, yt = by + 3;
    L(xt, yt, xt, yb, 1.6); L(bx + 14, yb - 10, xt - 3, yt + 2, W); B(bx + 8, yb - 14, bx + 18, yb - 6, 8); D(xt - 3, yt + 2, 2.2);
  } else {
    const yc = by + bh * 0.33;
    L(cx, by + bh * 0.35, cx, yb, W); D(cx, yc, 3);
    g.lineWidth = 1.8;
    for (let k = 1; k <= 3; k++) for (const sgn of [-1, 1]) {
      g.beginPath();
      if (sgn > 0) g.arc(cx, yc, k * bh * 0.14, -0.75, 0.75); else g.arc(cx, yc, k * bh * 0.14, Math.PI - 0.75, Math.PI + 0.75);
      g.stroke();
    }
  }
  g.restore();
}

function drawAnt() {
  ctx.fillStyle = C.bg; ctx.fillRect(0, 0, W, H);
  title('ANTENNA'); drawNav();
  const a = S ? S.ant : { link: 5, st: null }, ok = a.link === 2 && a.st, st = a.st || { ant: 0, auto: 0, pending: 0, tx: 0, band: -1, freq: 0, radio: '', names: ['', '', '', '', ''], map: Array(11).fill(0) };
  let hs, hc;
  if (a.link === 5) { hs = 'CONNECTING'; hc = C.amber; } else if (!ok) { hs = 'NO LINK'; hc = C.red; }
  else if (st.tx) { hs = 'ON AIR'; hc = C.red; } else if (st.auto) { hs = 'AUTO'; hc = C.ok; } else { hs = 'MANUAL'; hc = C.amber; }
  hdrText(hs, 214, hc);
  for (let i = 0; i < 5; i++) {
    const x = 24 + i * 152, on = ok && st.ant === i + 1, wait = ok && st.pending === i + 1, pr = antHold === i && !antHoldDone;
    const oy = pr ? 2 : 0, y0 = 64;
    btn3d(x, y0, 144, 150, 12, on ? C.green : C.btn, pr);
    if (wait) rr(x + 1.5, y0 + 1.5 + oy, 141, 144, 11, null, C.amber, 3);
    // disegno dell'antenna sullo sfondo, scelto dal nome
    ctx.save(); ctx.beginPath(); ctx.roundRect(x + 4, y0 + 4 + oy, 136, 139, 9); ctx.clip();
    antIcon(antType(st.names[i] || ''), x + 34, y0 + 16 + oy, 98, 68, on ? '#d7ffe1' : '#a0c3f0', on ? 0.62 : ok ? 0.55 : 0.30);
    ctx.restore();
    // numero nella pastiglia
    ctx.fillStyle = 'rgba(0,0,0,.38)'; ctx.beginPath(); ctx.arc(x + 22.5, y0 + 22.5 + oy, 15, 0, 7); ctx.fill();
    ctx.strokeStyle = 'rgba(255,255,255,.28)'; ctx.lineWidth = 1.4; ctx.stroke();
    text(String(i + 1), x + 23, y0 + 24 + oy, F(24, true), ok ? C.txt : C.dim, 'center');
    ctx.font = F(19, true);
    const nf = ctx.measureText(st.names[i] || '---').width > 134 ? F(15, true) : F(19, true);   // nome lungo: carattere piu' piccolo
    textSh(fitText(st.names[i] || '---', nf, 134), x + 72, y0 + 106 + oy, nf, ok ? C.txt : C.dim, 'center');
    const bands = st.map.map((v, b) => v === i + 1 ? BANDN[b].slice(0, -1) : null).filter(Boolean).join(' ');
    text(fitText(bands, F(12), 136), x + 72, y0 + 131 + oy, F(12), on ? C.txt : C.dim, 'center');
    if (pr && Date.now() - antHoldT >= 1500) { antHoldDone = true; renameDialog(i + 1, st.names[i]); }
    hit(x, 64, 144, 150, { id: 'at' + i, onDown: () => { antHold = i; antHoldT = Date.now(); antHoldDone = false; },
      onUp: () => { const was = antHold; antHold = -1; if (was >= 0 && !antHoldDone) antSelect(was + 1); antHoldDone = false; } });
  }
  for (let k = 0; k < 2; k++) {
    const sel = ok && (k === 0 ? st.auto : !st.auto), x = 24 + k * 188;
    const cy = btn3d(x, 226, 180, 56, 10, sel ? C.amber : C.btn, isDown('am' + k));
    textSh(k ? 'MANUAL' : 'AUTO', x + 90, cy, F(20, true), sel ? C.bg : C.txt, 'center', !sel);
    hit(x, 226, 180, 56, { id: 'am' + k, onClick: async () => { if (!(await antCmd('/api/mode?auto=' + (k ? 0 : 1))).ok) { } } });
  }
  let f = '';
  if (ok) { f = st.freq ? (st.freq / 1e6).toFixed(3) + ' MHz' + (st.band >= 0 && st.band < 11 ? '   ' + BANDN[st.band] : '') : 'no frequency'; }
  text(f, 776, 254, F(28, true), C.txt, 'right');
  text('AUTO: antenna for each band  (tap a band to change it)', 24, 302, F(14), C.dim);
  for (let i = 0; i < 11; i++) {
    const x = 24 + i * 68, cur = ok && st.band === i, v = st.map[i];
    if (v) btn3d(x, 318, 62, 66, 8, C.btnb, isDown('ab' + i)); else well(x, 318, 62, 66, 8, C.panel);   // senza antenna: incassata
    if (cur) rr(x + 1.5, 319.5, 59, 60, 7, null, C.amber, 2.5);
    text(BANDN[i], x + 31, 336, F(14, true), cur ? C.amber : C.dim, 'center');
    text(v ? String(v) : '-', x + 31, 364, F(20, true), v ? C.txt : C.dim, 'center');
    hit(x, 318, 62, 66, { id: 'ab' + i, onClick: () => { if (!ok) { say('Antenna switch not connected'); return; } antCmd('/api/map?band=' + i + '&ant=' + ((v + 1) % 6)); } });
  }
  button(24, 400, 150, 52, 'SETUP', { id: 'aset', color: C.btnb, font: F(20, true), onClick: antSetupDialog });
  let m, mc = C.dim;
  if (toastOn()) { m = toast; mc = C.txt; }
  else if (a.link === 0) { m = 'Switch ' + cfg.ant_ip + ' not responding - check SETUP'; mc = C.red; }
  else if (ok && st.pending) { m = 'On air: ANTENNA ' + st.pending + ' after TX'; mc = C.amber; }
  else if (ok && st.radio) m = st.radio + '  -  hold an antenna 1.5 s to rename it';
  else m = 'Hold an antenna 1.5 s to rename it';
  text(fitText(m, F(20), 586), 194, 426, F(20), mc);
}
async function antSelect(n) {
  const r = await antCmd('/api/select?ant=' + n);
  if (r.code === 409) say('On air: ANTENNA ' + n + ' after TX');
}

// ------------------------------------------------------------------ avvisi (NEW DXCC in basso, amplificatore in alto)
let banGone = '', ampGone = 0;
function ampCode() {
  if (!ampFresh()) return 0;
  const st = S.amp.st;
  if (st.alarm !== 'N' && st.alarm !== '-') return 256 + st.alarm.charCodeAt(0);
  if (st.warn !== 'N' && 'SOPTMC'.includes(st.warn)) return st.warn.charCodeAt(0);
  return 0;
}
function drawBanners() {
  const b = S && S.banner;
  if (b && b.id !== banGone && page !== 2 && S.now - b.t < 60) {
    rr(20, 420, 760, 56, 4, '#be1414', C.txt);
    text(fitText('NEW DXCC  ' + b.call + '  ' + b.name, F(20, true), 680), 32, 437, F(20, true), C.txt);
    text(b.band + '  ' + b.freq.toFixed(1) + ' kHz   az ' + b.az + '   ' + b.km + ' km   -   click to rotate', 32, 461, F(15), C.txt);
    hit(20, 416, 760, 64, { id: 'ban', top: true, onClick: () => { banGone = b.id; setTargetPoint(b.az % 360, b.km, b.call, b.name, -1); goAz(physFor(b.az % 360)); } });
    // X: chiude l'avviso senza ruotare
    rr(730, 430, 36, 36, 8, '#8c1010', C.txt);
    text('\u2715', 748, 448, F(20, true), C.txt, 'center');
    hit(724, 420, 56, 56, { id: 'banx', top: true, onClick: () => { banGone = b.id; } });
  }
  const c = ampCode();
  if (!c) ampGone = 0;
  if (c && c !== ampGone && page !== 3 && page !== 4) {
    const al = c >= 256, ch = String.fromCharCode(c & 255);
    rr(20, 4, 760, 56, 4, '#aa1919', C.txt);
    text((al ? 'AMPLIFIER ALARM:  ' : 'AMPLIFIER WARNING:  ') + (al ? alarmText(ch) : warnText(ch)), 32, 21, F(20, true), C.txt);
    text('click to open the TAURUS page', 32, 45, F(15), C.txt);
    hit(20, 0, 760, 64, { id: 'aban', top: true, onClick: () => { ampGone = c; goPage(3); } });
  }
}

// ------------------------------------------------------------------ finestre di dialogo
const mbox = document.getElementById('mbox'), modal = document.getElementById('modal');
function openModal(html, onSave) {
  modalOpen = true; down = null;
  mbox.innerHTML = html + '<div class="row"><button id="mCancel">CANCEL</button><button class="ok" id="mSave">SAVE</button></div>';
  modal.style.display = 'flex';
  const close = () => { modal.style.display = 'none'; modalOpen = false; };
  document.getElementById('mCancel').onclick = close;
  document.getElementById('mSave').onclick = async () => { if ((await onSave()) !== false) close(); };
  mbox.onkeydown = e => { if (e.key === 'Enter') document.getElementById('mSave').click(); if (e.key === 'Escape') close(); };
  const f = mbox.querySelector('input'); if (f) { f.focus(); f.select && f.select(); }
}
const esc = s => String(s == null ? '' : s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const val = id => document.getElementById(id).value.trim();
function degreesDialog() {
  const c = curAz();
  openModal('<h2>DIRECTION</h2><label>Degrees (0 - 450)</label><input type="number" id="dDeg" min="0" max="450" value="' + (c == null ? '' : Math.round(c)) + '">', () => {
    const v = val('dDeg'); if (!v) return;
    const d = parseFloat(v);
    if (!(d >= 0 && d <= 450)) { say('Direction must be 0 to 450'); return; }
    setTargetPoint(d % 360, 0, '', '', -1);
    goAz(d <= 360 ? physFor(d % 360) : d);
  });
}
function setupDialog() {
  openModal('<h2>SETUP</h2><div class="two">' +
    '<div><label>Callsign</label><input type="text" id="sCall" value="' + esc(cfg.call) + '"></div>' +
    '<div><label>Name</label><input type="text" id="sName" value="' + esc(cfg.name) + '"></div>' +
    '<div><label>Locator (QTH)</label><input type="text" id="sLoc" value="' + esc(fmtLoc(cfg.locator)) + '"></div>' +
    '<div><label>Bridges computer IP (127.0.0.1 = this Mac)</label><input type="text" id="sHost" value="' + esc(cfg.host) + '"></div>' +
    '<div><label>Rotor port (rotctld)</label><input type="number" id="sRp" value="' + cfg.rot_port + '"></div>' +
    '<div><label>Antenna switch IP</label><input type="text" id="sAnt" value="' + esc(cfg.ant_ip) + '"></div></div>' +
    '<label class="chk"><input type="checkbox" id="sNot"' + (cfg.notify ? ' checked' : '') + '> macOS notification for every NEW DXCC</label>' +
    '<small>Cluster port ' + cfg.cx_port + ', amplifier port ' + cfg.amp_port + '. MONITOR and TX LOCK are on the TAURUS page (MORE).</small><button type="button" class="coffee" id="sKofi">\u2615 Buy me a Coffee</button>', async () => {
    const loc = val('sLoc').toUpperCase();
    if (!locToLL(loc)) { alertBox('Locator not valid (example JN72ib)'); return false; }
    await setCfg({ call: val('sCall').toUpperCase() || 'IU6CWS', name: val('sName').toUpperCase(), locator: loc, host: val('sHost') || '127.0.0.1',
      rot_port: parseInt(val('sRp')) || 4533, ant_ip: val('sAnt'), notify: document.getElementById('sNot').checked });
    mapKey = ''; tgt = null;
  });
  document.getElementById('sKofi').onclick = openKofi;
}
// SETUP della pagina METER: luminosita' della finestra (tutte le pagine), come sul display
function applyBright(v) { cv.style.filter = v >= 100 ? '' : 'brightness(' + v / 100 + ')'; }
function brightDialog() {
  const old = cfg.bright || 100;
  let v = old;
  openModal('<h2>SETUP</h2><label>Window brightness - all pages</label>' +
    '<div style="display:flex;align-items:center;gap:14px;margin-top:8px"><input type="range" id="bR" min="20" max="100" step="5" value="' + v + '" style="flex:1;accent-color:#ffb428">' +
    '<b id="bV" style="width:64px;text-align:right;font-size:20px;color:#50d2ff">' + v + ' %</b></div>' +
    '<div class="grid" style="grid-template-columns:repeat(5,1fr);margin-top:14px">' + [25, 50, 75, 90, 100].map(p => '<div class="band" data-p="' + p + '">' + p + ' %</div>').join('') + '</div>' +
    '<small>Only this window. The display has its own brightness in its METER > SETUP.</small>', async () => { await setCfg({ bright: v }); applyBright(v); });
  const set = x => { v = x; document.getElementById('bR').value = x; document.getElementById('bV').textContent = x + ' %'; applyBright(x); };
  document.getElementById('bR').oninput = e => set(+e.target.value);
  mbox.querySelector('.grid').onclick = e => { const p = e.target.dataset.p; if (p) set(+p); };
  document.getElementById('mCancel').addEventListener('click', () => applyBright(old));
}
function alertBox(s) { const e = document.createElement('small'); e.style.color = '#ff6060'; e.textContent = s; mbox.insertBefore(e, mbox.querySelector('.row')); }
function bandsDialog() {
  let m = cfg.bands;
  openModal('<h2>BANDS TRACKED</h2><div class="grid" id="bg"></div><small>Green = tracked. The spot list, the map dots and the NEW DXCC alerts use only these bands.</small>', () => setCfg({ bands: m }));
  const g = document.getElementById('bg');
  const draw = () => { g.innerHTML = BANDN.map((b, i) => '<div class="band' + ((m >> i) & 1 ? ' on' : '') + '" data-i="' + i + '">' + b + '</div>').join(''); };
  g.onclick = e => { const i = e.target.dataset.i; if (i != null) { m ^= (1 << i); draw(); } };
  draw();
}
function renameDialog(n, cur) {
  openModal('<h2>ANTENNA ' + n + ' NAME</h2><input type="text" id="rN" maxlength="15" value="' + esc(cur) + '">', () => antCmd('/api/name?n=' + n + '&v=' + encodeURIComponent(val('rN'))));
}
function antSetupDialog() {
  const st = S && S.ant.st, nm = st ? st.names : ['', '', '', '', ''];
  openModal('<h2>ANTENNA SWITCH SETUP</h2><label>Switch IP address</label><input type="text" id="aIp" value="' + esc(cfg.ant_ip) + '">' +
    nm.map((v, i) => '<label>Antenna ' + (i + 1) + ' name</label><input type="text" maxlength="15" id="aN' + i + '" value="' + esc(v) + '">').join(''), async () => {
    if (val('aIp') !== cfg.ant_ip) await setCfg({ ant_ip: val('aIp') });
    for (let i = 0; i < 5; i++) if (val('aN' + i) !== nm[i]) await antCmd('/api/name?n=' + (i + 1) + '&v=' + encodeURIComponent(val('aN' + i)));
    antCmd('/api/status');
  });
}

// ------------------------------------------------------------------ mouse
function toLogical(e) { const r = cv.getBoundingClientRect(); return [(e.clientX - r.left) / r.width * W, (e.clientY - r.top) / r.height * H]; }
function findHit(x, y) {
  const inside = h => x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h;
  const top = hits.filter(h => h.top && inside(h));          // gli avvisi stanno sopra a tutto
  if (top.length) return top[top.length - 1];
  const all = hits.filter(inside);
  return all.length ? all[all.length - 1] : null;            // l'ultimo disegnato e' quello sopra
}
cv.addEventListener('mousedown', e => {
  if (modalOpen || e.button !== 0) return;
  const [x, y] = toLogical(e), h = findHit(x, y);
  if (!h) return;
  down = Object.assign({}, h, { px: x, py: y });
  if (h.onDown) h.onDown(x, y);
});
window.addEventListener('mouseup', e => {
  if (!down) return;
  const d = down; down = null;
  if (d.onUp) d.onUp();
  if (d.onClick) {
    const [x, y] = toLogical(e), h = findHit(x, y);
    if (h && h.id === d.id) d.onClick(d.px, d.py);
  }
});
window.addEventListener('keydown', e => {
  if (modalOpen) return;
  if (e.metaKey && e.key >= '1' && e.key <= '6') { goPage(+e.key - 1); e.preventDefault(); }
  if (e.key === ' ' && page === 0) { cmd({ t: 'rot', cmd: 'S' }); e.preventDefault(); }   // spazio = STOP
});

// ------------------------------------------------------------------ ciclo
let polling = false;
async function poll() {
  if (polling) return;
  polling = true;
  try {
    const r = await fetch('/api/state?page=' + page, { cache: 'no-store' });
    S = await r.json(); cfg = S.cfg;
    if (!modalOpen) applyBright(cfg.bright || 100);
  } catch (e) { S = null; }
  polling = false;
}
function frame() {
  hits = [];
  if (!cfg || !MAP) {
    ctx.fillStyle = C.bg; ctx.fillRect(0, 0, W, H);
    text('RADIO STATION CONTROL', 400, 220, F(28, true), C.amber, 'center');
    text('starting...', 400, 260, F(15), C.dim, 'center');
  } else {
    if (page === 0) drawMapPage();
    else if (page === 1) drawClock();
    else if (page === 2) drawCluster();
    else if (page === 3) drawTaurus();
    else if (page === 4) drawMeters();
    else drawAnt();
    drawBanners();
    if (!S) { rr(250, 200, 300, 60, 10, '#aa1919', C.txt); text('App backend not responding', 400, 230, F(17, true), C.txt, 'center'); }
  }
  requestAnimationFrame(frame);
}

(async function start() {
  fit();
  requestAnimationFrame(frame);
  const [m, d] = await Promise.all([fetch('/data/map.json').then(r => r.json()), fetch('/data/dxcc.json').then(r => r.json())]);
  await poll();
  MAP = m; DXCC = d;
  setInterval(poll, 200);
})();
