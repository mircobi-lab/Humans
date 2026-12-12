// humans-midi: brano multitraccia da descrizione testuale con MIDI-LLM (llama.cpp),
// diviso in tracce MIDI pulite per strumento e per gruppo, piu' stem WAV di ascolto.
//
// Uso:
//   humans-midi --model MIDI-LLM.gguf --prompt "testo in inglese" --out cartella
//               [--sf2 GeneralUser-GS.sf2] [--n 2] [--seconds 60] [--seed 42]
//               [--temp 1.0] [--top-p 0.98] [--bpm auto|N] [--threads N]
//   humans-midi --tokens-in tokens.txt --out cartella [--sf2 ...]   (solo conversione)

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "als.hpp"
#include "amt.hpp"
#include "export.hpp"
#include "gm.hpp"

#ifndef HUMANS_NO_LLAMA
#include "llama.h"
#endif

namespace fs = std::filesystem;

struct Args {
    std::string model, prompt, out = "risultati-multitraccia", sf2, tokens_in, als_template;
    std::string system = "You are a world-class composer. Please compose some music according to the following description: ";
    int n = 1, max_tokens = 30000, threads = 0;
    double seconds = 60;
    unsigned seed = 0;
    bool seed_set = false, solo_als = false, free_instr = false;
    std::string eventi_in;
    float temp = 1.0f, top_p = 0.98f;
    double bpm = 0;  // 0 = automatico
};

static void usage() {
    std::puts(
        "humans-midi - MBStudio91 Humans, brano multitraccia da testo (MIDI-LLM)\n"
        "  --model FILE.gguf      modello MIDI-LLM in formato GGUF\n"
        "  --prompt \"...\"         descrizione del brano, in inglese\n"
        "  --prompt-file FILE     descrizione letta da file\n"
        "  --out CARTELLA         dove scrivere i risultati\n"
        "  --sf2 FILE.sf2         SoundFont per gli stem WAV di ascolto (facoltativo)\n"
        "  --n N                  quante varianti generare (1)\n"
        "  --seconds S            durata del brano in secondi (60)\n"
        "  --max-tokens N         tetto di sicurezza ai token, 3 per nota (30000)\n"
        "  --seed N  --temp T  --top-p P  --threads N\n"
        "  --bpm N                tempo fisso; senza, viene stimato dalle note\n"
        "  --als-template F.als   set di Ableton con le tue tracce e i tuoi VST: ne fa una copia\n"
        "                         con i clip del brano nelle tracce BATTERIA, BASSO, ecc.\n"
        "  --tokens-in FILE       converte token gia' generati, senza modello\n"
        "  --eventi-in FILE       riparte da eventi.txt di un brano gia' generato\n"
        "  --solo-als             con --eventi-in: crea solo il progetto Ableton\n"
        "  --strumenti-liberi     dopo la prima finestra il modello puo' aggiungere strumenti nuovi");
}

static bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; i++) {
        std::string k = argv[i];
        auto val = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "manca il valore di %s\n", k.c_str()); std::exit(2); }
            return argv[++i];
        };
        if (k == "--model") a.model = val();
        else if (k == "--prompt") a.prompt = val();
        else if (k == "--prompt-file") {
            std::ifstream f(val());
            std::stringstream ss; ss << f.rdbuf(); a.prompt = ss.str();
            while (!a.prompt.empty() && std::isspace((unsigned char)a.prompt.back())) a.prompt.pop_back();
        }
        else if (k == "--out") a.out = val();
        else if (k == "--sf2") a.sf2 = val();
        else if (k == "--als-template") a.als_template = val();
        else if (k == "--eventi-in") a.eventi_in = val();
        else if (k == "--solo-als") a.solo_als = true;
        else if (k == "--strumenti-liberi") a.free_instr = true;
        else if (k == "--n") a.n = std::max(1, std::atoi(val().c_str()));
        else if (k == "--max-tokens") a.max_tokens = std::max(30, std::atoi(val().c_str()));
        else if (k == "--seconds") a.seconds = std::clamp(std::stod(val()), 2.0, 600.0);
        else if (k == "--seed") { a.seed = (unsigned)std::stoul(val()); a.seed_set = true; }
        else if (k == "--temp") a.temp = std::stof(val());
        else if (k == "--top-p") a.top_p = std::stof(val());
        else if (k == "--threads") a.threads = std::atoi(val().c_str());
        else if (k == "--bpm") { std::string v = val(); a.bpm = v == "auto" ? 0 : std::stod(v); }
        else if (k == "--system") a.system = val();
        else if (k == "--tokens-in") a.tokens_in = val();
        else if (k == "-h" || k == "--help") { usage(); std::exit(0); }
        else { std::fprintf(stderr, "opzione sconosciuta: %s\n", k.c_str()); usage(); return false; }
    }
    if (a.tokens_in.empty() && a.eventi_in.empty() && (a.model.empty() || a.prompt.empty())) { usage(); return false; }
    return true;
}

// ------------------------------------------------------------------ esportazione

static std::string two(int i) { char b[8]; std::snprintf(b, sizeof b, "%02d", i); return b; }

static std::string safe(std::string s) {
    for (char& c : s)
        if (!std::isalnum((unsigned char)c)) c = '-';
    return s;
}

static int export_all(const std::vector<amt::Note>& notes, const fs::path& dir, const Args& a,
                      const std::string& extra_info) {
    const bool files = !a.solo_als;
    fs::create_directories(dir / "gruppi");
    fs::create_directories(dir / "strumenti");
    if (files) {
        // eventi generati in chiaro: tempo e durata in centesimi di secondo
        std::ofstream t(dir / "eventi.txt");
        t << "# inizio durata strumento altezza\n";
        for (auto& n : notes) t << n.start << " " << n.dur << " " << n.instr << " " << n.pitch << "\n";
    }
    if (notes.empty()) { std::fprintf(stderr, "nessuna nota valida nei token\n"); return 1; }

    exportmt::Grid g;
    if (a.bpm > 0) {
        g = exportmt::estimate_grid(notes, a.bpm, a.bpm);
        g.automatic = false;
    } else {
        g = exportmt::estimate_grid(notes);
    }

    if (files) exportmt::write_midi((dir / "tutto.mid").string(), notes, g, "HUMANS MULTITRACCIA");

    std::map<int, std::vector<amt::Note>> by_group, by_instr;
    for (auto& n : notes) {
        by_group[gm::group_of(n.instr)].push_back(n);
        by_instr[n.instr].push_back(n);
    }
    std::vector<exportmt::Stem> stems;
    fs::path audio = dir / "audio";
    for (auto& [gr, v] : by_group) {
        std::string base = two(gr) + "-" + gm::group_file(gr);
        if (files) exportmt::write_midi((dir / "gruppi" / (base + ".mid")).string(), v, g, base);
        stems.push_back({(audio / (base + ".wav")).string(), v});
    }
    for (auto& [instr, v] : by_instr) {
        std::string base = two(gm::group_of(instr)) + "-" + safe(gm::name(instr));
        if (files) exportmt::write_midi((dir / "strumenti" / (base + ".mid")).string(), v, g, gm::name(instr));
    }
    std::string lead_src;
    auto lead = exportmt::lead_line(notes, &lead_src);
    if (!lead.empty()) {
        if (files) exportmt::write_midi((dir / "melodia-voce.mid").string(), lead, g, "MELODIA VOCE", 52);
        stems.push_back({(audio / "melodia-voce.wav").string(), lead});
    }

    std::string render_msg = "no (SoundFont non indicato)";
    if (!a.sf2.empty() && files) {
        fs::create_directories(audio);
        std::string err;
        // il mix contiene solo le note generate: la melodia per la voce e' una copia a parte
        render_msg = exportmt::render_wavs(a.sf2, notes, stems, (audio / "mix.wav").string(),
                                           g.shift, &err) ? "si'" : ("errore: " + err);
    }

    std::string als_msg;
    if (!a.als_template.empty()) {
        std::vector<als::Part> parts;
        for (auto& [gr, v] : by_group) {
            std::string key = gm::group_file(gr);
            for (char& c : key) c = (char)std::toupper((unsigned char)c);
            parts.push_back({key, v});
        }
        if (!lead.empty()) parts.push_back({"MELODIA VOCE", lead});
        std::string name = "Humans " + dir.parent_path().filename().string() + " " + dir.filename().string() + ".als";
        auto r = als::build(a.als_template, (dir / name).string(), g.bpm, g.shift, parts, "HUMANS");
        als_msg = r.ok ? r.message : "Progetto Ableton non creato: " + r.message + "\n";
        if (!r.ok) std::fprintf(stderr, "  %s", als_msg.c_str());
    }

    if (!files) {
        std::ofstream info(dir / "info.txt", std::ios::app);
        info << "\n" << als_msg;
        std::printf("%s", als_msg.c_str());
        return als_msg.rfind("Progetto Ableton: ", 0) == 0 ? 0 : 1;
    }

    int end = 0;
    for (auto& n : notes) end = std::max(end, n.start + n.dur);
    std::ofstream info(dir / "info.txt");
    info << "HUMANS MULTITRACCIA - MBStudio91\n";
    if (!a.prompt.empty()) info << "Descrizione: " << a.prompt << "\n";
    info << extra_info;
    info << "Note: " << notes.size() << "  Durata: " << std::fixed;
    info.precision(1);
    info << end / 100.0 << " s\n";
    info.precision(2);
    info << "Tempo scritto nel MIDI: " << g.bpm << " BPM ("
         << (g.automatic ? "stimato dalle note" : "fissato") << ", aderenza alla griglia "
         << (int)std::lround(g.score * 100) << "%)\n";
    info << "Spostamento iniziale per allineare il primo battito: " << g.shift << " s\n";
    info << "Dinamica: MIDI-LLM non genera la velocity, tutte le note sono a 72.\n\n";
    info << "Strumenti:\n";
    for (int instr : [&] {
             std::vector<int> o;
             for (auto& kv : by_instr) o.push_back(kv.first);
             std::stable_sort(o.begin(), o.end(), [](int x, int y) { return gm::group_of(x) < gm::group_of(y); });
             return o;
         }()) {
        auto& v = by_instr[instr];
        info << "  " << gm::group_file(gm::group_of(instr)) << "  " << gm::name(instr) << "  ("
             << v.size() << " note)\n";
    }
    info << "\nMelodia per la voce: "
         << (lead.empty() ? "nessuno strumento adatto" : "da " + lead_src + ", portata in estensione vocale")
         << "\n";
    info << "Stem WAV: " << render_msg << "\n";
    if (!als_msg.empty()) info << "\n" << als_msg;
    std::printf("  %zu note, %d strumenti, %.1f s, %.2f BPM -> %s\n", notes.size(),
                (int)by_instr.size(), end / 100.0, g.bpm, dir.string().c_str());
    return 0;
}

// ------------------------------------------------------------------ generazione

#ifndef HUMANS_NO_LLAMA

// Campiona solo tra i token ammessi in quella posizione della terna (tempo, durata, nota),
// con il tempo che non torna mai indietro: la sequenza e' sempre ben formata.
static int sample_ranges(const float* logits, const std::vector<std::pair<int, int>>& ranges,
                         float temp, float top_p, std::mt19937& rng) {
    std::vector<std::pair<float, int>> c;
    float mx = -1e30f;
    for (auto [lo, hi] : ranges)
        for (int i = lo; i < hi; i++) mx = std::max(mx, logits[amt::LLAMA_VOCAB + i]);
    double sum = 0;
    for (auto [lo, hi] : ranges)
        for (int i = lo; i < hi; i++) {
            float p = std::exp((logits[amt::LLAMA_VOCAB + i] - mx) / std::max(temp, 1e-3f));
            c.push_back({p, i});
            sum += p;
        }
    std::sort(c.begin(), c.end(), [](auto& x, auto& y) { return x.first > y.first; });
    double acc = 0;
    size_t k = 0;
    for (; k < c.size(); k++) {
        acc += c[k].first / sum;
        if (acc >= top_p) { k++; break; }
    }
    k = std::max<size_t>(1, std::min(k, c.size()));
    double tot = 0;
    for (size_t i = 0; i < k; i++) tot += c[i].first;
    std::uniform_real_distribution<double> u(0, tot);
    double r = u(rng);
    for (size_t i = 0; i < k; i++) {
        r -= c[i].first;
        if (r <= 0) return c[i].second;
    }
    return c[k - 1].second;
}

static int sample_range(const float* logits, int lo, int hi, float temp, float top_p, std::mt19937& rng) {
    return sample_ranges(logits, {{lo, hi}}, temp, top_p, rng);
}

static void batch_set(llama_batch_ext* b, const llama_token* t, int n, llama_pos p0) {
    llama_batch_ext_clear(b);
    for (int i = 0; i < n; i++) {
        int idx = llama_batch_ext_add_token(b, 0, t[i]);
        llama_pos p = p0 + i;
        llama_batch_ext_set_pos(b, idx, &p);
    }
    llama_batch_ext_set_output_logits(b, n - 1, true);
}

// Il modello e' addestrato su finestre di circa 2048 token. Per brani piu' lunghi
// si va avanti a finestre: si tiene l'ultima meta', si riportano i suoi tempi a zero
// e si continua. Lo stile resta legato alla descrizione, la memoria e' di qualche secondo.
static const int WINDOW = 2046;  // token MIDI in contesto (682 note)
static const int KEEP = 1023;    // token tenuti quando la finestra scorre (341 note)

static int generate(const Args& a) {
    llama_backend_init();
    llama_model_params mp = llama_model_default_params();
    llama_model* model = llama_model_load_from_file(a.model.c_str(), mp);
    if (!model) { std::fprintf(stderr, "modello non caricato: %s\n", a.model.c_str()); return 1; }
    const llama_vocab* vocab = llama_model_get_vocab(model);
    const int nv = llama_vocab_n_tokens(vocab);
    if (nv < amt::LLAMA_VOCAB + amt::AUTOREGRESS + 1) {
        std::fprintf(stderr, "il modello ha %d token: non e' MIDI-LLM (ne servono almeno %d)\n", nv,
                     amt::LLAMA_VOCAB + amt::AUTOREGRESS + 1);
        return 1;
    }

    // come nell'addestramento: prompt di sistema + descrizione + spazio, poi il BOS MIDI
    std::string full = a.system + a.prompt + " ";
    int np = -llama_tokenize(vocab, full.c_str(), full.size(), nullptr, 0, true, false);
    std::vector<llama_token> prompt(np);
    llama_tokenize(vocab, full.c_str(), full.size(), prompt.data(), np, true, false);
    prompt.push_back(amt::LLAMA_VOCAB + amt::AUTOREGRESS);

    llama_context_params cp = llama_context_default_params();
    cp.n_ctx = prompt.size() + WINDOW + 8;
    cp.n_batch = prompt.size() + WINDOW + 8;
    int th = a.threads > 0 ? a.threads : std::max(1u, std::thread::hardware_concurrency() / 2);
    cp.n_threads = th;
    cp.n_threads_batch = th;
    llama_context* ctx = llama_init_from_model(model, cp);
    if (!ctx) { std::fprintf(stderr, "contesto non creato\n"); return 1; }
    llama_batch_ext* batch = llama_batch_ext_init(ctx);

    // carica prompt + contesto MIDI (tempi locali) e prepara i logit del prossimo token
    auto load = [&](const std::vector<int>& local, llama_pos* pos) {
        std::vector<llama_token> all(prompt);
        for (int t : local) all.push_back(amt::LLAMA_VOCAB + t);
        llama_memory_clear(llama_get_memory(ctx), true);
        batch_set(batch, all.data(), all.size(), 0);
        *pos = all.size();
        return llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch) == 0;
    };

    const int target = (int)std::lround(a.seconds * amt::TIME_RESOLUTION);
    unsigned seed = a.seed_set ? a.seed : (unsigned)std::random_device{}();
    int rc = 1;
    for (int v = 1; v <= a.n; v++) {
        for (int attempt = 1; attempt <= 3; attempt++) {
            std::mt19937 rng(seed);
            std::vector<int> local;            // token MIDI in contesto, tempi locali
            std::vector<amt::Note> notes;      // note con tempi assoluti
            std::vector<int> abs_times;
            int offset = 0, last_time = 0, ev_time = 0, ev_dur = 0, slides = 0;
            // Dopo la prima finestra l'orchestra resta quella: senza questo vincolo, finestra dopo
            // finestra il modello aggiunge strumenti mai chiesti (prova del 12/12: 21 strumenti su 5).
            std::vector<std::pair<int, int>> locked;
            std::string locked_names;
            llama_pos pos = 0;
            if (!load(local, &pos)) { std::fprintf(stderr, "errore nel prompt\n"); return 1; }
            std::printf("Variante %d (seed %u): genero %.0f secondi ", v, seed, a.seconds);
            std::fflush(stdout);
            auto t0 = std::chrono::steady_clock::now();
            int generated = 0, next_dot = 0;
            bool fine = false, failed = false;
            while (!fine && generated < a.max_tokens) {
                const float* lg = llama_get_logits_ith(ctx, -1);
                int slot = local.size() % 3, tok;
                if (slot == 0) {
                    int hi = std::min(amt::MAX_TIME, last_time + 10 * amt::TIME_RESOLUTION + 1);
                    tok = sample_range(lg, last_time, hi, a.temp, a.top_p, rng);
                    last_time = tok;
                    if (offset + tok >= target) { fine = true; break; }
                    ev_time = tok;
                } else if (slot == 1) {
                    tok = sample_range(lg, amt::DUR_OFFSET, amt::NOTE_OFFSET, a.temp, a.top_p, rng);
                    ev_dur = tok - amt::DUR_OFFSET;
                } else if (!locked.empty()) {
                    tok = sample_ranges(lg, locked, a.temp, a.top_p, rng);
                    int note = tok - amt::NOTE_OFFSET;
                    notes.push_back({offset + ev_time, ev_dur, note % amt::MAX_PITCH, note / amt::MAX_PITCH, 72});
                    abs_times.push_back(offset + ev_time);
                } else {
                    tok = sample_range(lg, amt::NOTE_OFFSET, amt::REST, a.temp, a.top_p, rng);
                    int note = tok - amt::NOTE_OFFSET;
                    notes.push_back({offset + ev_time, ev_dur, note % amt::MAX_PITCH, note / amt::MAX_PITCH, 72});
                    abs_times.push_back(offset + ev_time);
                }
                local.push_back(tok);
                generated++;
                int pct = std::min(100, (offset + last_time) * 100 / std::max(1, target));
                while (pct >= next_dot) { std::printf("."); std::fflush(stdout); next_dot += 10; }

                // finestra piena o tempo locale vicino al limite dei 100 secondi: scorre
                if (slot == 2 && ((int)local.size() >= WINDOW || last_time >= amt::MAX_TIME - 500)) {
                    std::vector<int> keep(local.end() - std::min<size_t>(KEEP, local.size()), local.end());
                    int base = keep[0];
                    for (size_t i = 0; i < keep.size(); i += 3) keep[i] -= base;
                    offset += base;
                    last_time -= base;
                    local.swap(keep);
                    slides++;
                    if (slides == 1 && !a.free_instr) {
                        std::map<int, int> count;
                        for (auto& n : notes) count[n.instr]++;
                        int total = (int)notes.size();
                        for (auto [instr, c] : count)
                            if (c >= 8 && c * 50 >= total) {  // almeno 8 note e il 2% del totale
                                int lo = amt::NOTE_OFFSET + instr * amt::MAX_PITCH;
                                locked.push_back({lo, lo + amt::MAX_PITCH});
                                locked_names += (locked_names.empty() ? "" : ", ") + gm::name(instr);
                            }
                        if (locked.empty())
                            locked.push_back({amt::NOTE_OFFSET, amt::REST});
                    }
                    if (!load(local, &pos)) { failed = true; break; }
                    continue;
                }
                llama_token lt = amt::LLAMA_VOCAB + tok;
                batch_set(batch, &lt, 1, pos++);
                if (llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch)) { failed = true; break; }
            }
            if (failed) { std::fprintf(stderr, "\nerrore durante la generazione\n"); return 1; }
            double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            std::printf(" %d token in %.0f s (%.1f token/s)\n", generated, secs, generated / secs);

            std::vector<int> check;
            for (int t : abs_times) check.insert(check.end(), {t, 0, 0});
            if (notes.empty() || amt::too_many_notes(check)) {
                std::printf("  generazione non valida, riprovo con un altro seed\n");
                seed++;
                continue;
            }
            char info[320];
            std::snprintf(info, sizeof info,
                          "Variante: %d  Seed: %u  Temperatura: %.2f  Top-p: %.2f\n"
                          "Generazione: %d token in %.0f s su CPU (%d thread), finestre: %d\n",
                          v, seed, a.temp, a.top_p, generated, secs, th, slides + 1);
            std::string extra = info;
            if (!locked_names.empty())
                extra += "Strumenti fissati dopo la prima finestra: " + locked_names + "\n";
            rc = export_all(notes, fs::path(a.out) / ("variante-" + std::to_string(v)), a, extra);
            break;
        }
        seed++;
    }
    llama_batch_ext_free(batch);
    llama_free(ctx);
    llama_model_free(model);
    return rc;
}
#endif

int main(int argc, char** argv) {
    Args a;
    if (!parse(argc, argv, a)) return 2;
    if (!a.eventi_in.empty()) {
        std::ifstream f(a.eventi_in);
        if (!f) { std::fprintf(stderr, "non trovo %s\n", a.eventi_in.c_str()); return 1; }
        std::vector<amt::Note> notes;
        std::string line;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream is(line);
            amt::Note n{0, 0, 0, 0, 72};
            if (is >> n.start >> n.dur >> n.instr >> n.pitch) notes.push_back(n);
        }
        return export_all(notes, fs::path(a.out), a, "Origine: " + a.eventi_in + "\n");
    }
    if (!a.tokens_in.empty()) {
        std::ifstream f(a.tokens_in);
        std::vector<int> t;
        int x;
        while (f >> x) t.push_back(x);
        return export_all(amt::decode(t), fs::path(a.out), a, "Origine: token da " + a.tokens_in + "\n");
    }
#ifdef HUMANS_NO_LLAMA
    std::fprintf(stderr, "compilato senza llama.cpp: si puo' usare solo --tokens-in\n");
    return 2;
#else
    return generate(a);
#endif
}
