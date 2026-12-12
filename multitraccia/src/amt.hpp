// Vocabolario dei token MIDI di MIDI-LLM.
// MIDI-LLM usa i token dell'Anticipatory Music Transformer (codifica "arrival time"),
// spostati di LLAMA_VOCAB nel vocabolario di Llama 3.2.
// Fonte: github.com/jthickstun/anticipation, file config.py e vocab.py (commit af37397).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace amt {

constexpr int LLAMA_VOCAB = 128256;      // dimensione del vocabolario testo di Llama 3.2

constexpr int TIME_RESOLUTION = 100;     // 10 ms
constexpr int MAX_TIME = 100 * TIME_RESOLUTION;   // 100 secondi
constexpr int MAX_DUR = 10 * TIME_RESOLUTION;     // 10 secondi
constexpr int MAX_PITCH = 128;
constexpr int MAX_INSTR = 129;           // 128 programmi GM + batteria
constexpr int MAX_NOTE = MAX_PITCH * MAX_INSTR;

constexpr int TIME_OFFSET = 0;
constexpr int DUR_OFFSET = TIME_OFFSET + MAX_TIME;     // 10000
constexpr int NOTE_OFFSET = DUR_OFFSET + MAX_DUR;      // 11000
constexpr int REST = NOTE_OFFSET + MAX_NOTE;           // 27512
constexpr int CONTROL_OFFSET = REST + 1;               // 27513
constexpr int SPECIAL_OFFSET = CONTROL_OFFSET + MAX_TIME + MAX_DUR + MAX_NOTE; // 55025
constexpr int SEPARATOR = SPECIAL_OFFSET;
constexpr int AUTOREGRESS = SPECIAL_OFFSET + 1;        // 55026, il "BOS" MIDI di MIDI-LLM

constexpr int DRUMS = 128;               // strumento 128 = batteria (canale 10)

struct Note {
    int start;       // in unita' da 10 ms
    int dur;         // in unita' da 10 ms
    int pitch;       // 0-127
    int instr;       // 0-127 programma GM, 128 batteria
    int vel;         // AMT non codifica la dinamica: sempre 72
};

// Converte una sequenza di token MIDI (gia' senza lo spostamento LLAMA_VOCAB)
// in note, con le stesse regole di anticipation.convert.events_to_compound:
// pause (REST) scartate, token di controllo riportati a zero, separatori di sequenza
// gestiti accodando i blocchi. Le terne incomplete in coda vengono ignorate.
std::vector<Note> decode(const std::vector<int>& tokens);

// Vero se in qualche istante partono piu' di max_notes note
// (stesso controllo di MIDI-LLM: segnala una generazione degenerata).
bool too_many_notes(const std::vector<int>& tokens, int max_notes = 64);

}  // namespace amt
