#!/bin/bash
# Installa (o riconfigura) tutto quello che serve sul Mac per il pannello IU6CWS:
#   - ponte rotore GS-232            (porta di rete 4533)
#   - DX cluster + log MacLoggerDX   (porta di rete 4540)
#   - ponte amplificatore SPE Expert (porta di rete 4550)
# con avvio automatico al login.
# Uso:  bash install.sh      Si puo' ripetere quando vuoi: propone le risposte dell'ultima volta.

DIR="$(cd "$(dirname "$0")" && pwd)"
DEST="$HOME/gs232"
LA="$HOME/Library/LaunchAgents"
CONF="$DEST/config.env"

echo "=================================================="
echo "  Rotor Panel IU6CWS - installazione / setup"
echo "=================================================="

# ---------- Python e pyserial
PY="$(command -v python3)"
if [ -z "$PY" ]; then
  echo "ERRORE: python3 non trovato."
  echo "Installa gli strumenti di Apple con:   xcode-select --install   poi ripeti questo script."
  exit 1
fi
echo "Python: $PY"
if ! "$PY" -c "import serial" 2>/dev/null; then
  echo "Installo pyserial (serve per parlare con rotore e amplificatore)..."
  "$PY" -m pip install pyserial 2>/dev/null || "$PY" -m pip install --user pyserial 2>/dev/null \
    || "$PY" -m pip install --user --break-system-packages pyserial
  if ! "$PY" -c "import serial" 2>/dev/null; then
    echo "ERRORE: pyserial non installato. Prova a mano:   $PY -m pip install pyserial"
    exit 1
  fi
fi

# ---------- valori dell'ultima installazione (se c'e')
CALL="IU6CWS"; LOC="JN72ib"; CHOST="cluster.ari-rivarolo.org"; CPORT="7000"
LOGDB="$HOME/Documents/MLDX_Logs/MacLoggerDX.sql"
ROTOR=""; AMP=""; AMPBAUD="115200"
[ -f "$CONF" ] && . "$CONF"

ask() {  # ask "domanda" VARIABILE   (Invio = tiene il valore tra parentesi)
  local cur="${!2}" ans
  read -r -p "$1 [$cur]: " ans
  [ -n "$ans" ] && eval "$2=\"\$ans\""
}

echo
echo "--- Dati della stazione (Invio = tiene il valore tra parentesi)"
ask "Nominativo" CALL
ask "Locatore" LOC
ask "DX cluster, indirizzo" CHOST
ask "DX cluster, porta" CPORT
ask "Log di MacLoggerDX" LOGDB
[ -f "$LOGDB" ] || echo "  ATTENZIONE: il log non c'e' in quel percorso (il cluster non parte finche' non esiste)."

# ---------- porte USB: prima fermo i ponti, altrimenti le porte risultano occupate
mkdir -p "$DEST" "$LA"
for n in bridge spe; do launchctl unload "$LA/com.gs232.$n.plist" 2>/dev/null; done
sleep 1

echo
echo "--- Porte USB"
echo "Collega ora i cavi USB del controller del rotore e dell'amplificatore (amplificatore acceso)."
read -r -p "Premi Invio quando sono collegati. "
PORTS="$(ls /dev/cu.usbserial* /dev/cu.usbmodem* /dev/cu.wchusbserial* /dev/cu.SLAB* 2>/dev/null)"
DET=""
if [ -n "$PORTS" ]; then
  echo "Controllo le porte (qualche secondo)..."
  DET="$("$PY" "$DIR/detect_ports.py" $PORTS 2>/dev/null)"
  i=1
  for p in $PORTS; do
    k="$(echo "$DET" | grep -F "$p " | awk '{print $2}')"
    echo "  $i) $p   ${k:-SCONOSCIUTA}"
    i=$((i+1))
  done
  D_ROT="$(echo "$DET" | awk '$2=="ROTORE"{print $1; exit}')"
  D_AMP="$(echo "$DET" | awk '$2=="AMPLIFICATORE"{print $1; exit}')"
  [ -n "$D_ROT" ] && ROTOR="$D_ROT"
  [ -n "$D_AMP" ] && AMP="$D_AMP"
else
  echo "  Nessuna porta USB seriale trovata."
fi

pick() {  # pick "nome" VARIABILE : numero dell'elenco, percorso completo, "no" per saltare, Invio = valore proposto
  local cur="${!2}" ans
  read -r -p "$1 - numero, percorso, oppure 'no' per saltare [${cur:-no}]: " ans
  [ -z "$ans" ] && return
  if [ "$ans" = "no" ]; then eval "$2=''"; return; fi
  case "$ans" in
    ''|*[!0-9]*) eval "$2=\"\$ans\"" ;;
    *) eval "$2=\"\$(echo \"\$PORTS\" | sed -n \"\${ans}p\")\"" ;;
  esac
}
pick "Porta del ROTORE (GS-232)" ROTOR
pick "Porta dell'AMPLIFICATORE (SPE Expert)" AMP
if [ -n "$ROTOR" ] && [ "$ROTOR" = "$AMP" ]; then
  echo "ERRORE: rotore e amplificatore non possono usare la stessa porta. Ripeti lo script."
  exit 1
fi
[ -n "$AMP" ] && ask "Amplificatore, baud" AMPBAUD

# ---------- salvo la configurazione e copio i programmi
cat > "$CONF" << CFG
CALL="$CALL"
LOC="$LOC"
CHOST="$CHOST"
CPORT="$CPORT"
LOGDB="$LOGDB"
ROTOR="$ROTOR"
AMP="$AMP"
AMPBAUD="$AMPBAUD"
CFG
cp "$DIR/gs232_bridge.py" "$DIR/dx_cluster.py" "$DIR/spe_bridge.py" "$DEST/"
[ -f "$DIR/cty.csv" ] && [ ! -f "$DEST/cty.csv" ] && cp "$DIR/cty.csv" "$DEST/"

echo
echo "Scarico l'elenco dei prefissi (cty.csv)..."
"$PY" "$DEST/dx_cluster.py" --update-cty --cty "$DEST/cty.csv" ${CTY_URL:+--cty-url "$CTY_URL"}
[ -f "$DEST/cty.csv" ] || echo "ATTENZIONE: cty.csv non scaricato. Scaricalo da https://www.country-files.com/big-cty/ e mettilo in $DEST"

# ---------- avvio automatico
plist() {  # plist nome file.log argomenti...
  local name="$1" log="$2"; shift 2
  {
    echo '<?xml version="1.0" encoding="UTF-8"?>'
    echo '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">'
    echo '<plist version="1.0"><dict>'
    echo "  <key>Label</key><string>com.gs232.$name</string>"
    echo '  <key>ProgramArguments</key><array>'
    echo "    <string>$PY</string><string>-u</string>"
    for a in "$@"; do echo "    <string>$a</string>"; done
    echo '  </array>'
    echo '  <key>RunAtLoad</key><true/><key>KeepAlive</key><true/><key>ThrottleInterval</key><integer>10</integer>'
    echo "  <key>StandardOutPath</key><string>$DEST/$log</string><key>StandardErrorPath</key><string>$DEST/$log</string>"
    echo '</dict></plist>'
  } > "$LA/com.gs232.$name.plist"
  launchctl unload "$LA/com.gs232.$name.plist" 2>/dev/null
  launchctl load "$LA/com.gs232.$name.plist"
}
remove() { launchctl unload "$LA/com.gs232.$1.plist" 2>/dev/null; rm -f "$LA/com.gs232.$1.plist"; }

echo
if [ -n "$ROTOR" ]; then plist bridge bridge.log "$DEST/gs232_bridge.py" "$ROTOR"; echo "Rotore:        avvio automatico attivo ($ROTOR)"
else remove bridge; echo "Rotore:        saltato"; fi
plist cluster cluster.log "$DEST/dx_cluster.py" --call "$CALL" --login "$CALL-2" --locator "$LOC" \
  --host "$CHOST" --port "$CPORT" --log "$LOGDB" --cty "$DEST/cty.csv"
echo "DX cluster:    avvio automatico attivo ($CHOST:$CPORT)"
if [ -n "$AMP" ]; then plist spe spe.log "$DEST/spe_bridge.py" "$AMP" "$AMPBAUD"; echo "Amplificatore: avvio automatico attivo ($AMP, $AMPBAUD baud)"
else remove spe; echo "Amplificatore: saltato"; fi

# ---------- riepilogo
sleep 4
echo
bash "$DIR/status.sh"
echo
echo "Sul display:      SETUP > 'Computer IP' = indirizzo IP di questo Mac (vedi sopra) > SAVE"
echo "In MacLoggerDX:   Settings > Rotor > Hamlib NET rotctld, 127.0.0.1 porta 4533"
echo "Se macOS chiede di consentire connessioni in entrata per Python: premi Consenti."
echo "Per cambiare porte USB o cluster in futuro: ripeti  bash install.sh"
