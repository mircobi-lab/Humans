// Test del progetto Ableton. Senza argomenti prova solo i nomi delle tracce;
// con un template (.als salvato da Live) costruisce anche un set di prova.
#include <cstdio>
#include <string>

#include "als.hpp"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FALLITO riga %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(int argc, char** argv) {
    CHECK(als::canonical_track("BATTERIA") == "BATTERIA");
    CHECK(als::canonical_track("1-Batteria") == "BATTERIA");
    CHECK(als::canonical_track("Drums") == "BATTERIA");
    CHECK(als::canonical_track("02 BASSO") == "BASSO");
    CHECK(als::canonical_track("Melodia Voce") == "MELODIA VOCE");
    CHECK(als::canonical_track("Chitarre") == "CHITARRE");
    CHECK(als::canonical_track("Audio") == "");

    if (argc >= 3) {
        std::vector<als::Part> parts;
        std::vector<amt::Note> drums, bass, keys;
        for (int i = 0; i < 32; i++) {
            drums.push_back({i * 25, 10, i % 2 ? 38 : 36, 128, 72});
            bass.push_back({i * 50, 40, 33 + (i % 4) * 2, 36, 72});
        }
        keys.push_back({0, 200, 60, 4, 72});
        keys.push_back({0, 200, 64, 4, 72});
        parts.push_back({"BATTERIA", drums});
        parts.push_back({"BASSO", bass});
        parts.push_back({"TASTIERE", keys});
        parts.push_back({"FIATI", keys});  // senza traccia nel template: deve finire nel riepilogo
        auto r = als::build(argv[1], argv[2], 122.0, 0.0, parts, "HUMANS");
        std::printf("%s", r.message.c_str());
        CHECK(r.ok);
        std::string x;
        CHECK(als::gunzip_file(argv[2], &x));
        CHECK(x.find("HUMANS BATTERIA") != std::string::npos);
        CHECK(x.find("<Manual Value=\"122\" />") != std::string::npos);
        CHECK(r.message.find("FIATI: MANCA") != std::string::npos);
    }
    std::printf(fails ? "%d test falliti\n" : "tutti i test passati\n", fails);
    return fails ? 1 : 0;
}
