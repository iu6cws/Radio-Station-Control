#!/usr/bin/env python3
# gs232_bridge.py  (versione 4: aggiunto comando velocita' X)
# Sostituisce rotctld: il display ESP32 e MacLoggerDX si collegano qui (porta 4533)
# e questo script parla direttamente col controller GS-232 (solo azimut).
#
# Avvio:   python3 gs232_bridge.py [porta_seriale]
# Stop:    Ctrl+C

import os
import re
import socket
import sys
import threading

import serial

# ---------------- IMPOSTAZIONI (cambia solo se serve) ----------------
SERIAL_PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbserial-31310"   # si puo' passare come argomento
BAUD = 9600
TCP_PORT = 4533
MAX_AZ = 450
# ---------------------------------------------------------------------

ser = None
lock = threading.Lock()

# comandi corti di rotctld -> nome lungo
SHORT = {"p": "get_pos", "P": "set_pos", "M": "move", "S": "stop", "_": "get_info"}


def serial_lost():
    """Cavo USB staccato: esco, e macOS (launchd) mi riavvia da solo."""
    print("Seriale persa (cavo USB staccato?). Riavvio...", flush=True)
    os._exit(1)


def read_azimuth():
    """Manda C al controller e ritorna l'azimut come numero, oppure None."""
    try:
        with lock:
            ser.reset_input_buffer()
            ser.write(b"C\r")
            raw = ser.read_until(b"\r").decode(errors="replace")
    except (serial.SerialException, OSError):
        serial_lost()
    m = re.search(r"\d+", raw)
    if not m:
        return None
    return int(m.group(0))


def send(cmd):
    """Manda un comando che non ha risposta (M, R, L, S)."""
    try:
        with lock:
            ser.write(cmd.encode() + b"\r")
    except (serial.SerialException, OSError):
        serial_lost()


def execute(name, args):
    """Esegue il comando. Ritorna (codice, [(etichetta, valore), ...])."""
    if name == "get_pos":
        az = read_azimuth()
        if az is None:
            return -6, []
        return 0, [("Azimuth", "%.6f" % az), ("Elevation", "0.000000")]

    if name == "set_pos" and len(args) >= 1:
        try:
            az = int(round(float(args[0])))
        except ValueError:
            return -1, []
        if az < 0 or az > MAX_AZ:
            return -1, []
        send("M%03d" % az)
        return 0, []

    if name == "move" and len(args) >= 1:
        d = args[0].upper()
        if d in ("16", "CW"):
            send("R")
        elif d in ("8", "CCW"):
            send("L")
        else:
            return -1, []
        return 0, []

    if name == "stop":
        send("S")
        return 0, []

    # X n  -> velocita' di rotazione del GS-232B (X1 lenta ... X4 veloce), usato dal pulsante SPEED del display
    if name in ("X", "set_speed") and len(args) >= 1:
        try:
            n = int(args[0])
        except ValueError:
            return -1, []
        if n < 1 or n > 4:
            return -1, []
        send("X%d" % n)
        return 0, []

    if name == "get_info":
        return 0, [("Info", "GS-232 bridge")]

    return -4, []


def handle(line):
    """Traduce una riga rotctld (formato normale o esteso con +) in una risposta."""
    ext = line.startswith("+")
    if ext:
        line = line[1:]
    parts = line.split()
    if not parts:
        return ""
    cmd, args = parts[0], parts[1:]
    if cmd.startswith("\\"):
        name = cmd[1:]
    else:
        name = SHORT.get(cmd, cmd)

    code, vals = execute(name, args)

    if ext:  # formato esteso: intestazione, valori con etichetta, RPRT
        out = name + ":" + "".join(" " + a for a in args) + "\n"
        for k, v in vals:
            out += "%s: %s\n" % (k, v)
        return out + "RPRT %d\n" % code

    if code != 0:
        return "RPRT %d\n" % code
    if vals:
        return "".join(v + "\n" for k, v in vals)
    return "RPRT 0\n"


def client(conn, addr):
    print("Client collegato:", addr[0])
    f = conn.makefile("rwb", buffering=0)
    try:
        for raw in f:
            line = raw.decode(errors="replace").strip()
            if not line:
                continue
            reply = handle(line)
            if "get_pos" not in line and line != "p":  # le letture sono frequenti, non le stampo
                print("  %r -> %r" % (line, reply.strip()))
            f.write(reply.encode())
    except Exception as e:
        print("Errore:", e)
    finally:
        conn.close()
        print("Client scollegato")


def main():
    global ser
    try:
        ser = serial.Serial(SERIAL_PORT, BAUD, timeout=0.5)
    except (serial.SerialException, OSError) as e:
        print("Non riesco ad aprire la seriale:", e, flush=True)
        os._exit(1)
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", TCP_PORT))
    srv.listen(5)
    print("Pronto. Seriale %s, porta TCP %d." % (SERIAL_PORT, TCP_PORT))
    print("Lascia questa finestra aperta. Stop con Ctrl+C.")
    try:
        while True:
            conn, addr = srv.accept()
            threading.Thread(target=client, args=(conn, addr), daemon=True).start()
    except KeyboardInterrupt:
        print("\nChiuso.")


if __name__ == "__main__":
    main()
