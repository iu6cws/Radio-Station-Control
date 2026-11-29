#!/bin/bash
# Installa l'app "Radio Station Control" sul Mac (doppio clic su questo file).
# - controlla Python 3 e installa pywebview (la finestra dell'app)
# - crea "Radio Station Control.app" in Applicazioni (oppure in ~/Applications)
# - la apre
# Si puo' ripetere quando vuoi: sostituisce l'app con la versione di questa cartella.

DIR="$(cd "$(dirname "$0")" && pwd)"
SRC="$DIR/app"
NAME="Radio Station Control"

echo "=================================================="
echo "  $NAME IU6CWS - installazione dell'app"
echo "=================================================="

# ---------- Python 3: lo stesso usato dai ponti (install.sh), altrimenti il primo che c'e'
PY=""
PL="$HOME/Library/LaunchAgents/com.gs232.cluster.plist"
if [ -f "$PL" ]; then
  PY="$(/usr/bin/plutil -extract ProgramArguments.0 raw "$PL" 2>/dev/null)"
fi
for p in "$PY" /opt/homebrew/bin/python3 /usr/local/bin/python3 /usr/bin/python3; do
  if [ -n "$p" ] && [ -x "$p" ] && "$p" -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" 2>/dev/null; then PY="$p"; break; fi
  PY=""
done
if [ -z "$PY" ]; then
  echo "ERRORE: Python 3 non trovato."
  echo "Installa gli strumenti di Apple con:   xcode-select --install   poi ripeti."
  read -r -p "Premi Invio per chiudere. "
  exit 1
fi
echo "Python: $PY ($("$PY" -V 2>&1))"

# ---------- pywebview (finestra dell'app con il motore di Safari)
if ! "$PY" -c "import webview" 2>/dev/null; then
  echo "Installo pywebview (serve per la finestra, un paio di minuti la prima volta)..."
  "$PY" -m pip install --user --upgrade pywebview 2>/dev/null \
    || "$PY" -m pip install --user --break-system-packages --upgrade pywebview 2>/dev/null \
    || "$PY" -m pip install --upgrade pywebview
fi
if "$PY" -c "import webview" 2>/dev/null; then
  echo "pywebview: ok"
else
  echo "ATTENZIONE: pywebview non installato. L'app si aprira' nel browser invece che nella sua finestra."
  echo "Per riprovare a mano:   $PY -m pip install --user pywebview"
fi

# ---------- dove metterla
DEST="/Applications"
[ -w "$DEST" ] || DEST="$HOME/Applications"
mkdir -p "$DEST"
APP="$DEST/$NAME.app"
pkill -f "$NAME.app/Contents/Resources/rsc_app.py" 2>/dev/null
sleep 0.5
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp -R "$SRC/rsc_app.py" "$SRC/ui" "$SRC/data" "$SRC/icon.png" "$APP/Contents/Resources/"

# ---------- icona (.icns) dal PNG
ICS="$(mktemp -d)/AppIcon.iconset"
mkdir -p "$ICS"
for s in 16 32 128 256 512; do
  sips -z $s $s "$SRC/icon.png" --out "$ICS/icon_${s}x${s}.png" >/dev/null 2>&1
  sips -z $((s * 2)) $((s * 2)) "$SRC/icon.png" --out "$ICS/icon_${s}x${s}@2x.png" >/dev/null 2>&1
done
iconutil -c icns "$ICS" -o "$APP/Contents/Resources/AppIcon.icns" 2>/dev/null || echo "(icona non creata: non importa)"

# ---------- programma di avvio e Info.plist
cat > "$APP/Contents/MacOS/RadioStationControl" << EOF
#!/bin/bash
# avvio dell'app: Python con il programma nella cartella Resources; messaggi nel log
R="\$(cd "\$(dirname "\$0")/../Resources" && pwd)"
LOG="\$HOME/Library/Logs/RadioStationControl.log"
[ -f "\$LOG" ] && [ \$(stat -f %z "\$LOG") -gt 1000000 ] && mv "\$LOG" "\$LOG.old"
exec "$PY" -u "\$R/rsc_app.py" >> "\$LOG" 2>&1
EOF
chmod +x "$APP/Contents/MacOS/RadioStationControl"

VER="$(date +%Y.%m.%d)"
cat > "$APP/Contents/Info.plist" << EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>$NAME</string>
  <key>CFBundleDisplayName</key><string>$NAME</string>
  <key>CFBundleIdentifier</key><string>com.iu6cws.radiostationcontrol</string>
  <key>CFBundleExecutable</key><string>RadioStationControl</string>
  <key>CFBundleIconFile</key><string>AppIcon</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VER</string>
  <key>CFBundleVersion</key><string>$VER</string>
  <key>LSMinimumSystemVersion</key><string>12.0</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.utilities</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSLocalNetworkUsageDescription</key><string>Radio Station Control talks to the antenna switch on your local network.</string>
</dict></plist>
EOF

xattr -dr com.apple.quarantine "$APP" 2>/dev/null
touch "$APP"
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$APP" 2>/dev/null

echo
echo "App installata:  $APP"
echo "Si apre ora. Per averla sempre a portata: tasto destro sull'icona nel Dock > Opzioni > Mantieni nel Dock."
echo "Log dell'app:    ~/Library/Logs/RadioStationControl.log"
open "$APP"
sleep 1
