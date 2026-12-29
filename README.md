# Radio Station Control Panel – IU6CWS

▶️ **Video:** [Radio Station Control on YouTube](https://youtu.be/Jx-niZP49TU)

A 7" touchscreen station control panel for the ham shack, built on a **Waveshare ESP32-S3-Touch-LCD-7** (800×480) in a 3D-printed case. It talks over WiFi to three small Python bridges running on a Mac, and puts everything I need while operating on one screen:

- **Antenna rotator** control (Yaesu G-1000DXC with GS-232 controller) on an azimuthal map centred on my QTH
- **DX cluster** spots checked against my **MacLoggerDX** log (new DXCC / new band highlighted)
- **SPE Expert 1.5K-FA "Taurus"** linear amplifier monitor and remote control
- Analog-style **SWR / power meter**
- **UTC / local clock** synced via NTP
- **5-output antenna switch** with automatic band selection from MacLoggerDX

QTH: Cupello, Italy – locator **JN72ib**.

![Rotator map page](docs/images/map-rotor.jpg)

---

## Screens

*Screenshots of the current pages, rendered at 800×480 by the Mac app with test data (same layout as the display).*

### MAP – antenna rotator
Azimuthal equidistant map centred on the locator entered in SETUP, with DXCC prefixes and the live antenna heading. A red arc from N to E appears while the rotator is in OVERLAP (beyond 360°).
Tap anywhere on the map (a country, a cluster spot or any point) to choose a target, then **ROTATE**. Also: CW/CCW jog, STOP, short path / long path, direct entry in degrees, rotation speed, and a **HOME** position (short tap = go home, hold 3 s = store the current heading). The small corner badge shows the amplifier state (AMP READY / ON AIR) and rotation can be locked while transmitting.

### CLOCK
Large UTC and local time with date, synced from the internet (NTP), plus the current antenna heading.

![Clock page](docs/images/clock.jpg)

### DX – DX cluster
Live spots from the DX cluster with frequency, call, country, beam heading and distance from the QTH. Each spot is compared with the MacLoggerDX log (read-only):

- **NEW** – DXCC never worked
- **BAND** – DXCC worked, but not on this band
- already worked spots are shown normally

A **BANDS** filter is available, and a "NEW DXCC" banner appears on every page when a new one is spotted.

![DX cluster page](docs/images/dx-cluster.jpg)

### TAURUS – SPE Expert 1.5K-FA amplifier
Bar-graph meters for output power, PA current and SWR, plus input, antenna, band, bank, output level, temperature, PA voltage, ATU SWR and status. Front-panel keys are available remotely: INPUT, ANT, BAND ◀/▶, TUNE, POWER, STANDBY/OPERATE, ON and OFF (hold 1 s for safety). Under **MORE**:

- **MONITOR** – keep watching the amplifier from every page (red alarm/warning banner, ON AIR indicator on the map, rotation lock)
- **TX LOCK** – block rotator movement while the amplifier is transmitting

![Taurus amplifier page](docs/images/taurus.jpg)

### METER
Classic analog-style SWR and wattmeter needles driven by the amplifier data, with peak hold and quick STANDBY/OPERATE, ANT, power level and input buttons.
Orange backlit vintage-style dials with a red needle, SWR scale green 1–2 / yellow 2–3 / red above 3, and a blue peak mark. The **PEP / AVG** button switches the wattmeter between peak and average power (last 1.5 s). **SETUP** sets the display brightness for all pages (5–100 %, saved in flash).

> **Brightness needs a small board change** (tested on Rev1.2). The stock board only switches the backlight on/off: the EN pin of the AP3032 backlight driver (U3) is driven by CH422G EXIO2 through R114 (100 Ω). The firmware outputs a 20 kHz PWM on GPIO6. Flash the firmware first, then remove **R114** and wire the round pad **P1** (BL_EN) to the **AD** pin of the *Sensor AD* connector (GPIO6). Check with a meter: one side of R114 reads 0 Ω to P1, and AD reads 0 Ω to pin 6 of the ESP32 module.
>
> ![Backlight mod](docs/images/modifica_luminosita.jpg)

![Meter page](docs/images/meter.jpg)

### ANT – antenna switch
Controls the 5-output antenna switch (separate project `Antenna_Switch_IU6CWS`) (LilyGO TTGO T-Display ESP32 + relays) over WiFi:
tap an antenna to select it, hold it 1.5 s to rename it (YAGI, QUAD, VERTICAL…), AUTO / MANUAL, and a band → antenna table (160M–6M).
In AUTO the switch follows the radio frequency, from N1MM UDP messages (port 12060: MacLoggerDX, N1MM Logger+) or from a Hamlib `rigctld` on Mac, Windows or Linux: choose it in ANT > SETUP, where the received frequency is also shown. While the amplifier is ON AIR the panel tells the switch, which holds any change until TX ends.

![Antenna switch page](docs/images/ant.jpg)

---

## Mac app

The same six pages in a window on the Mac (Mac mini M4, macOS 12 or later), resizable up to full screen.
It talks to the same bridges as the display, so the display and the app can be used at the same time.

<p><img src="docs/images/mac-app-map.png" width="49%"> <img src="docs/images/mac-app-meter.png" width="49%"></p>

- Install: double-click `mac_app/Installa App.command`. It installs [pywebview](https://pywebview.flowrl.com/) (the window, using the Safari engine) and creates **Radio Station Control.app** in Applications.
- **☕ Buy me a Coffee** button (Ko-fi) on the CLOCK page and in SETUP.
- Mouse instead of finger: CCW / CW, HOME (3 s), OFF (1 s) and the antenna tiles (1.5 s to rename) are press-and-hold, as on the display. SETUP, DEGREES, BANDS and antenna names open a dialog with keyboard input.
- Shortcuts: <kbd>Cmd</kbd>+<kbd>1</kbd>…<kbd>6</kbd> pages, <kbd>Space</kbd> stops the rotator.
- A macOS notification is shown for every NEW DXCC (can be turned off in SETUP).
- METER page as on the display: "METER TAURUS" header, **PEP / AVG** button and **SETUP** for the window brightness (all pages).
- Settings: `~/Library/Application Support/Radio Station Control/config.json`, log: `~/Library/Logs/RadioStationControl.log`.
- `mac_app/app/rsc_app.py` is a small local server (Python standard library only) that polls the bridges and the antenna switch; the UI (`mac_app/app/ui`) draws the 800×480 screens on a canvas.

## Architecture

```
 ┌──────────────────────────┐        WiFi (TCP)        ┌───────────────────────────────┐
 │ Waveshare ESP32-S3 7"    │ ───────────────────────▶ │ Mac (always on, logged in)    │
 │ touch display (this fw)  │   4533  rotator          │  gs232_bridge.py ── USB ──▶ GS-232 / G-1000DXC
 │                          │   4540  DX cluster       │  dx_cluster.py  ── telnet ─▶ DX cluster node
 │                          │   4550  amplifier        │                 └─ reads ──▶ MacLoggerDX log
 └──────────────────────────┘                          │  spe_bridge.py  ── USB ──▶ SPE Expert 1.5K-FA
                                                       └───────────────────────────────┘
```

| Component | Port | Role |
|---|---|---|
| `mac/gs232_bridge.py` | 4533 | Replaces `rotctld`: speaks the Hamlib rotctld protocol to the display **and** to MacLoggerDX, and drives the GS-232 controller over USB serial (azimuth only, 0–450°). |
| `mac/dx_cluster.py` | 4540 | Connects to a DX cluster node, resolves DXCC via `cty.csv` (country-files.com, auto-updated), computes heading/distance from the QTH, and checks each spot against the MacLoggerDX SQLite log (read-only). The node (address and telnet port) can be changed from the display: **MAP > SETUP > DX CLUSTER**; it is saved in `~/gs232/cluster_node.txt`. |
| `mac/spe_bridge.py` | 4550 | Bridge to the SPE Expert amplifier using the SPE serial protocol. The USB port is opened only while the display needs it and released after a few idle seconds, so the official *SPE Expert Control* app can still be used. |
| `mac/detect_ports.py` | – | Identifies which USB serial port is the rotator and which is the amplifier. |
| `mac/install.sh` | – | Interactive installer: asks callsign, locator, cluster, log path and USB ports, then installs the three bridges as LaunchAgents (auto-start at login). |

## Hardware

- Waveshare **ESP32-S3-Touch-LCD-7** (800×480 RGB panel, GT911 touch, 8 MB flash, OPI PSRAM)
- Yaesu **G-1000DXC** rotator with **GS-232** computer interface (USB serial)
- **SPE Expert 1.5K-FA** linear amplifier (USB)
- Mac mini M4 running **MacLoggerDX**
- 3D-printed enclosure

## Repository layout

```
src/main.cpp          display firmware (LovyanGFX)
include/map_data.h    coastline data for the map      (generated by tools/gen_data.py)
include/dxcc_data.h   DXCC prefixes and positions     (generated by tools/gen_data.py)
platformio.ini        build settings (USB and WiFi/OTA upload)
tools/gen_data.py     regenerates the two headers in include/
mac/                  Mac bridges, installer, status and uninstall scripts
mac_app/              Mac app (same pages as the display) and its installer
docs/images/          screenshots of the pages and photo of the backlight mod
LEGGIMI.txt           original setup notes (Italian)
```

## Getting started

### 1. Mac side
```bash
cd mac
bash install.sh        # or double-click Install.command
```
Answer the questions (Enter keeps the suggested value). At the end all three services should be **ACTIVE** and the Mac's IP address is shown.
Then in MacLoggerDX → *Settings → Rotor*: **Hamlib NET rotctld**, `127.0.0.1`, port `4533`.
Reserve a fixed IP for the Mac on your router.

Useful commands:
```bash
bash status.sh                              # status of all services + Mac IP
tail -f ~/gs232/bridge.log                  # rotator log  (cluster.log, spe.log for the others)
python3 ~/gs232/dx_cluster.py --update-cty  # refresh cty.csv manually
bash uninstall.sh                           # remove auto-start
```
If macOS asks to allow incoming connections for Python, click *Allow*. If the cluster log shows "Operation not permitted", give Python *Full Disk Access* (needed to read the MacLoggerDX log).

### 2. Display
Open the folder in **VS Code + PlatformIO** and press **Upload** (USB cable). Over WiFi (OTA):
```bash
pio run -e wifi -t upload --upload-port <display-ip>
```
On first boot go to **SETUP** and enter: WiFi network and password, your locator, and the Mac's IP ("Computer IP"). Settings are stored in flash.

> **Set your own OTA password before flashing.** In this repository it is a placeholder (`CHANGE_ME`): replace it in `OTA_PASS` in `src/main.cpp` and in `--auth=` in `platformio.ini` (the two must match).

## Notes
- A serial port can be used by only one program at a time. To use the SPE Expert Control app, set **MONITOR** to OFF and leave the TAURUS page (the port is released after ~8 s).
- The Mac must be on and logged in: the bridges start at login.

## AI-written code
The code in this project was written with **Claude**, Anthropic's AI model, under the direction of IU6CWS, who designed the panel, defined the requirements and tested everything on the real station. Please review it before use, especially the parts that drive the rotator and the amplifier.

## Author

Damian, **IU6CWS** – Cupello (JN72ib), Italy. 73!

- 🌐 QRZ.com: [qrz.com/db/IU6CWS](https://www.qrz.com/db/IU6CWS)
- ▶️ YouTube: [Radio Station IU6CWS](https://www.youtube.com/@RadioStationIU6CWS)
- 💻 GitHub: [github.com/iu6cws](https://github.com/iu6cws)
- ☕ Ko-fi: [ko-fi.com/iu6cws](https://ko-fi.com/iu6cws)

## License
PolyForm Noncommercial 1.0.0 – free for personal, amateur radio and other non-commercial use; commercial use only with the author's written permission. See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).

## Credits
Built with [LovyanGFX](https://github.com/lovyan03/LovyanGFX). DXCC data from [country-files.com](https://www.country-files.com/).

73 de **IU6CWS** – Damian
## Support
If you find this software useful, you can support its development with a voluntary tip (no goods or services are provided in exchange):

[![Support IU6CWS on Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20IU6CWS-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/iu6cws)

