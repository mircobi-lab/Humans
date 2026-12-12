// Progetto Ableton Live (.als) costruito sul template dell'utente.
//
// Il template e' un set salvato da Live con una traccia MIDI per gruppo
// (BATTERIA, BASSO, CHITARRE, TASTIERE, SYNTH, ARCHI, FIATI, VOCI, ALTRO, MELODIA VOCE)
// e sopra i VST con i preset scelti. Qui non si scrive nessun dispositivo:
// il blocco XML dei plugin scritto a mano rende il set illeggibile per Live,
// quindi strumenti ed effetti restano esattamente quelli salvati nel template.
// Il programma mette i clip MIDI nelle tracce giuste e imposta il tempo.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "amt.hpp"

namespace als {

// Chiave canonica della traccia a partire dal nome scritto nel template
// (maiuscole, accenti, numeri davanti e sinonimi inglesi sono accettati). "" se non riconosciuta.
std::string canonical_track(const std::string& name);

struct Part {
    std::string key;                 // chiave canonica, es. "BATTERIA"
    std::vector<amt::Note> notes;
};

struct Result {
    bool ok = false;
    std::string message;             // errore oppure riepilogo per info.txt
};

Result build(const std::string& template_path, const std::string& out_path, double bpm,
             double shift_seconds, const std::vector<Part>& parts, const std::string& clip_prefix);

// Funzioni interne esposte per i test
bool gunzip_file(const std::string& path, std::string* out);
bool gzip_file(const std::string& path, const std::string& data);

}  // namespace als
