#!/usr/bin/env python3
# rsc_app.py - Radio Station Control IU6CWS per Mac mini M4
# App con le stesse pagine del display (MAP, CLOCK, DX, TAURUS, METER, ANT).
# Parla con gli stessi programmi del display:
#   ponte rotore GS-232        gs232_bridge.py   porta 4533 (protocollo rotctld)
#   DX cluster + MacLoggerDX   dx_cluster.py     porta 4540 (SPOTS)
#   ponte amplificatore SPE    spe_bridge.py     porta 4550 (STATUS / KEY n / ON / OFF)
#   commutatore d'antenna      ESP32 in rete     http://<ip>/api/...
# La finestra e' una pagina web locale (cartella ui) mostrata da pywebview (WebKit di macOS).
# Solo libreria standard di Python, piu' pywebview per la finestra (se manca si apre il browser).
#
# Avvio a mano:  python3 rsc_app.py          Log: ~/Library/Logs/RadioStationControl.log

import json
import os
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

APP_NAME = "Radio Station Control"
HERE = os.path.dirname(os.path.abspath(__file__))
UI = os.path.join(HERE, "ui")
DATA = os.path.join(HERE, "data")
HOME = os.path.expanduser("~")
CFG_DIR = os.path.join(HOME, "Library", "Application Support", APP_NAME)
CFG_FILE = os.path.join(CFG_DIR, "config.json")
WEB_PORT = 8754            # porta della pagina locale (solo 127.0.0.1)

BANDN = ["160M", "80M", "60M", "40M", "30M", "20M", "17M", "15M", "12M", "10M", "6M", "4M", "2M", "70CM"]


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


# ------------------------------------------------------------------ impostazioni
def gs232_conf():
    """Valori dell'installazione dei ponti (~/gs232/config.env), se c'e'."""
    out = {}
    try:
        for line in open(os.path.join(HOME, "gs232", "config.env")):
            if "=" in line:
                k, v = line.strip().split("=", 1)
                out[k] = v.strip().strip('"')
    except OSError:
        pass
    return out


_g = gs232_conf()
DEFAULTS = {
    "call": _g.get("CALL", "IU6CWS"),
    "name": "DAMIAN",
    "locator": _g.get("LOC", "JN72ib"),
    "host": "127.0.0.1",          # i ponti girano su questo stesso Mac
    "rot_port": 4533,
    "cx_port": 4540,
    "amp_port": 4550,
    "ant_ip": "192.168.1.40",
    "bands": 0x3FFF,              # bande tracciate nel cluster (un bit per banda)
    "speed": 0,                   # 0 = non toccare, 1..4 = X1..X4 del GS-232B
    "home": -1,                   # posizione HOME memorizzata (0..450), -1 = non impostata
    "txlock": True,               # niente rotazione mentre l'amplificatore trasmette
    "ampmon": True,               # amplificatore sorvegliato da tutte le pagine
    "notify": True,               # notifica di macOS per un nuovo DXCC
    "pwravg": False,              # strumento WATTS: False = PEP, True = AVG
    "bright": 100,                # luminosita' della finestra in % (pagina METER > SETUP)
}
cfg_lock = threading.Lock()
cfg = dict(DEFAULTS)


def cfg_load():
    try:
        with open(CFG_FILE) as f:
            d = json.load(f)
        for k in DEFAULTS:
            if k in d:
                cfg[k] = d[k]
    except (OSError, ValueError):
        pass


def cfg_save():
    os.makedirs(CFG_DIR, exist_ok=True)
    tmp = CFG_FILE + ".tmp"
    with open(tmp, "w") as f:
        json.dump(cfg, f, indent=1)
    os.replace(tmp, CFG_FILE)


# ------------------------------------------------------------------ stato condiviso
lock = threading.Lock()
state = {
    "rot": {"ok": False, "az": None},
    "amp": {"link": 5, "err": "", "st": None, "at": 0},
    "cx": {"ok": False, "spots": [], "at": 0},
    "ant": {"link": 5, "st": None},
    "banner": None,               # ultimo nuovo DXCC {id, call, name, freq, az, km, band, t}
}
ui_page = [0]                     # pagina mostrata nella finestra (la manda la finestra)
ui_seen = [0.0]                   # ultima richiesta dalla finestra


def amp_tx_fresh():
    with lock:
        a = state["amp"]
        return a["link"] == 2 and a["st"] is not None and a["st"]["tx"] and time.time() - a["at"] < 5


# ------------------------------------------------------------------ rotore (rotctld)
class Rotor:
    def __init__(self):
        self.s = None
        self.f = None
        self.lock = threading.Lock()
        self.wait = 2.0
        self.next = 0.0
        self.speed_sent = None

    def drop(self):
        try:
            if self.s:
                self.s.close()
        except OSError:
            pass
        self.s = self.f = None
        with lock:
            state["rot"] = {"ok": False, "az": None}

    def connect(self):
        if self.s:
            return True
        if time.time() < self.next:
            return False
        try:
            s = socket.create_connection((cfg["host"], int(cfg["rot_port"])), timeout=1.5)
            s.settimeout(1.5)
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.s, self.f = s, s.makefile("rb")
            self.wait = 2.0
            self.speed_sent = None
            log("Rotore: collegato a %s:%s" % (cfg["host"], cfg["rot_port"]))
            return True
        except OSError:
            self.wait = min(self.wait * 2, 20.0)
            self.next = time.time() + self.wait
            return False

    def line(self):
        r = self.f.readline()
        if not r:
            raise OSError("chiuso")
        return r.decode(errors="replace").strip()

    def poll(self):
        with self.lock:
            if not self.connect():
                return
            try:
                self.s.sendall(b"p\n")
                a = self.line()
                if a.startswith("RPRT"):
                    with lock:
                        state["rot"] = {"ok": True, "az": None}
                    return
                self.line()
                with lock:
                    state["rot"] = {"ok": True, "az": float(a)}
            except (OSError, ValueError):
                self.drop()
        sp = int(cfg.get("speed", 0) or 0)
        if self.s and 1 <= sp <= 4 and self.speed_sent != sp:
            if self.cmd("X %d" % sp)[0]:
                self.speed_sent = sp

    def cmd(self, c):
        """Comando con risposta RPRT. Ritorna (ok, messaggio)."""
        with self.lock:
            self.next = 0
            if not self.connect():
                return False, "No connection to the rotor bridge (port %s)" % cfg["rot_port"]
            try:
                self.s.sendall((c + "\n").encode())
                r = ""
                for _ in range(4):
                    r = self.line()
                    if r.startswith("RPRT"):
                        break
                if not r.startswith("RPRT"):
                    self.drop()
                    return False, "Odd reply from the rotor bridge"
                if r != "RPRT 0":
                    return False, "Rotor: error " + r[5:]
                return True, ""
            except OSError:
                self.drop()
                return False, "Rotor bridge not responding"

    def loop(self):
        while True:
            self.poll()
            time.sleep(0.4)


rotor = Rotor()


# ------------------------------------------------------------------ amplificatore (spe_bridge.py)
class Amp:
    def __init__(self):
        self.s = None
        self.f = None
        self.lock = threading.Lock()

    def drop(self):
        try:
            if self.s:
                self.s.close()
        except OSError:
            pass
        self.s = self.f = None

    def req(self, c, timeout=1.5):
        with self.lock:
            try:
                if not self.s:
                    s = socket.create_connection((cfg["host"], int(cfg["amp_port"])), timeout=1.2)
                    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                    self.s, self.f = s, s.makefile("rb")
                self.s.settimeout(timeout)
                self.s.sendall((c + "\n").encode())
                r = self.f.readline()
                if not r:
                    raise OSError("chiuso")
                return r.decode(errors="replace").strip()
            except OSError:
                self.drop()
                return None

    @staticmethod
    def parse(r):
        p = r.split("|")
        if len(p) < 18:
            return None
        def fl(x):
            try:
                return float(x)
            except ValueError:
                return 0.0
        def it(x):
            try:
                return int(float(x))
            except ValueError:
                return 0
        c0 = lambda x: x[:1] or "-"
        return {"id": p[1], "op": p[2] == "O", "tx": p[3] == "T", "bank": c0(p[4]), "input": c0(p[5]),
                "band": it(p[6]), "ant": c0(p[7]), "atu": c0(p[8]), "level": c0(p[9]), "pout": it(p[10]),
                "swrAtu": fl(p[11]), "swrAnt": fl(p[12]), "vpa": fl(p[13]), "ipa": fl(p[14]), "temp": it(p[15]),
                "warn": c0(p[16]), "alarm": c0(p[17])}

    def poll(self):
        r = self.req("STATUS")
        with lock:
            a = state["amp"]
            if r is None:
                a["link"] = 0
            elif r.startswith("ST|"):
                st = self.parse(r)
                if st is None:
                    a["link"], a["err"] = 4, "bad reply"
                else:
                    a["link"], a["st"], a["at"] = 2, st, time.time()
            elif r == "NOLINK":
                a["link"] = 1
            elif r == "BUSY":
                a["link"] = 3
            else:
                a["link"], a["err"] = 4, r[4:] if r.startswith("ERR|") else r

    def loop(self):
        while True:
            amp_pg = ui_page[0] in (3, 4)
            if not amp_pg and not cfg["ampmon"]:
                # sorveglianza spenta: il ponte richiude la porta USB e SPE Expert Control si puo' usare
                if self.s:
                    with self.lock:
                        self.drop()
                with lock:
                    state["amp"]["link"] = 5
                time.sleep(0.5)
                continue
            self.poll()
            with lock:
                a = state["amp"]
                link, tx = a["link"], a["st"] is not None and a["st"]["tx"]
            if link == 2:
                iv = (0.25 if tx else 0.5) if amp_pg else (0.5 if tx else 1.0)
            elif amp_pg:
                iv = 3.0
            else:
                iv = 15.0 if link == 0 else 5.0
            end = time.time() + iv
            while time.time() < end and (ui_page[0] in (3, 4)) == amp_pg:
                time.sleep(0.05)


amp = Amp()


# ------------------------------------------------------------------ DX cluster (dx_cluster.py)
class Cluster:
    def __init__(self):
        self.seen = []
        self.primed = False

    def fetch(self):
        try:
            s = socket.create_connection((cfg["host"], int(cfg["cx_port"])), timeout=1.5)
        except OSError:
            return None
        try:
            s.settimeout(2.5)
            s.sendall(b"SPOTS\n")
            f = s.makefile("rb")
            out = []
            while True:
                raw = f.readline()
                if not raw:
                    return None
                line = raw.decode(errors="replace").strip()
                if line == "END":
                    return out
                p = line.split("|")
                if len(p) < 8:
                    continue
                try:
                    b = BANDN.index(p[7]) if p[7] in BANDN else -1
                    out.append({"freq": float(p[0]), "call": p[1], "name": p[2], "az": int(p[3]), "km": int(p[4]),
                                "st": p[5][:1] or "W", "min": int(p[6]), "b": b})
                except ValueError:
                    pass
        except OSError:
            return None
        finally:
            s.close()

    def alert(self, spots):
        mask = int(cfg["bands"])
        for q in reversed(spots):   # dal piu' vecchio al piu' recente
            if q["st"] != "N" or q["b"] < 0 or not (mask >> q["b"]) & 1:
                continue
            k = "%s|%d" % (q["call"], q["b"])
            if k in self.seen:
                continue
            self.seen.append(k)
            del self.seen[:-64]
            if self.primed:
                ban = dict(q, id="%s-%d" % (k, int(time.time())), t=time.time(), band=BANDN[q["b"]])
                with lock:
                    state["banner"] = ban
                log("NEW DXCC", q["call"], q["name"], BANDN[q["b"]], q["freq"])
                if cfg.get("notify"):
                    notify("NEW DXCC  %s" % q["call"], "%s  -  %s  %.1f kHz  az %d" % (q["name"], BANDN[q["b"]], q["freq"], q["az"]))
        self.primed = True

    def loop(self):
        while True:
            sp = self.fetch()
            with lock:
                state["cx"]["ok"] = sp is not None
                if sp is not None:
                    state["cx"]["spots"] = sp
                    state["cx"]["at"] = time.time()
            if sp is not None:
                self.alert(sp)
            iv = (8 if ui_page[0] == 2 else 20) if sp is not None else (20 if ui_page[0] == 2 else 60)
            end = time.time() + iv
            pg = ui_page[0]
            while time.time() < end and not (ui_page[0] == 2 and pg != 2):
                time.sleep(0.2)


cluster = Cluster()


def notify(title, text):
    def esc(s):
        return s.replace("\\", "\\\\").replace('"', '\\"')
    try:
        subprocess.Popen(["osascript", "-e", 'display notification "%s" with title "%s" sound name "Glass"' % (esc(text), esc(title))],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except OSError:
        pass


# ------------------------------------------------------------------ commutatore d'antenna (HTTP)
class Ant:
    def __init__(self):
        self.lock = threading.Lock()
        self.wait = 3.0
        self.next = 0.0
        self.seen = False
        self.sent_tx = False

    def http(self, path, timeout=1.2):
        url = "http://%s%s" % (cfg["ant_ip"], path)
        try:
            with urllib.request.urlopen(url, timeout=timeout) as r:
                return r.status, r.read().decode(errors="replace")
        except urllib.error.HTTPError as e:
            try:
                return e.code, e.read().decode(errors="replace")
            except Exception:
                return e.code, ""
        except Exception:
            return 0, ""

    @staticmethod
    def parse(body):
        if "end=1" not in body:
            return None
        st = {"ant": 1, "auto": 1, "pending": 0, "tx": 0, "band": -1, "freq": 0, "radio": "",
              "names": [""] * 5, "map": [0] * 11}
        for l in body.splitlines():
            if "=" not in l:
                continue
            k, v = l.split("=", 1)
            try:
                if k in ("ant", "auto", "pending", "tx", "band", "freq"):
                    st[k] = int(v or 0)
                elif k == "radio":
                    st["radio"] = v
                elif len(k) == 2 and k[0] == "n" and k[1] in "12345":
                    st["names"][int(k[1]) - 1] = v
                elif k == "map":
                    m = [int(x or 0) for x in v.split(",")][:11]
                    st["map"] = m + [0] * (11 - len(m))
            except ValueError:
                pass
        return st

    def cmd(self, path):
        with self.lock:
            code, body = self.http(path + ("&" if "?" in path else "?") + "fmt=txt")
            st = self.parse(body) if code else None
            with lock:
                if st is not None:
                    state["ant"] = {"link": 2, "st": st}
                else:
                    state["ant"]["link"] = 0
            if st is not None:
                self.seen, self.wait = True, 3.0
                return code
            self.wait = min(self.wait * 2, 30.0)
            self.next = time.time() + self.wait
            return 0

    def loop(self):
        probes, last_probe = 0, 0.0
        while True:
            now = time.time()
            tx = amp_tx_fresh()
            if ui_page[0] == 5:
                if now >= self.next:
                    self.cmd("/api/status")
                time.sleep(1.0)
            elif not self.seen:
                if probes < 5 and now - last_probe >= 60:
                    last_probe, probes = now, probes + 1
                    self.cmd("/api/status")
                time.sleep(1.0)
            else:
                if now >= self.next and int(now) % 5 == 0:
                    self.cmd("/api/status")
                time.sleep(1.0)
            # il commutatore non deve commutare mentre l'amplificatore e' in aria
            if self.seen and (tx or self.sent_tx) and time.time() >= self.next:
                code, _ = self.http("/api/tx?on=%d" % (1 if tx else 0))
                if code:
                    self.sent_tx = tx


ant = Ant()


# ------------------------------------------------------------------ comandi dalla finestra
def do_cmd(d):
    t = d.get("t")
    if t == "rot":
        c = str(d.get("cmd", "")).strip()
        if not c:
            return {"ok": False, "msg": "empty command"}
        if c[0] in "PM" and cfg["txlock"] and amp_tx_fresh():
            return {"ok": False, "msg": "Blocked: amplifier is on air"}
        ok, msg = rotor.cmd(c)
        return {"ok": ok, "msg": msg}
    if t == "amp":
        r = amp.req(str(d.get("cmd", "")))
        if r is None:
            return {"ok": False, "msg": "Amplifier bridge not reachable"}
        if r == "OK":
            return {"ok": True, "msg": ""}
        if r == "NOLINK":
            return {"ok": False, "msg": "Amplifier not responding (is it on?)"}
        if r == "BUSY":
            return {"ok": False, "msg": "USB port busy: close SPE Expert Control"}
        return {"ok": False, "msg": "Amplifier: " + r}
    if t == "ant":
        path = str(d.get("path", "/api/status"))
        if not path.startswith("/api/"):
            return {"ok": False, "msg": "bad path"}
        if path.startswith("/api/select") and amp_tx_fresh():
            ant.http("/api/tx?on=1")
        code = ant.cmd(path)
        if not code:
            return {"ok": False, "msg": "Antenna switch not responding", "code": 0}
        return {"ok": code == 200, "code": code, "msg": ""}
    return {"ok": False, "msg": "unknown command"}


def snapshot():
    with lock:
        s = json.loads(json.dumps(state))
    s["now"] = time.time()
    s["cfg"] = dict(cfg)
    return s


# ------------------------------------------------------------------ server della pagina locale
MIME = {".html": "text/html; charset=utf-8", ".js": "application/javascript; charset=utf-8",
        ".css": "text/css; charset=utf-8", ".json": "application/json", ".png": "image/png"}


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send(self, code, body, ctype="application/json"):
        if isinstance(body, (dict, list)):
            body = json.dumps(body)
        if isinstance(body, str):
            body = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        if u.path == "/api/ping":
            return self.send(200, {"app": APP_NAME})
        if u.path == "/api/state":
            try:
                ui_page[0] = int(q.get("page", ["0"])[0])
            except ValueError:
                pass
            ui_seen[0] = time.time()
            return self.send(200, snapshot())
        p = u.path
        if p == "/":
            p = "/index.html"
        base = DATA if p.startswith("/data/") else UI
        rel = p[len("/data/"):] if p.startswith("/data/") else p.lstrip("/")
        f = os.path.normpath(os.path.join(base, rel))
        if not f.startswith(base) or not os.path.isfile(f):
            return self.send(404, "not found", "text/plain")
        with open(f, "rb") as fh:
            self.send(200, fh.read(), MIME.get(os.path.splitext(f)[1], "application/octet-stream"))

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0") or 0)
        try:
            d = json.loads(self.rfile.read(n) or b"{}")
        except ValueError:
            return self.send(400, {"ok": False})
        if self.path == "/api/cmd":
            return self.send(200, do_cmd(d))
        if self.path == "/api/config":
            with cfg_lock:
                for k, v in d.items():
                    if k in DEFAULTS:
                        cfg[k] = v
                cfg_save()
            if "host" in d or "rot_port" in d:
                rotor.next = 0
                with rotor.lock:
                    rotor.drop()
                with amp.lock:
                    amp.drop()
            if "speed" in d:
                rotor.speed_sent = None
            if "ant_ip" in d:
                ant.next, ant.seen = 0, False
            return self.send(200, {"ok": True, "cfg": cfg})
        if self.path == "/api/banner_clear":
            with lock:
                state["banner"] = None
            return self.send(200, {"ok": True})
        if self.path == "/api/kofi":          # pagina "Buy me a Coffee" di IU6CWS, nel browser
            import webbrowser
            return self.send(200, {"ok": bool(webbrowser.open(KOFI_URL))})
        self.send(404, {"ok": False})


KOFI_URL = "https://ko-fi.com/iu6cws"


def already_running():
    try:
        with urllib.request.urlopen("http://127.0.0.1:%d/api/ping" % WEB_PORT, timeout=1) as r:
            return APP_NAME in r.read().decode()
    except Exception:
        return False


def start_server():
    try:
        srv = ThreadingHTTPServer(("127.0.0.1", WEB_PORT), H)
    except OSError:
        srv = ThreadingHTTPServer(("127.0.0.1", 0), H)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return "http://127.0.0.1:%d/" % srv.server_address[1]


# ------------------------------------------------------------------ finestra
def mac_branding():
    """Nome e icona dell'app nel Dock e nella barra dei menu (invece di 'Python')."""
    try:
        from Foundation import NSBundle
        info = NSBundle.mainBundle().localizedInfoDictionary() or NSBundle.mainBundle().infoDictionary()
        if info is not None:
            info["CFBundleName"] = APP_NAME
        from AppKit import NSApplication, NSImage
        icon = os.path.join(HERE, "icon.png")
        if os.path.isfile(icon):
            NSApplication.sharedApplication().setApplicationIconImage_(NSImage.alloc().initWithContentsOfFile_(icon))
    except Exception as e:
        log("branding:", e)


def main():
    if already_running():   # l'app e' gia' aperta: si apre solo un'altra finestra sulla stessa pagina
        url = "http://127.0.0.1:%d/" % WEB_PORT
        log("App gia' aperta: mostro la pagina")
        try:
            import webview
        except ImportError:
            import webbrowser
            webbrowser.open(url)
            return
        mac_branding()
        webview.create_window(APP_NAME, url, width=1200, height=748, min_size=(800, 500), background_color="#0e121a")
        webview.start()
        return
    cfg_load()
    for t in (rotor.loop, amp.loop, cluster.loop, ant.loop):
        threading.Thread(target=t, daemon=True).start()
    url = start_server()
    log("%s pronto: %s" % (APP_NAME, url))
    try:
        import webview
    except ImportError:
        log("pywebview non installato: apro il browser (installa con: python3 -m pip install --user pywebview)")
        import webbrowser
        webbrowser.open(url)
        while True:
            time.sleep(3600)
    mac_branding()
    webview.create_window("Radio Station Control  -  %s" % cfg["call"], url, width=1200, height=748,
                                min_size=(800, 500), background_color="#0e121a", text_select=False)
    webview.start()
    os._exit(0)


if __name__ == "__main__":
    if "--headless" in sys.argv:          # solo il server (per prove): nessuna finestra
        cfg_load()
        for t in (rotor.loop, amp.loop, cluster.loop, ant.loop):
            threading.Thread(target=t, daemon=True).start()
        log("pronto:", start_server())
        while True:
            time.sleep(3600)
    main()
