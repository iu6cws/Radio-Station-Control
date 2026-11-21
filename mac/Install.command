#!/bin/bash
# Doppio clic per installare (apre il Terminale). Se macOS lo blocca: tasto destro > Apri.
cd "$(dirname "$0")"
bash install.sh
echo
read -r -p "Premi Invio per chiudere."
