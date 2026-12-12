#!/bin/bash
# Humans - crea il progetto Ableton per i brani gia' generati.
# Usa template-ableton/Humans-Template.als (le tue tracce con i tuoi VST)
# e mette i clip in ogni variante che non ha ancora il suo .als.
cd "$(dirname "$0")" || exit 1
DIR="$PWD"
TPL="$DIR/template-ableton/Humans-Template.als"
xattr -dr com.apple.quarantine "$DIR" 2>/dev/null
chmod +x "$DIR"/bin/* 2>/dev/null

fine() {
  if [ -t 0 ]; then echo; read -r -p "Premi Invio per chiudere questa finestra..." _; fi
  exit "${1:-0}"
}

if [ ! -f "$TPL" ]; then
  echo "Manca il template: $TPL"
  echo "Come prepararlo: template-ableton/COME-FARE-IL-TEMPLATE.txt"
  open "$DIR/template-ableton" 2>/dev/null
  fine 1
fi

fatti=0; ultimo=""
for v in "$DIR"/risultati/*/variante-*; do
  [ -f "$v/eventi.txt" ] || continue
  ls "$v"/*.als >/dev/null 2>&1 && continue
  echo "== $(basename "$(dirname "$v")") $(basename "$v")"
  if "$DIR/bin/humans-midi" --eventi-in "$v/eventi.txt" --out "$v" --als-template "$TPL" --solo-als; then
    fatti=$((fatti+1)); ultimo="$v"
  fi
done

if [ $fatti = 0 ]; then
  echo "Nessun brano da sistemare: ogni variante ha gia' il suo progetto Ableton."
  echo "Per rifarlo, cancella il file .als nella cartella della variante e rilancia."
else
  echo; echo "Progetti creati: $fatti"
  open "$ultimo"
fi
fine 0
