#!/bin/bash
# Mostra se i tre programmi girano e le ultime righe dei log.   Uso:  bash status.sh
DEST="$HOME/gs232"
IP="$(ipconfig getifaddr en0 2>/dev/null || ipconfig getifaddr en1 2>/dev/null)"
echo "=========== STATO ==========="
echo "Indirizzo IP di questo Mac: ${IP:-non rilevato (Impostazioni di Sistema > Rete)}"
[ -f "$DEST/config.env" ] && . "$DEST/config.env"
check() {  # check "nome" porta
  if nc -z 127.0.0.1 "$2" 2>/dev/null; then echo "  $1 (porta $2): ATTIVO"; else echo "  $1 (porta $2): NON ATTIVO"; fi
}
check "Rotore       " 4533
check "DX cluster   " 4540
check "Amplificatore" 4550
echo "Porta USB rotore:        ${ROTOR:-non configurata}"
echo "Porta USB amplificatore: ${AMP:-non configurata}"
for f in bridge cluster spe; do
  [ -f "$DEST/$f.log" ] && { echo "--- $f.log"; tail -3 "$DEST/$f.log"; }
done
