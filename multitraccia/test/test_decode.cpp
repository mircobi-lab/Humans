// Test della parte senza modello: decodifica token, griglia, melodia.
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "amt.hpp"
#include "export.hpp"
#include "gm.hpp"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FALLITO riga %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void ev(std::vector<int>& t, int time, int dur, int instr, int pitch) {
    t.push_back(amt::TIME_OFFSET + time);
    t.push_back(amt::DUR_OFFSET + dur);
    t.push_back(amt::NOTE_OFFSET + instr * 128 + pitch);
}

int main() {
    // decodifica di base, pausa scartata, terna incompleta ignorata
    std::vector<int> t;
    ev(t, 0, 50, 128, 36);
    ev(t, 0, 100, 33, 40);
    t.insert(t.end(), {amt::TIME_OFFSET + 10, amt::DUR_OFFSET + 5, amt::REST});
    ev(t, 25, 20, 0, 64);
    t.push_back(5);
    auto n = amt::decode(t);
    CHECK(n.size() == 3);
    CHECK(n[0].instr == 128 && n[0].pitch == 36 && n[0].dur == 50);
    CHECK(n[1].instr == 33 && n[1].pitch == 40);
    CHECK(n[2].start == 25 && n[2].instr == 0 && n[2].pitch == 64);
    CHECK(gm::group_of(128) == gm::BATTERIA && gm::group_of(33) == gm::BASSO &&
          gm::group_of(0) == gm::TASTIERE && gm::group_of(29) == gm::CHITARRE &&
          gm::group_of(52) == gm::VOCI && gm::group_of(81) == gm::SYNTH);

    // griglia: 100 BPM (periodo 0,60 s), primo battito a 0,23 s
    std::vector<amt::Note> beat;
    for (int k = 0; k < 64; k++) {
        int s = 23 + k * 60;
        beat.push_back({s, 10, 36, 128, 72});
        if (k % 2) beat.push_back({s, 10, 38, 128, 72});
        beat.push_back({s + 30, 5, 42, 128, 72});  // ottavi di charleston
    }
    auto g = exportmt::estimate_grid(beat);
    std::printf("griglia stimata: %.2f BPM, spostamento %.3f s, aderenza %.2f\n", g.bpm, g.shift, g.score);
    bool ok_bpm = std::fabs(g.bpm - 100) < 0.05 || std::fabs(g.bpm - 200) < 0.1 || std::fabs(g.bpm - 50) < 0.05;
    CHECK(ok_bpm);
    double p = 60.0 / g.bpm;
    double first = 0.23 + g.shift;
    double frac = std::fmod(first / p, 1.0);
    CHECK(frac < 0.01 || frac > 0.99);

    // melodia: il flauto (73) vince sul pad (89), nota alta per attacco, estensione vocale
    std::vector<amt::Note> mix;
    for (int k = 0; k < 32; k++) {
        mix.push_back({k * 50, 45, 84 + (k % 5), 73, 72});
        mix.push_back({k * 50, 45, 60, 73, 72});
        mix.push_back({k * 50, 200, 50, 89, 72});
        mix.push_back({k * 50, 40, 36, 33, 72});
    }
    std::string src;
    auto lead = exportmt::lead_line(mix, &src);
    CHECK(src == "Flute");
    CHECK(lead.size() == 32);
    int lo = 127, hi = 0;
    for (auto& x : lead) { lo = std::min(lo, x.pitch); hi = std::max(hi, x.pitch); }
    CHECK(lo >= 48 && hi <= 79);
    for (size_t i = 0; i + 1 < lead.size(); i++) CHECK(lead[i].start + lead[i].dur <= lead[i + 1].start);

    // troppe note nello stesso istante
    std::vector<int> dense;
    for (int i = 0; i < 70; i++) ev(dense, 100, 10, 0, 40 + (i % 40));
    CHECK(amt::too_many_notes(dense));
    CHECK(!amt::too_many_notes(t));

    std::printf(fails ? "%d test falliti\n" : "tutti i test passati\n", fails);
    return fails ? 1 : 0;
}
