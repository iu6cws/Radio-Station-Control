#!/usr/bin/env python3
# spe_bridge.py
# Ponte tra il display ESP32 (rete, porta TCP 4550) e l'amplificatore SPE Expert (cavo USB sul Mac).
# Protocollo SPE (Application Programmer's Guide):  PC -> amp  55 55 55 CNT DATA CHK
#                                                    amp -> PC  AA AA AA CNT DATA CHK
#
# La porta USB si apre SOLO quando il display la usa (pagina TAURUS) e si richiude da sola dopo
# IDLE_CLOSE secondi senza richieste: cosi' l'app "SPE Expert Control" si puo' usare quando il display
# non e' sulla pagina TAURUS (la porta seriale la puo' usare un programma alla volta).
#
# Avvio:   python3 spe_bridge.py /dev/cu.usbserial-XXXX [baud]
# Stop:    Ctrl+C
#
# Comandi dal display (una riga di testo ciascuno):
#   STATUS   -> ST|id|op|tx|bank|input|band|ant|atu|level|pout|swrAtu|swrAnt|vpa|ipa|temp|warn|alarm
#               oppure NOLINK (amplificatore spento o non risponde), BUSY (porta usata da un altro programma),
#               ERR|testo
#   KEY n    -> OK / NOLINK / ERR|testo      (n = codice tasto 1..17, tranne 10)
#   OFF      -> OK / NOLINK / ERR|testo      (spegne l'amplificatore: il display chiede di tenere premuto)
#   ON       -> OK                           (accensione con le linee DTR/RTS)
#   PING     -> PONG

import errno
import socket
import sys
import threading
import time

import serial

# ---------------- IMPOSTAZIONI ----------------
SERIAL_PORT = sys.argv[1] if len(sys.argv) > 1 else ""
BAUD = int(sys.argv[2]) if len(sys.argv) > 2 else 115200
TCP_PORT = 4550
IDLE_CLOSE = 8.0       # secondi senza richieste -> chiude la porta USB
STATUS_TIMEOUT = 0.45  # attesa massima della risposta di stato
KEY_TIMEOUT = 0.5      # attesa massima della conferma di un tasto
# ----------------------------------------------

KEY_OFF = 0x0A
RCU_OFF = 0x81
CMD_STATUS = 0x90


def pkt(code):
    return bytes([0x55, 0x55, 0x55, 0x01, code, code])


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


class Parser:
    """Estrae i pacchetti AA AA AA ... dal flusso seriale (stessa logica dell'app SPE Expert Control)."""

    def __init__(self):
        self.rx = bytearray()

    def feed(self, data):
        self.rx += data
        out = []
        rx = self.rx
        while True:
            i = 0
            while i + 2 < len(rx) and not (rx[i] == 0xAA and rx[i + 1] == 0xAA and rx[i + 2] == 0xAA):
                i += 1
            if i + 2 >= len(rx):
                del rx[:max(0, len(rx) - 2)]
                return out
            if i:
                del rx[:i]
            if len(rx) < 4:
                return out
            if rx[3] == 0xAA:
                del rx[0]
                continue
            cnt = rx[3]
            if cnt == 0x43:                       # stringa di stato: 67 caratteri + 2 byte di controllo
                if len(rx) < 4 + 67 + 2:
                    return out
                data67 = bytes(rx[4:71])
                total = sum(data67)
                ok = (total & 255) == rx[71] and (total >> 8) == rx[72]
                del rx[:73]
                out.append(("status", data67.decode("latin-1"), ok))
            elif cnt == 0x6A:                     # copia del display (modo RCU): non serve, si scarta
                if len(rx) < 4 + 367:
                    return out
                del rx[:371]
            elif 1 <= cnt <= 8:                   # conferma di un tasto
                if len(rx) < 4 + cnt + 1:
                    return out
                del rx[:5 + cnt]
                out.append(("ack",))
            else:
                del rx[:3]                        # pacchetto sconosciuto: risincronizza


class Amp:
    def __init__(self):
        self.ser = None
        self.lock = threading.RLock()
        self.last_use = 0.0
        self.hold_until = 0.0

    # --- porta
    def open(self):
        if self.ser is not None:
            return
        if not SERIAL_PORT:
            raise OSError("porta seriale non configurata")
        s = serial.Serial()
        s.port = SERIAL_PORT
        s.baudrate = BAUD
        s.timeout = 0.05
        s.dtr = False            # DTR/RTS comandano l'accensione: restano bassi, si usano solo col comando ON
        s.rts = False
        s.exclusive = True
        s.open()
        s.reset_input_buffer()
        s.write(pkt(RCU_OFF))    # se un programma ha lasciato attiva la copia del display, la ferma
        self.ser = s
        log("Porta amplificatore aperta:", SERIAL_PORT)

    def close(self):
        with self.lock:
            s, self.ser = self.ser, None
        if s is not None:
            try:
                s.close()
            except Exception:
                pass
            log("Porta amplificatore chiusa")

    def exchange(self, code, want, timeout):
        """Manda un pacchetto e aspetta la risposta di tipo 'want'. Ritorna l'evento oppure None."""
        with self.lock:
            self.open()
            self.last_use = time.time()
            s = self.ser
            s.reset_input_buffer()
            s.write(pkt(code))
            par = Parser()
            end = time.time() + timeout
            while time.time() < end:
                data = s.read(max(1, s.in_waiting))
                if data:
                    for ev in par.feed(data):
                        if ev[0] == want:
                            return ev
            return None

    # --- comandi
    def status(self):
        ev = self.exchange(CMD_STATUS, "status", STATUS_TIMEOUT)
        if ev is None:
            return "NOLINK"
        f = [x.strip() for x in ev[1].split(",")]
        if len(f) < 20 or f[0] != "" or f[2] not in ("S", "O") or f[3] not in ("R", "T"):
            return "NOLINK"
        ant = f[7][:1] or "-"
        atu = f[7][1:2] or "-"
        vals = [f[1], f[2], f[3], f[4], f[5], f[6], ant, atu, f[9], f[10], f[11], f[12],
                f[13], f[14], f[15], f[18] or "N", f[19] or "N"]
        return "ST|" + "|".join(v.replace("|", "/") for v in vals)

    def key(self, code):
        ev = self.exchange(code, "ack", KEY_TIMEOUT)
        return "OK" if ev is not None else "NOLINK"

    def power_on(self):
        """Accensione: stessa sequenza DTR/RTS dell'app SPE Expert Control (MacExpert)."""
        with self.lock:
            self.open()
            s = self.ser
            self.last_use = time.time()
            self.hold_until = time.time() + 4

        def seq():
            try:
                s.dtr = True; s.rts = False
                time.sleep(0.03)
                s.dtr = False; s.rts = False
                time.sleep(0.03)
                s.dtr = False; s.rts = True
                time.sleep(1.0)
                s.dtr = True; s.rts = False
                log("Sequenza di accensione inviata")
            except Exception as e:
                log("Accensione: errore", e)

        threading.Thread(target=seq, daemon=True).start()

    def idle_loop(self):
        while True:
            time.sleep(1)
            if self.ser is not None and time.time() - self.last_use > IDLE_CLOSE and time.time() > self.hold_until:
                self.close()


amp = Amp()


def err_text(e):
    t = str(e)
    low = t.lower()
    if isinstance(e, OSError) and e.errno in (errno.EBUSY, errno.EAGAIN):
        return "BUSY"
    if "busy" in low or "exclusively" in low or "temporarily unavailable" in low:
        return "BUSY"
    return "ERR|" + t.replace("|", "/").replace("\n", " ")[:80]


def handle(line):
    parts = line.split()
    if not parts:
        return None
    cmd = parts[0].upper()
    try:
        if cmd == "PING":
            return "PONG"
        if cmd == "STATUS":
            return amp.status()
        if cmd == "KEY" and len(parts) > 1:
            n = int(parts[1])
            if n < 1 or n > 17 or n == KEY_OFF:
                return "ERR|tasto non valido"
            return amp.key(n)
        if cmd == "OFF":
            return amp.key(KEY_OFF)
        if cmd == "ON":
            amp.power_on()
            return "OK"
        return "ERR|comando sconosciuto"
    except ValueError:
        return "ERR|numero non valido"
    except (serial.SerialException, OSError) as e:
        amp.close()
        log("Errore seriale:", e)
        return err_text(e)


def client(conn, addr):
    conn.settimeout(60)
    f = conn.makefile("rwb", buffering=0)
    try:
        for raw in f:
            line = raw.decode(errors="replace").strip()
            reply = handle(line)
            if reply is None:
                continue
            if cmd_is_loud(line):
                log("  %s -> %s" % (line, reply))
            f.write((reply + "\n").encode())
    except Exception:
        pass
    finally:
        try:
            conn.close()
        except Exception:
            pass


def cmd_is_loud(line):
    """Le richieste di stato sono frequenti: non le scrivo nel log."""
    return not line.upper().startswith(("STATUS", "PING"))


def main():
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", TCP_PORT))
    srv.listen(5)
    log("Pronto. Amplificatore %s (%d baud), porta TCP %d." % (SERIAL_PORT or "(non configurato)", BAUD, TCP_PORT))
    threading.Thread(target=amp.idle_loop, daemon=True).start()
    try:
        while True:
            conn, addr = srv.accept()
            threading.Thread(target=client, args=(conn, addr), daemon=True).start()
    except KeyboardInterrupt:
        print("\nChiuso.")
        amp.close()


if __name__ == "__main__":
    main()
