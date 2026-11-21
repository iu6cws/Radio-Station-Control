#!/bin/bash
# Doppio clic: mostra lo stato dei programmi.
cd "$(dirname "$0")"
bash status.sh
echo
read -r -p "Premi Invio per chiudere."
