# Antenna Switch – IU6CWS

5-output remote antenna switch built on a **LilyGO TTGO T-Display ESP32**, part of the
[Radio Station Control](https://github.com/iu6cws/Radio-Station-Control) project.

- 5 relay outputs (GPIO 25, 26, 27, 32, 33), only one on at a time (break-before-make)
- The 1.14" display shows only **ANTENNA x** (green = AUTO, amber = MANUAL)
- **AUTO**: picks the antenna by band, from the radio frequency that **MacLoggerDX** broadcasts
  on the LAN (N1MM *RadioInfo*, UDP port 12060)
- **MANUAL**: from the **ANT** page of the 7" station panel, the built-in web page
  (`http://antenna-switch.local`) or the two buttons on the board
- User-defined antenna names (YAGI, QUAD, VERTICAL…) and band → antenna table, stored in the switch
- Never switches while transmitting: the change waits until TX ends (hardware TX input,
  SPE Expert amplifier ON AIR reported by the panel, or MacLoggerDX *IsTransmitting*)
- WiFi setup via access point (`ANTENNA-SWITCH-SETUP`, http://192.168.4.1), OTA updates

## Build
VS Code + PlatformIO: open the folder and press **Upload**. Over WiFi:
`pio run -e wifi -t upload --upload-port <switch-ip>`

## HTTP API
| Request | Action |
|---|---|
| `/api/status` | JSON status (`?fmt=txt` for a simple key=value list) |
| `/api/select?ant=3` | select antenna 3 (switches to MANUAL) |
| `/api/mode?auto=1` | AUTO (`0` = MANUAL) |
| `/api/map?band=5&ant=1` | band index 5 (20M) → antenna 1 (`0` = no change) |
| `/api/name?n=1&v=YAGI` | rename antenna 1 |
| `/api/freq?hz=14205000` | feed a frequency from another program |
| `/api/tx?on=1` | transmitting (valid 2.5 s, repeat it) |

Band indexes: 0=160M 1=80M 2=60M 3=40M 4=30M 5=20M 6=17M 7=15M 8=12M 9=10M 10=6M

> Hobby relay modules do not carry high-power RF: use them to drive the coils of a real coax switch.

Setup notes in Italian: [LEGGIMI.txt](LEGGIMI.txt).

The code was written with **Claude** (Anthropic) under the direction of IU6CWS. License: PolyForm Noncommercial 1.0.0, see [LICENSE](../LICENSE) and [NOTICE.md](../NOTICE.md).

73 de **IU6CWS** – Damian
