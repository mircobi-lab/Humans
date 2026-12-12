// humans-midi: brano multitraccia da descrizione testuale con MIDI-LLM (llama.cpp),
// diviso in tracce MIDI pulite per strumento e per gruppo, piu' stem WAV di ascolto.
//
// Uso:
//   humans-midi --model MIDI-LLM.gguf --prompt "testo in inglese" --out cartella
//               [--sf2 GeneralUser-GS.sf2] [--n 2] [--max-tokens 2046] [--seed 42]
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

#include "amt.hpp"
#include "export.hpp"
#include "gm.hpp"

#ifndef HUMANS_NO_LLAMA
#include "llama.h"
#endif

namespace fs = std::filesystem;

struct Args {
    std::string model, prompt, out = "risultati-multitraccia", sf2, tokens_in;
    std::string system = "You are a world-class composer. Please compose some music according to the following description: ";
    int n = 1, max_tokens = 2046, threads = 0;
    unsigned seed = 0;
    bool seed_set = false;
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
        "  --max-tokens N         lunghezza massima, 3 token per nota (2046)\n"
        "  --seed N  --temp T  --top-p P  --threads N\n"
        "  --bpm N                tempo fisso; senza, viene stimato dalle note\n"
        "  --tokens-in FILE       converte token gia' generati, senza modello");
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
        else if (k == "--n") a.n = std::max(1, std::atoi(val().c_str()));
        else if (k == "--max-tokens") a.max_tokens = std::clamp(std::atoi(val().c_str()), 30, 8190);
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
    if (a.tokens_in.empty() && (a.model.empty() || a.prompt.empty())) { usage(); return false; }
    return true;
}

// ------------------------------------------------------------------ esportazione

static std::string two(int i) { char b[8]; std::snprintf(b, sizeof b, "%02d", i); return b; }

static std::string safe(std::string s) {
    for (char& c : s)
        if (!std::isalnum((unsigned char)c)) c = '-';
    return s;
}

static int export_all(const std::vector<int>& tokens, const fs::path& dir, const Args& a,
                      const std::string& extra_info) {
    fs::create_directories(dir / "gruppi");
    fs::create_directories(dir / "strumenti");
    {
        std::ofstream t(dir / "tokens.txt");
        for (int x : tokens) t << x << "\n";
    }
    auto notes = amt::decode(tokens);
    if (notes.empty()) { std::fprintf(stderr, "nessuna nota valida nei token\n"); return 1; }

    exportmt::Grid g;
    if (a.bpm > 0) {
        g = exportmt::estimate_grid(notes, a.bpm, a.bpm);
        g.automatic = false;
    } else {
        g = exportmt::estimate_grid(notes);
    }

    exportmt::write_midi((dir / "tutto.mid").string(), notes, g, "HUMANS MULTITRACCIA");

    std::map<int, std::vector<amt::Note>> by_group, by_instr;
    for (auto& n : notes) {
        by_group[gm::group_of(n.instr)].push_back(n);
        by_instr[n.instr].push_back(n);
    }
    std::vector<exportmt::Stem> stems;
    fs::path audio = dir / "audio";
    for (auto& [gr, v] : by_group) {
        std::string base = two(gr) + "-" + gm::group_file(gr);
        exportmt::write_midi((dir / "gruppi" / (base + ".mid")).string(), v, g, base);
        stems.push_back({(audio / (base + ".wav")).string(), v});
    }
    for (auto& [instr, v] : by_instr) {
        std::string base = two(gm::group_of(instr)) + "-" + safe(gm::name(instr));
        exportmt::write_midi((dir / "strumenti" / (base + ".mid")).string(), v, g, gm::name(instr));
    }
    std::string lead_src;
    auto lead = exportmt::lead_line(notes, &lead_src);
    if (!lead.empty()) {
        exportmt::write_midi((dir / "melodia-voce.mid").string(), lead, g, "MELODIA VOCE", 52);
        stems.push_back({(audio / "melodia-voce.wav").string(), lead});
    }

    std::string render_msg = "no (SoundFont non indicato)";
    if (!a.sf2.empty()) {
        fs::create_directories(audio);
        std::string err;
        // il mix contiene solo le note generate: la melodia per la voce e' una copia a parte
        render_msg = exportmt::render_wavs(a.sf2, notes, stems, (audio / "mix.wav").string(),
                                           g.shift, &err) ? "si'" : ("errore: " + err);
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
    std::printf("  %zu note, %d strumenti, %.1f s, %.2f BPM -> %s\n", notes.size(),
                (int)by_instr.size(), end / 100.0, g.bpm, dir.string().c_str());
    return 0;
}

// ------------------------------------------------------------------ generazione

#ifndef HUMANS_NO_LLAMA

// Campiona solo tra i token ammessi in quella posizione della terna (tempo, durata, nota),
// con il tempo che non torna mai indietro: la sequenza e' sempre ben formata.
static int sample_range(const float* logits, int lo, int hi, float temp, float top_p, std::mt19937& rng) {
    std::vector<std::pair<float, int>> c;
    c.reserve(hi - lo);
    float mx = -1e30f;
    for (int i = lo; i < hi; i++) mx = std::max(mx, logits[amt::LLAMA_VOCAB + i]);
    double sum = 0;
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

static void batch_set(llama_batch_ext* b, const llama_token* t, int n, llama_pos p0) {
    llama_batch_ext_clear(b);
    for (int i = 0; i < n; i++) {
        int idx = llama_batch_ext_add_token(b, 0, t[i]);
        llama_pos p = p0 + i;
        llama_batch_ext_set_pos(b, idx, &p);
    }
    llama_batch_ext_set_output_logits(b, n - 1, true);
}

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
    cp.n_ctx = prompt.size() + a.max_tokens + 8;
    cp.n_batch = std::max<int>(prompt.size(), 64);
    int th = a.threads > 0 ? a.threads : std::max(1u, std::thread::hardware_concurrency() / 2);
    cp.n_threads = th;
    cp.n_threads_batch = th;
    llama_context* ctx = llama_init_from_model(model, cp);
    if (!ctx) { std::fprintf(stderr, "contesto non creato\n"); return 1; }
    llama_batch_ext* batch = llama_batch_ext_init(ctx);

    unsigned seed = a.seed_set ? a.seed : (unsigned)std::random_device{}();
    int rc = 1;
    for (int v = 1; v <= a.n; v++) {
        for (int attempt = 1; attempt <= 3; attempt++) {
            std::mt19937 rng(seed);
            llama_memory_clear(llama_get_memory(ctx), true);
            batch_set(batch, prompt.data(), prompt.size(), 0);
            if (llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch)) {
                std::fprintf(stderr, "errore nel prompt\n"); return 1;
            }
            std::printf("Variante %d (seed %u): genero", v, seed);
            std::fflush(stdout);
            auto t0 = std::chrono::steady_clock::now();
            std::vector<int> out;
            int last_time = 0;
            llama_pos pos = prompt.size();
            for (int i = 0; i < a.max_tokens; i++) {
                const float* lg = llama_get_logits_ith(ctx, -1);
                int slot = i % 3, tok;
                if (slot == 0) {
                    int hi = std::min(amt::MAX_TIME, last_time + 10 * amt::TIME_RESOLUTION + 1);
                    tok = sample_range(lg, last_time, hi, a.temp, a.top_p, rng);
                    last_time = tok;
                } else if (slot == 1) {
                    tok = sample_range(lg, amt::DUR_OFFSET, amt::NOTE_OFFSET, a.temp, a.top_p, rng);
                } else {
                    tok = sample_range(lg, amt::NOTE_OFFSET, amt::REST, a.temp, a.top_p, rng);
                }
                out.push_back(tok);
                if (slot == 2 && last_time >= amt::MAX_TIME - 1) break;  // 100 secondi raggiunti
                llama_token lt = amt::LLAMA_VOCAB + tok;
                batch_set(batch, &lt, 1, pos++);
                if (llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch)) {
                    std::fprintf(stderr, "\nerrore durante la generazione\n"); return 1;
                }
                if (i % 150 == 149) { std::printf("."); std::fflush(stdout); }
            }
            double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            std::printf(" %zu token in %.0f s (%.1f token/s)\n", out.size(), secs, out.size() / secs);
            if (amt::too_many_notes(out)) {
                std::printf("  troppe note nello stesso istante, riprovo con un altro seed\n");
                seed++;
                continue;
            }
            char info[256];
            std::snprintf(info, sizeof info,
                          "Variante: %d  Seed: %u  Temperatura: %.2f  Top-p: %.2f\n"
                          "Generazione: %zu token in %.0f s su CPU (%d thread)\n",
                          v, seed, a.temp, a.top_p, out.size(), secs, th);
            rc = export_all(out, fs::path(a.out) / ("variante-" + std::to_string(v)), a, info);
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
    if (!a.tokens_in.empty()) {
        std::ifstream f(a.tokens_in);
        std::vector<int> t;
        int x;
        while (f >> x) t.push_back(x);
        return export_all(t, fs::path(a.out), a, "Origine: token da " + a.tokens_in + "\n");
    }
#ifdef HUMANS_NO_LLAMA
    std::fprintf(stderr, "compilato senza llama.cpp: si puo' usare solo --tokens-in\n");
    return 2;
#else
    return generate(a);
#endif
}
