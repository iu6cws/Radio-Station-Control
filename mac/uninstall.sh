#!/bin/bash
# Ferma e toglie l'avvio automatico (i file in ~/gs232 restano).
LA="$HOME/Library/LaunchAgents"
for n in bridge cluster spe; do
  launchctl unload "$LA/com.gs232.$n.plist" 2>/dev/null
  rm -f "$LA/com.gs232.$n.plist"
done
echo "Avvio automatico rimosso. I file in ~/gs232 non sono stati toccati (cancellali a mano se vuoi)."
