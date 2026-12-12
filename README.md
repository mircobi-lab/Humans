# Humans

Prova di fattibilità di MBStudio91 per voci e cori generati in locale, senza cloud, su un MacBook Pro 15" 2019 (Intel i9, 32 GB, GPU AMD).

L'obiettivo finale è un plugin VST3/AU che faccia in piccolo quello che fanno ACE Studio (voce cantata da MIDI e testo, modalità coro) e Suno (brano intero da descrizione). Prima di scrivere il plugin misuriamo i due motori open source candidati sulla macchina vera.

| Motore | Cosa fa | Licenza |
|---|---|---|
| [acestep.cpp](https://github.com/ServeurpersoCom/acestep.cpp) (ACE-Step 1.5) | brano completo da testo e liriche | MIT |
| [OpenUtau](https://github.com/stakira/OpenUtau) + DiffSinger | voce cantata da note MIDI e sillabe | MIT |

## Multitraccia

La cartella `multitraccia/` contiene `humans-midi`, che genera un brano da una descrizione in inglese con [MIDI-LLM](https://github.com/slSeanWU/MIDI-LLM) (Llama 3.2 1B addestrato a scrivere MIDI multitraccia) e lo consegna già diviso: un MIDI per strumento, un MIDI per gruppo, la linea melodica per la voce e gli stem WAV di ascolto. Le tracce nascono separate, quindi non hanno i rientri tipici della separazione di un mix.

- Il modello gira con llama.cpp sul processore, nel formato GGUF di [mradermacher](https://huggingface.co/mradermacher/MIDI-LLM_Llama-3.2-1B-GGUF): Q8_0 sul MacBook Pro, Q4_K_M sui Mac con pochi core.
- I brani più lunghi di una finestra del modello (circa 680 note) si generano a finestre che scorrono, con i tempi del contesto riportati a zero.
- La generazione è vincolata: a ogni passo il programma ammette solo token di tempo, durata o nota nell'ordine giusto, con il tempo che non torna indietro. Così ogni uscita è un MIDI valido.
- La conversione dei token segue `anticipation.convert.events_to_midi`; il test in `test/` e un confronto con lo script Python originale danno le stesse note.
- `melodia-voce.mid` si canta con OpenUtau + DiffSinger, l'altra metà di Humans.
- Con un template salvato da Live (tracce BATTERIA, BASSO, ... con i VST già caricati) scrive anche il progetto `.als`: copia il template, mette un clip per gruppo nella traccia giusta e imposta il tempo. I dispositivi non vengono mai scritti dal programma, perché il blocco di un plugin scritto a mano rende il set illeggibile; restano quelli salvati da Live.
- Gli stem WAV sono resi con TinySoundFont e il SoundFont GeneralUser GS, tutti con lo stesso guadagno: sommati ridanno il mix.

Il workflow `.github/workflows/multitraccia.yml` compila per Mac Intel, prova lo script sul runner con il modello vero e pubblica la release **multitraccia-mac-intel**. Built with Llama: vedi `pacchetto/multitraccia/NOTICE-Llama.txt`.

## Come si usa

Ogni push su `main` lancia `.github/workflows/mac-intel.yml`, che compila tutto sul runner Intel di GitHub, fa una prova di generazione sul runner e pubblica i pacchetti nella release **prova-mac-intel**.

Il riepilogo dei tempi misurati sul runner compare nella pagina del run, sezione Summary.

## Note tecniche

- OpenUtau ha tolto il supporto ai Mac Intel il 2 settembre 2026 (commit `e1200ffd`), e ONNX Runtime dalla 1.24 non pubblica più librerie x86_64 per macOS. Qui si compila il commit precedente, `d8ffda8`, con ONNX Runtime 1.23.2.
- acestep.cpp è compilato con `GGML_NATIVE=OFF` e AVX2, così gira anche sul processore del 2019, che non ha AVX-512.
- I runner `macos-15-intel` sono gli ultimi Intel offerti da GitHub, supportati fino ad agosto 2027.

## Icona

L'icona `icons/humans-1024.png` è generata da `scripts/make_icon.py` (`python3 scripts/make_icon.py icons/humans-1024.png "HUMANS"`), in stile hardware MBStudio91.
