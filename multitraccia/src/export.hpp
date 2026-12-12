// Scrittura dei file MIDI e audio a partire dalle note generate.
#pragma once
#include <string>
#include <vector>

#include "amt.hpp"

namespace exportmt {

struct Grid {
    double bpm = 120.0;     // tempo scritto nel file
    double shift = 0.0;     // secondi aggiunti a tutte le note per farle cadere sulla griglia
    double score = 0.0;     // quanto le note seguono la griglia (0-1)
    bool automatic = true;
};

// Stima il BPM dagli attacchi delle note, cosi' in Ableton le note cadono sulla griglia.
// I tempi reali non cambiano: cambia solo come vengono scritti i tick.
Grid estimate_grid(const std::vector<amt::Note>& notes, double min_bpm = 70, double max_bpm = 180);

// Linea monofonica per la voce: sceglie lo strumento piu' "cantabile",
// tiene la nota piu' alta per ogni attacco e la porta nell'estensione vocale.
std::vector<amt::Note> lead_line(const std::vector<amt::Note>& notes, std::string* source = nullptr);

// File MIDI tipo 1, una traccia per strumento, con tempo e nomi delle tracce.
bool write_midi(const std::string& path, const std::vector<amt::Note>& notes, const Grid& g,
                const std::string& title, int force_program = -1);

// Resa audio con un SoundFont (TinySoundFont), WAV 24 bit 44,1 kHz.
// Tutte le tracce usano lo stesso guadagno, quindi la somma degli stem ridà il mix.
struct Stem {
    std::string path;
    std::vector<amt::Note> notes;
};
bool render_wavs(const std::string& sf2, const std::vector<amt::Note>& all,
                 const std::vector<Stem>& stems, const std::string& mix_path, double shift,
                 std::string* err);

}  // namespace exportmt
