#!/usr/bin/env python3
# detect_ports.py - prova a capire quale porta USB e' il rotore (GS-232) e quale l'amplificatore (SPE Expert).
# Uso:  python3 detect_ports.py /dev/cu.usbserial-AAA /dev/cu.usbserial-BBB ...
# Stampa una riga per porta:   <porta> ROTORE | AMPLIFICATORE | SCONOSCIUTA | OCCUPATA
# Il rotore risponde al comando "C" (9600 baud) con "+0nnn"; l'amplificatore (se acceso) risponde
# alla richiesta di stato (115200 baud) con un pacchetto che inizia con AA AA AA.
import re
import sys
import time

import serial


def ask(port, baud, data, wait):
    s = serial.Serial()
    s.port = port
    s.baudrate = baud
    s.timeout = 0.05
    s.dtr = False
    s.rts = False
    s.open()
    try:
        s.reset_input_buffer()
        s.write(data)
        buf = b""
        end = time.time() + wait
        while time.time() < end:
            buf += s.read(64)
        return buf
    finally:
        s.close()


def kind(port):
    try:
        r = ask(port, 9600, b"C\r", 0.7)
        if re.search(rb"\+?0\d{3}", r):
            return "ROTORE"
        time.sleep(0.2)
        r = ask(port, 115200, bytes([0x55, 0x55, 0x55, 0x01, 0x90, 0x90]), 0.7)
        if b"\xaa\xaa\xaa" in r:
            return "AMPLIFICATORE"
        return "SCONOSCIUTA"
    except Exception as e:
        t = str(e).lower()
        return "OCCUPATA" if ("busy" in t or "exclusiv" in t or "temporarily" in t) else "SCONOSCIUTA"


for p in sys.argv[1:]:
    print(p, kind(p), flush=True)
