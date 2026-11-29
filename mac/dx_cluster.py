#!/usr/bin/env python3
# dx_cluster.py
# Riceve gli spot dal DX cluster, riconosce il paese (DXCC), calcola la direzione
# dal tuo QTH e li confronta col log di MacLoggerDX (lettura sola, il log non viene modificato).
#
# Stati di uno spot:
#   N = paese MAI collegato (nuovo DXCC)
#   B = paese gia' collegato, ma non su questa banda (nuova banda)
#   W = gia' collegato
#
# Avvio:   python3 dx_cluster.py          (Ctrl+C per fermare)
# Prova:   nc 127.0.0.1 4540   poi scrivi SPOTS e premi Invio
#
# Nodo del cluster: si sceglie dal display (MAP > SETUP > DX CLUSTER) o a mano con
#   nc 127.0.0.1 4540   poi   NODE nome.del.nodo 7000
# La scelta resta in ~/gs232/cluster_node.txt e vale piu' di --host/--port.
#   NODE           risponde  NODE|nodo|porta|stato
#   NODE h p       cambia nodo e si ricollega, risponde OK oppure ERR|motivo

import argparse
import io
import math
import os
import re
import socket
import sqlite3
import threading
import time
import urllib.request
import zipfile
from urllib.parse import quote

HOME = os.path.expanduser("~")

ap = argparse.ArgumentParser()
ap.add_argument("--host", default="cluster.ari-rivarolo.org")   # nodo cluster (stesso di MacLoggerDX)
ap.add_argument("--port", type=int, default=7000)
ap.add_argument("--login", default="IU6CWS-2")                  # nominativo usato per entrare nel cluster
ap.add_argument("--call", default="IU6CWS")                     # il tuo nominativo
ap.add_argument("--locator", default="JN72ib")                  # il tuo locatore
ap.add_argument("--log", default=HOME + "/Documents/MLDX_Logs/MacLoggerDX.sql")
ap.add_argument("--cty", default=HOME + "/gs232/cty.csv")       # elenco prefissi (country-files.com)
ap.add_argument("--serve", type=int, default=4540)              # porta a cui si collega il display
ap.add_argument("--keep", type=int, default=90)                 # minuti di durata di uno spot
ap.add_argument("--all", action="store_true", help="stampa tutti gli spot, non solo N e B")
ap.add_argument("--update-cty", action="store_true", help="scarica subito cty.csv aggiornato ed esce (per provare)")
ap.add_argument("--cty-url", default=None, help="indirizzo da cui scaricare cty.csv (di solito non serve)")
ap.add_argument("--cty-days", type=int, default=7)              # ogni quanti giorni controllare gli aggiornamenti
ARGS = ap.parse_args()

# bande: (nome, kHz minimo, kHz massimo)
BANDS = [("160M", 1800, 2000), ("80M", 3500, 4000), ("60M", 5250, 5450), ("40M", 7000, 7300),
         ("30M", 10100, 10150), ("20M", 14000, 14350), ("17M", 18068, 18168), ("15M", 21000, 21450),
         ("12M", 24890, 24990), ("10M", 28000, 29700), ("6M", 50000, 54000), ("4M", 70000, 70500),
         ("2M", 144000, 148000), ("70CM", 430000, 440000)]


def band_of(khz):
    for name, lo, hi in BANDS:
        if lo <= khz <= hi:
            return name
    return "?"


# ---------------------------------------------------------------- geografia
def loc_to_latlon(loc):
    loc = loc.strip()
    lon = (ord(loc[0].upper()) - 65) * 20 - 180
    lat = (ord(loc[1].upper()) - 65) * 10 - 90
    lon += int(loc[2]) * 2
    lat += int(loc[3])
    if len(loc) >= 6:
        lon += (ord(loc[4].upper()) - 65) * (5 / 60) + 2.5 / 60
        lat += (ord(loc[5].upper()) - 65) * (2.5 / 60) + 1.25 / 60
    else:
        lon += 1
        lat += 0.5
    return lat, lon


def az_km(lat1, lon1, lat2, lon2):
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dl = math.radians(lon2 - lon1)
    y = math.sin(dl) * math.cos(p2)
    x = math.cos(p1) * math.sin(p2) - math.sin(p1) * math.cos(p2) * math.cos(dl)
    az = (math.degrees(math.atan2(y, x)) + 360) % 360
    c = math.sin(p1) * math.sin(p2) + math.cos(p1) * math.cos(p2) * math.cos(dl)
    return az, math.acos(max(-1.0, min(1.0, c))) * 6371.0


# ---------------------------------------------------------------- prefissi (cty.csv)
class Cty:
    SUFFIX = {"P", "M", "MM", "AM", "QRP", "A", "B", "LH", "LGT"}

    def __init__(self, path):
        self.exact, self.prefix, self.ent = {}, {}, {}
        self.maxlen = 1
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                cols = line.strip().split(",", 9)
                if len(cols) < 10 or not cols[2].strip().isdigit():
                    continue
                try:
                    adif = int(cols[2])
                    name = cols[1].strip().strip('"')
                    lat, lon = float(cols[6]), float(cols[7])
                except ValueError:
                    continue
                # le righe con "*" (es. *IT9 Sicilia, *IG9) sono zone dello stesso paese DXCC:
                # non devono sostituire nome e posizione del paese principale (es. Italia 248)
                if not cols[0].strip().startswith("*") or adif not in self.ent:
                    self.ent[adif] = [name, lat, lon]
                self.prefix[cols[0].strip().lstrip("*").upper()] = adif
                for tok in cols[9].replace(";", " ").split():
                    t = re.sub(r"\(.*?\)|\[.*?\]|<.*?>|\{.*?\}|~.*?~", "", tok).upper()
                    if not t:
                        continue
                    if t.startswith("="):
                        self.exact[t[1:]] = adif
                    else:
                        self.prefix[t.lstrip("*")] = adif
        if not self.ent:
            raise RuntimeError("cty.csv non letto: formato inatteso")
        self.maxlen = max(len(p) for p in self.prefix)
        # il segno della longitudine cambia da file a file: usiamo l'Italia (248) come controllo
        it = self.ent.get(248)
        if it and it[2] < 0:
            for e in self.ent.values():
                e[2] = -e[2]

    def main_part(self, c):
        if "/" not in c:
            return c
        parts = [p for p in c.split("/") if p]
        good = [p for p in parts if p not in self.SUFFIX and not p.isdigit()]
        if not good:
            return parts[0] if parts else c
        return min(good, key=len) if len(good) > 1 else good[0]

    def lookup(self, call):
        c = call.upper()
        if c in self.exact:
            return self.exact[c]
        m = self.main_part(c)
        if m in self.exact:
            return self.exact[m]
        for n in range(min(len(m), self.maxlen), 0, -1):
            a = self.prefix.get(m[:n])
            if a:
                return a
        return None


# ---------------------------------------------------------------- aggiornamento automatico di cty.csv
CTY_URLS = ["https://www.country-files.com/bigcty/cty.csv",
            "https://www.country-files.com/bigcty/download/"]   # il secondo e' uno zip: lo gestiamo


def fetch_cty():
    """Scarica cty.csv (anche se arriva dentro uno zip). Ritorna i byte del file."""
    last = None
    for url in ([ARGS.cty_url] if ARGS.cty_url else CTY_URLS):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "dx_cluster/1.0 (IU6CWS)"})
            data = urllib.request.urlopen(req, timeout=30).read()
            if data[:2] == b"PK":
                with zipfile.ZipFile(io.BytesIO(data)) as z:
                    name = next((n for n in z.namelist() if n.lower().endswith("cty.csv")), None)
                    if not name:
                        raise ValueError("lo zip non contiene cty.csv")
                    data = z.read(name)
            return data
        except Exception as e:
            last = e
            print("cty.csv: %s non riuscito (%s)" % (url, e), flush=True)
    raise RuntimeError("nessun indirizzo ha funzionato (%s)" % last)


def update_cty():
    """Scarica, controlla e sostituisce cty.csv. Il vecchio file resta se qualcosa non torna.
    Ritorna True se il file e' cambiato."""
    global cty, my_dxcc
    data = fetch_cty()
    tmp = ARGS.cty + ".new"
    with open(tmp, "wb") as f:
        f.write(data)
    try:
        new = Cty(tmp)
        if len(new.ent) < 300 or 248 not in new.ent:   # controllo di buon senso: file troppo piccolo o senza l'Italia
            raise ValueError("file sospetto: %d paesi" % len(new.ent))
    except Exception:
        os.remove(tmp)
        raise
    try:
        with open(ARGS.cty, "rb") as f:
            same = f.read() == data
    except OSError:
        same = False
    if same:
        os.remove(tmp)
        os.utime(ARGS.cty, None)
        return False
    os.replace(tmp, ARGS.cty)
    with lock:
        cty = new
        my_dxcc = new.lookup(ARGS.call)
    return True


def cty_loop():
    """Ogni 6 ore controlla l'eta' del file: se ha piu' di --cty-days giorni prova ad aggiornarlo."""
    time.sleep(120)
    while True:
        try:
            if time.time() - os.path.getmtime(ARGS.cty) > ARGS.cty_days * 86400:
                changed = update_cty()
                print("cty.csv: %s (%d paesi)" % ("aggiornato" if changed else "gia' aggiornato", len(cty.ent)), flush=True)
        except Exception as e:
            print("cty.csv: aggiornamento non riuscito, resta il file attuale (%s)" % e, flush=True)
        time.sleep(6 * 3600)


# ---------------------------------------------------------------- log di MacLoggerDX
class LogData:
    def __init__(self):
        self.worked = set()   # numeri DXCC collegati
        self.wb = set()       # (DXCC, banda)
        self.conf = set()     # numeri DXCC confermati (QSL / LoTW / eQSL ricevuta)
        self.qsl_cols = []    # colonne del log usate per capire se un QSO e' confermato
        self.qso = 0


def is_confirmed(v):
    """Valore di una colonna 'QSL ricevuta': vuoto, N, NO, 0, R (richiesta), I (ignora) = non confermato."""
    if v is None:
        return False
    t = str(v).strip().upper()
    return t not in ("", "N", "NO", "0", "R", "I", "Q", "FALSE", "NONE", "NULL")


def load_log(path):
    d = LogData()
    con = sqlite3.connect("file:" + quote(path) + "?mode=ro", uri=True, timeout=5)
    try:
        # colonne "QSL ricevuta" del log: i nomi cambiano tra le versioni, quindi le cerco
        cols = [r[1] for r in con.execute("PRAGMA table_info(qso_table_v008)")]
        d.qsl_cols = [c for c in cols if "qsl" in c.lower() and ("rec" in c.lower() or "rcvd" in c.lower())
                      and "date" not in c.lower() and "via" not in c.lower()]
        extra = "".join(', "%s"' % c for c in d.qsl_cols)
        for row in con.execute(
                "SELECT dxcc_id, band_rx%s FROM qso_table_v008 WHERE dxcc_id IS NOT NULL AND dxcc_id > 0" % extra):
            dx, band = row[0], row[1]
            d.qso += 1
            d.worked.add(int(dx))
            d.wb.add((int(dx), (band or "").strip().upper()))
            if any(is_confirmed(v) for v in row[2:]):
                d.conf.add(int(dx))
    finally:
        con.close()
    return d


# ---------------------------------------------------------------- stato condiviso
lock = threading.Lock()
spots = {}            # (nominativo, banda) -> spot
logdata = LogData()
cty = None
my_dxcc = None
my_lat = my_lon = 0.0


def status_of(sp):
    dx = sp["dxcc"]
    if dx == my_dxcc:
        return "W"
    if dx not in logdata.worked:
        return "N"
    if sp["band"] != "?" and (dx, sp["band"]) not in logdata.wb:
        return "B"
    if logdata.qsl_cols and dx not in logdata.conf:
        return "C"        # paese collegato ma mai confermato
    return "W"


def add_spot(freq, call, spotter, comment):
    dx = cty.lookup(call)
    if dx is None:
        return
    name, lat, lon = cty.ent[dx]
    az, km = az_km(my_lat, my_lon, lat, lon)
    sp = dict(t=time.time(), freq=freq, call=call.upper(), spotter=spotter, comment=comment,
              dxcc=dx, name=name, az=az, km=km, band=band_of(freq))
    with lock:
        spots[(sp["call"], sp["band"])] = sp
        st = status_of(sp)
    if st in ("N", "B") or ARGS.all:
        tag = {"N": "*** NEW DXCC ***", "B": "new band", "C": "not confirmed", "W": ""}[st]
        print("%s  %9.1f  %-4s %-10s %-22s az %3d  %5d km  %s" % (
            time.strftime("%H:%M:%SZ", time.gmtime()), freq, sp["band"], sp["call"], name[:22],
            round(az) % 360, round(km), tag), flush=True)


# ---------------------------------------------------------------- cluster
NODE_FILE = os.path.join(HOME, "gs232", "cluster_node.txt")
node = [ARGS.host, ARGS.port]          # nodo in uso (puo' cambiare dal display)
node_state = ["starting"]              # connecting / connected / errore
node_change = threading.Event()        # chiede di ricollegarsi al nodo nuovo


def node_load():
    try:
        h, p = open(NODE_FILE).read().split()[:2]
        if h and 0 < int(p) < 65536:
            node[0], node[1] = h, int(p)
    except (OSError, ValueError):
        pass


def node_set(h, p):
    h = h.strip().lower()
    if not re.match(r"^[a-z0-9.\-]{1,80}$", h) or not 0 < p < 65536:
        return "ERR|bad address or port"
    node[0], node[1] = h, p
    try:
        os.makedirs(os.path.dirname(NODE_FILE), exist_ok=True)
        with open(NODE_FILE, "w") as f:
            f.write("%s %d\n" % (h, p))
    except OSError as e:
        return "ERR|not saved: %s" % e
    node_state[0] = "connecting"
    node_change.set()
    print("Cluster: nuovo nodo %s:%d (dal display)" % (h, p), flush=True)
    return "OK"


SPOT_RE = re.compile(r"^DX de\s+([A-Z0-9/#\-]+):\s+(\d+(?:\.\d+)?)\s+(\S+)\s+(.*?)\s*(\d{4})Z", re.I)
IAC = re.compile(rb"\xff[\xfb-\xfe].|\xff\xff|\xff[\xf0-\xfa]")


def cluster_loop():
    wait = 5
    while True:
        try:
            node_change.clear()
            host, port = node[0], node[1]
            node_state[0] = "connecting"
            print("Cluster: mi collego a %s:%d come %s ..." % (host, port, ARGS.login), flush=True)
            s = socket.create_connection((host, port), timeout=20)
            s.settimeout(1.0)
            t0 = last = time.time()
            logged = False
            buf = ""
            while True:
                try:
                    data = s.recv(4096)
                    if not data:
                        raise ConnectionError("chiuso dal nodo")
                    last = time.time()
                    buf += IAC.sub(b"", data).decode("latin-1")
                except socket.timeout:
                    pass
                if not logged:
                    partial = buf.rsplit("\n", 1)[-1].lower()
                    if ("call" in partial or "login" in partial) or time.time() - t0 > 15:
                        s.sendall((ARGS.login + "\r\n").encode())
                        logged = True
                        buf = ""  # scarta il benvenuto, altrimenti si attacca al primo spot
                        wait = 5
                        node_state[0] = "connected"
                        print("Cluster: accesso inviato, aspetto gli spot", flush=True)
                if "\n" in buf:
                    *lines, buf = buf.split("\n")
                    for ln in lines:
                        m = SPOT_RE.match(ln.strip())
                        if m:
                            try:
                                add_spot(float(m.group(2)), m.group(3), m.group(1), m.group(4).strip())
                            except Exception as e:
                                print("Spot ignorato:", e, flush=True)
                if time.time() - last > 600:
                    raise TimeoutError("nessun dato da 10 minuti")
                if node_change.is_set():
                    s.close()
                    wait = 0
                    raise ConnectionError("cambio nodo")
        except Exception as e:
            if node_change.is_set() or wait == 0:
                wait = 5
                continue
            node_state[0] = str(e)[:60].replace("|", "/") or "error"
            print("Cluster: %s. Riprovo tra %d s" % (e, wait), flush=True)
            node_change.wait(wait)          # un nodo nuovo dal display interrompe l'attesa
            wait = min(wait * 2, 120)


# ---------------------------------------------------------------- log: riletto ogni minuto
def log_loop():
    global logdata
    while True:
        time.sleep(60)
        try:
            d = load_log(ARGS.log)
            with lock:
                logdata = d
        except Exception as e:
            print("Log non letto (riprovo):", e, flush=True)


# ---------------------------------------------------------------- server per il display
def spot_lines(limit=30):
    now = time.time()
    with lock:
        for k in [k for k, v in spots.items() if now - v["t"] > ARGS.keep * 60]:
            del spots[k]
        items = sorted(spots.values(), key=lambda v: -v["t"])[:limit]
        out = []
        for v in items:
            out.append("%.1f|%s|%s|%d|%d|%s|%d|%s" % (
                v["freq"], v["call"], v["name"].replace("|", "/"), round(v["az"]) % 360,
                round(v["km"]), status_of(v), int((now - v["t"]) // 60), v["band"]))
    return out


def serve_client(conn):
    try:
        f = conn.makefile("rwb", buffering=0)
        for raw in f:
            line = raw.decode(errors="replace").strip()
            cmd = line.upper()
            if cmd == "NODE":
                f.write(("NODE|%s|%d|%s\n" % (node[0], node[1], node_state[0])).encode())
            elif cmd.startswith("NODE "):
                p = line.split()
                try:
                    f.write((node_set(p[1], int(p[2])) + "\n").encode())
                except (IndexError, ValueError):
                    f.write(b"ERR|use: NODE host port\n")
            elif cmd == "SPOTS":
                f.write(("\n".join(spot_lines()) + "\nEND\n").encode())
            elif cmd == "PING":
                f.write(b"PONG\n")
    except Exception:
        pass
    finally:
        conn.close()


def serve_loop():
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", ARGS.serve))
    srv.listen(5)
    while True:
        c, _ = srv.accept()
        threading.Thread(target=serve_client, args=(c,), daemon=True).start()


# ---------------------------------------------------------------- avvio
def main():
    global cty, logdata, my_dxcc, my_lat, my_lon
    if ARGS.update_cty:   # prova: scarica subito e esce
        try:
            print("Aggiornato." if update_cty() else "Gia' aggiornato (nessuna differenza).")
        except Exception as e:
            print("Non riuscito:", e)
        raise SystemExit(0)
    if not os.path.exists(ARGS.cty):
        print("Manca il file dei prefissi:", ARGS.cty)
        print("Scarica 'cty.csv' (Big CTY) da https://www.country-files.com/big-cty/ e mettilo in quella cartella.")
        raise SystemExit(1)
    node_load()
    cty = Cty(ARGS.cty)
    logdata = load_log(ARGS.log)
    my_dxcc = cty.lookup(ARGS.call)
    my_lat, my_lon = loc_to_latlon(ARGS.locator)
    print("Prefissi: %d paesi. Log: %d QSO, %d paesi collegati. Il mio paese: %s" % (
        len(cty.ent), logdata.qso, len(logdata.worked), cty.ent[my_dxcc][0] if my_dxcc else "?"), flush=True)
    if logdata.qsl_cols:
        print("Conferme: %d paesi confermati (colonne del log: %s)" % (len(logdata.conf), ", ".join(logdata.qsl_cols)), flush=True)
    else:
        print("Conferme: nel log non trovo una colonna 'QSL ricevuta', lo stato 'non confermato' resta spento", flush=True)
    for fn in (cluster_loop, log_loop, serve_loop, cty_loop):
        threading.Thread(target=fn, daemon=True).start()
    print("Pronto. Il display puo' collegarsi alla porta %d." % ARGS.serve, flush=True)
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        print("\nChiuso.")


if __name__ == "__main__":
    main()
