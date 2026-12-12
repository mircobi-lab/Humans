#!/bin/bash
# Humans - MULTITRACCIA: brano da descrizione, gia' diviso in tracce separate.
# Aprilo con clic destro > Apri (la prima volta macOS chiede conferma).
# Controlla il Mac, scarica il modello MIDI-LLM, chiede la descrizione, genera
# e apre la cartella con MIDI per strumento, MIDI per gruppo, melodia per la voce e stem WAV.
cd "$(dirname "$0")" || exit 1
DIR="$PWD"
mkdir -p risultati models
R="$DIR/risultati/rapporto.txt"
: > "$R"
log() { echo "$*" | tee -a "$R"; }
fine() {
  log ""; log "Rapporto salvato in: $R"
  [ -n "$OUT" ] && [ -d "$OUT" ] && open "$OUT" 2>/dev/null || open "$DIR/risultati" 2>/dev/null
  if [ -t 0 ]; then echo; read -r -p "Premi Invio per chiudere questa finestra..." _; fi
  exit "${1:-0}"
}

log "=== Humans MULTITRACCIA - $(date '+%d/%m/%Y %H:%M') ==="

# 1. Sblocco dei file scaricati
xattr -dr com.apple.quarantine "$DIR" 2>/dev/null
chmod +x "$DIR"/bin/* "$DIR"/*.command 2>/dev/null

# 2. Controllo del Mac
OSV=$(sw_vers -productVersion)
CPU=$(sysctl -n machdep.cpu.brand_string)
CORES=$(sysctl -n hw.physicalcpu)
RAM=$(( $(sysctl -n hw.memsize) / 1073741824 ))
AVX2=no; sysctl -n machdep.cpu.leaf7_features 2>/dev/null | grep -qw AVX2 && AVX2=si
DISK=$(df -g "$DIR" | awk 'NR==2{print $4}')
log "macOS $OSV | $CPU | $CORES core | RAM $RAM GB | AVX2: $AVX2 | disco libero: $DISK GB | $(uname -m)"
problema=0
case "$OSV" in 10.*|11.*) log "PROBLEMA: serve macOS 12 Monterey o successivo."; problema=1;; esac
[ "$AVX2" = no ] && { log "PROBLEMA: il processore non ha AVX2."; problema=1; }
[ "${DISK:-0}" -lt 4 ] && { log "PROBLEMA: servono almeno 4 GB liberi sul disco."; problema=1; }
[ $problema = 1 ] && fine 1
out=$("$DIR/bin/humans-midi" --help 2>&1 | head -3)
if ! echo "$out" | grep -q humans-midi; then log "PROBLEMA avviando humans-midi:"; log "$out"; fine 1; fi

# 3. Modello: Q8_0 sul MacBook Pro, Q4_K_M sui Mac con pochi core o poca RAM
if [ "$CORES" -le 4 ] || [ "$RAM" -lt 24 ]; then
  MOD=MIDI-LLM_Llama-3.2-1B.Q4_K_M.gguf; PROFILO="leggero (1,1 GB)"
else
  MOD=MIDI-LLM_Llama-3.2-1B.Q8_0.gguf; PROFILO="completo (1,8 GB)"
fi
log "Modello: $MOD, profilo $PROFILO"
BASE="https://huggingface.co/mradermacher/MIDI-LLM_Llama-3.2-1B-GGUF/resolve/main"
if [ -s "models/$MOD" ]; then
  log "[ok] modello gia' scaricato"
else
  echo "[scarico] $MOD (una volta sola)"
  ok=0; rc=0
  for tentativo in 1 2 3 4 5; do
    curl -fL --retry 3 --retry-all-errors --retry-delay 5 -C - -o "models/$MOD.part" "$BASE/$MOD"; rc=$?
    [ $rc = 0 ] && { ok=1; break; }
    echo "tentativo $tentativo non riuscito (codice $rc), riprovo tra 10 secondi..."; sleep 10
  done
  [ $ok = 1 ] || { log "PROBLEMA: download non riuscito (codice curl $rc). Rilancia: riprende da dove si era fermato."; fine 1; }
  mv "models/$MOD.part" "models/$MOD"; log "[scaricato] $MOD"
fi

# 4. Descrizione del brano (in inglese: il modello e' addestrato cosi')
PROMPT="${HUMANS_PROMPT:-}"
if [ -z "$PROMPT" ] && [ -t 0 ]; then
  echo
  echo "Scegli uno stile oppure scrivi la tua descrizione IN INGLESE"
  echo "(strumenti, tonalita', tempo, BPM, accordi: piu' dettagli dai, meglio segue)."
  echo
  i=0
  while IFS= read -r riga; do
    case "$riga" in ""|\#*) continue;; esac
    i=$((i+1)); ES[$i]="$riga"; echo "  $i) ${riga:0:110}..."
  done < "$DIR/esempi-prompt.txt"
  echo
  read -r -p "Numero da 1 a $i, oppure la tua descrizione: " scelta
  if [[ "$scelta" =~ ^[0-9]+$ ]] && [ "$scelta" -ge 1 ] && [ "$scelta" -le "$i" ]; then
    PROMPT="${ES[$scelta]}"
  else
    PROMPT="$scelta"
  fi
fi
[ -z "$PROMPT" ] && PROMPT=$(grep -v '^#' "$DIR/esempi-prompt.txt" | grep -m1 .)
VARIANTI="${HUMANS_VARIANTI:-2}"
SECONDI="${HUMANS_SECONDI:-60}"
log ""; log "Descrizione: $PROMPT"; log "Varianti: $VARIANTI  Durata: $SECONDI secondi"

# 5. Progetto Ableton, se c'e' il template con le tue tracce e i tuoi VST
TPL="$DIR/template-ableton/Humans-Template.als"
ALS_ARGS=()
if [ -f "$TPL" ]; then
  ALS_ARGS=(--als-template "$TPL"); log "Progetto Ableton: si', dal tuo template"
else
  log "Progetto Ableton: no, manca template-ableton/Humans-Template.als (istruzioni nella cartella)"
fi

# 6. Generazione
OUT="$DIR/risultati/$(date '+%Y-%m-%d_%H%M%S')"
mkdir -p "$OUT"
echo "$PROMPT" > "$OUT/descrizione.txt"
s=$(date +%s)
"$DIR/bin/humans-midi" --model "$DIR/models/$MOD" --prompt "$PROMPT" --out "$OUT" \
  --sf2 "$DIR/soundfont/GeneralUser-GS.sf2" --n "$VARIANTI" --seconds "$SECONDI" "${ALS_ARGS[@]}" 2>&1 | tee "$OUT/generazione.log"
if [ "${PIPESTATUS[0]}" != 0 ]; then
  log "PROBLEMA nella generazione. Ultime righe:"; tail -n 15 "$OUT/generazione.log" | tee -a "$R"; fine 1
fi
log "Tempo totale: $(( $(date +%s)-s )) secondi"
for v in "$OUT"/variante-*; do
  [ -f "$v/info.txt" ] && { log ""; log "--- $(basename "$v")"; sed -n '2,40p' "$v/info.txt" | tee -a "$R" >/dev/null; }
done
ls "$OUT"/variante-*/tutto.mid >/dev/null 2>&1 || { log "PROBLEMA: nessun brano scritto."; fine 1; }
log ""; log "FATTO. In ogni variante: tutto.mid, gruppi/, strumenti/, melodia-voce.mid, audio/ e, con il template, il progetto Ableton."
fine 0
