#include "export.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include "gm.hpp"

#define TSF_IMPLEMENTATION
#include "../third_party/tsf.h"

namespace exportmt {

using amt::Note;
static const double PI = 3.14159265358979323846;

// ---------------------------------------------------------------- griglia

static void phase_score(const std::vector<std::pair<int, double>>& onsets, double bpm,
                        double* R, double* phase_units) {
    const double p = 6000.0 / bpm;  // periodo del battito in unita' da 10 ms
    double C = 0, S = 0, W = 0;
    for (auto& o : onsets) {
        double a = 2 * PI * o.first / p;
        C += o.second * std::cos(a);
        S += o.second * std::sin(a);
        W += o.second;
    }
    *R = W > 0 ? std::sqrt(C * C + S * S) / W : 0;
    double ph = std::atan2(S, C) / (2 * PI) * p;
    if (ph < 0) ph += p;
    *phase_units = ph;
}

Grid estimate_grid(const std::vector<Note>& notes, double min_bpm, double max_bpm) {
    Grid g;
    // peso degli attacchi: la cassa e il basso dicono dov'e' il battito
    std::map<int, double> w, beat_w;
    for (auto& n : notes) {
        w[n.start] += 1.0;
        double bw = 1.0;
        if (n.instr == amt::DRUMS && (n.pitch == 35 || n.pitch == 36)) bw = 4.0;
        else if (gm::group_of(n.instr) == gm::BASSO) bw = 2.0;
        beat_w[n.start] += bw;
    }
    std::vector<std::pair<int, double>> onsets(w.begin(), w.end());
    if (onsets.size() < 8) return g;

    // 1. tempo: quanto gli attacchi cadono sulla griglia dei sedicesimi.
    // Con molti sedicesimi la fase del solo battito si annulla, quella dei sedicesimi no.
    // I tempi doppi hanno lo stesso punteggio: una leggera preferenza per 90-140 li evita.
    auto prior = [](double bpm) {
        double x = std::log2(bpm / 115.0) / 0.8;
        return std::exp(-0.5 * x * x);
    };
    auto score16 = [&](double bpm, double* ph16) {
        double R;
        phase_score(onsets, bpm * 4, &R, ph16);
        return R * (0.85 + 0.15 * prior(bpm));
    };
    double best = -1, best_bpm = 120, ph16;
    for (double b = min_bpm; b <= max_bpm; b += 0.25) {
        double s = score16(b, &ph16);
        if (s > best) { best = s; best_bpm = b; }
    }
    for (double b = best_bpm - 0.3; max_bpm > min_bpm && b <= best_bpm + 0.3; b += 0.01) {
        double s = score16(b, &ph16);
        if (s > best) { best = s; best_bpm = b; }
    }
    best_bpm = std::round(best_bpm * 100) / 100;
    score16(best_bpm, &ph16);
    const double p = 6000.0 / best_bpm, q = p / 4;

    // 2. battito: quale dei quattro sedicesimi porta piu' casse e bassi
    double best_k = -1, phase = ph16;
    for (int k = 0; k < 4; k++) {
        double ph = std::fmod(ph16 + k * q, p), sum = 0;
        for (auto& [t, bw] : beat_w) {
            double x = std::fmod(t - ph + 100 * p, p);
            if (std::min(x, p - x) <= 3.0) sum += bw;
        }
        if (sum > best_k) { best_k = sum; phase = ph; }
    }
    g.bpm = best_bpm;
    g.shift = std::fmod(p - phase, p) / 100.0;

    // aderenza: quota di attacchi entro 30 ms dalla griglia dei sedicesimi
    double in = 0, tot = 0;
    for (auto& o : onsets) {
        double x = std::fmod(o.first + g.shift * 100.0, q);
        if (std::min(x, q - x) <= 3.0) in += o.second;
        tot += o.second;
    }
    g.score = tot > 0 ? in / tot : 0;
    return g;
}

// ---------------------------------------------------------------- melodia

std::vector<Note> lead_line(const std::vector<Note>& notes, std::string* source) {
    std::map<int, std::vector<Note>> by;
    for (auto& n : notes) {
        int gr = gm::group_of(n.instr);
        if (gr == gm::BATTERIA || gr == gm::BASSO || n.instr >= 112) continue;
        by[n.instr].push_back(n);
    }
    int best_instr = -1;
    double best = -1e9;
    for (auto& [instr, v] : by) {
        if (v.size() < 16) continue;
        double mean = 0;
        for (auto& n : v) mean += n.pitch;
        mean /= v.size();
        int mono = 0;
        int last_end = -1;
        for (auto& n : v) {
            if (n.start >= last_end) mono++;
            last_end = std::max(last_end, n.start + n.dur);
        }
        double mono_ratio = double(mono) / v.size();
        double bonus = 0;
        switch (gm::group_of(instr)) {
            case gm::VOCI: bonus = 20; break;
            case gm::FIATI: bonus = 8; break;
            case gm::ARCHI: bonus = -5; break;
            default: break;
        }
        if (instr >= 80 && instr < 88) bonus = 10;   // synth lead
        if (instr >= 88 && instr < 104) bonus = -10; // pad ed effetti
        double score = mean + bonus + 20 * mono_ratio;
        if (score > best) { best = score; best_instr = instr; }
    }
    std::vector<Note> line;
    if (best_instr < 0) return line;
    if (source) *source = gm::name(best_instr);

    // nota piu' alta per ogni attacco
    std::map<int, Note> top;
    for (auto& n : by[best_instr]) {
        auto it = top.find(n.start);
        if (it == top.end() || n.pitch > it->second.pitch) top[n.start] = n;
    }
    for (auto& [t, n] : top) line.push_back(n);
    // monofonica: ogni nota finisce dove parte la successiva
    for (size_t i = 0; i + 1 < line.size(); i++)
        line[i].dur = std::max(1, std::min(line[i].dur, line[i + 1].start - line[i].start));
    // estensione vocale: mediana tra Sol3 e Sol4
    std::vector<int> ps;
    for (auto& n : line) ps.push_back(n.pitch);
    std::nth_element(ps.begin(), ps.begin() + ps.size() / 2, ps.end());
    int med = ps[ps.size() / 2], sh = 0;
    while (med + sh > 67) sh -= 12;
    while (med + sh < 55) sh += 12;
    for (auto& n : line) {
        n.pitch = std::clamp(n.pitch + sh, 0, 127);
        n.instr = 52;
    }
    return line;
}

// ---------------------------------------------------------------- MIDI

static void put_vlq(std::vector<uint8_t>& o, uint32_t v) {
    uint8_t b[5];
    int n = 0;
    b[n++] = v & 0x7F;
    while (v >>= 7) b[n++] = 0x80 | (v & 0x7F);
    while (n) o.push_back(b[--n]);
}
static void put_be(std::vector<uint8_t>& o, uint32_t v, int bytes) {
    for (int i = bytes - 1; i >= 0; i--) o.push_back((v >> (8 * i)) & 0xFF);
}
static void put_meta_text(std::vector<uint8_t>& o, uint8_t type, const std::string& s) {
    put_vlq(o, 0);
    o.push_back(0xFF);
    o.push_back(type);
    put_vlq(o, s.size());
    o.insert(o.end(), s.begin(), s.end());
}
static void end_track(std::vector<uint8_t>& file, std::vector<uint8_t>& trk) {
    put_vlq(trk, 0);
    trk.insert(trk.end(), {0xFF, 0x2F, 0x00});
    file.insert(file.end(), {'M', 'T', 'r', 'k'});
    put_be(file, trk.size(), 4);
    file.insert(file.end(), trk.begin(), trk.end());
}

// canali: batteria sul 10 (indice 9), gli altri in ordine saltando il 10
static std::map<int, int> channel_map(const std::vector<int>& instrs) {
    std::map<int, int> ch;
    int next = 0;
    for (int i : instrs) {
        if (i == amt::DRUMS) { ch[i] = 9; continue; }
        ch[i] = next;
        next = (next + 1) % 16;
        if (next == 9) next = 10;
    }
    return ch;
}

static std::vector<int> ordered_instruments(const std::vector<Note>& notes) {
    std::set<int> s;
    for (auto& n : notes) s.insert(n.instr);
    std::vector<int> v(s.begin(), s.end());
    std::stable_sort(v.begin(), v.end(),
                     [](int a, int b) { return gm::group_of(a) < gm::group_of(b); });
    return v;
}

bool write_midi(const std::string& path, const std::vector<Note>& notes, const Grid& g,
                const std::string& title, int force_program) {
    const int TPB = 480;
    auto tick = [&](int units) {
        return (uint32_t)std::llround((units / 100.0 + g.shift) * g.bpm / 60.0 * TPB);
    };
    auto instrs = ordered_instruments(notes);
    auto ch = channel_map(instrs);

    std::vector<uint8_t> file = {'M', 'T', 'h', 'd'};
    put_be(file, 6, 4);
    put_be(file, 1, 2);
    put_be(file, instrs.size() + 1, 2);
    put_be(file, TPB, 2);

    // traccia 0: titolo, tempo, 4/4
    std::vector<uint8_t> t0;
    put_meta_text(t0, 0x03, title);
    uint32_t us = (uint32_t)std::llround(60e6 / g.bpm);
    put_vlq(t0, 0);
    t0.insert(t0.end(), {0xFF, 0x51, 0x03});
    put_be(t0, us, 3);
    put_vlq(t0, 0);
    t0.insert(t0.end(), {0xFF, 0x58, 0x04, 4, 2, 24, 8});
    end_track(file, t0);

    for (int instr : instrs) {
        std::vector<Note> v;
        for (auto& n : notes)
            if (n.instr == instr) v.push_back(n);
        // stessa nota che riparte prima di finire: la precedente si chiude li'
        std::map<int, size_t> last;
        for (size_t i = 0; i < v.size(); i++) {
            auto it = last.find(v[i].pitch);
            if (it != last.end()) {
                Note& p = v[it->second];
                if (p.start + p.dur > v[i].start) p.dur = v[i].start - p.start;
            }
            last[v[i].pitch] = i;
        }
        struct Ev { uint32_t t; int on; int pitch; int vel; };
        std::vector<Ev> ev;
        for (auto& n : v) {
            uint32_t a = tick(n.start), b = tick(n.start + n.dur);
            if (b <= a) b = a + 1;
            ev.push_back({a, 1, n.pitch, n.vel});
            ev.push_back({b, 0, n.pitch, 0});
        }
        std::stable_sort(ev.begin(), ev.end(), [](const Ev& x, const Ev& y) {
            return x.t != y.t ? x.t < y.t : x.on < y.on;
        });

        int c = ch[instr];
        int program = force_program >= 0 ? force_program : (instr == amt::DRUMS ? 0 : instr);
        std::string tname = force_program >= 0 ? title : gm::name(instr);
        std::vector<uint8_t> tr;
        put_meta_text(tr, 0x03, tname);
        put_vlq(tr, 0);
        tr.push_back(0xC0 | c);
        tr.push_back(program & 0x7F);
        uint32_t now = 0;
        for (auto& e : ev) {
            put_vlq(tr, e.t - now);
            now = e.t;
            tr.push_back((e.on ? 0x90 : 0x80) | c);
            tr.push_back(e.pitch & 0x7F);
            tr.push_back(e.on ? (e.vel & 0x7F) : 64);
        }
        end_track(file, tr);
    }

    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(file.data(), 1, file.size(), f) == file.size();
    std::fclose(f);
    return ok;
}

// ---------------------------------------------------------------- audio

static const int SR = 44100;

static std::vector<float> render(tsf* sf, const std::vector<Note>& notes, double shift,
                                 size_t total_frames) {
    std::vector<float> buf(total_frames * 2, 0.f);
    tsf_reset(sf);
    auto instrs = ordered_instruments(notes);
    auto ch = channel_map(instrs);
    for (int i : instrs) {
        if (i == amt::DRUMS) tsf_channel_set_presetnumber(sf, 9, 0, 1);
        else tsf_channel_set_presetnumber(sf, ch[i], i, 0);
    }
    struct Ev { size_t f; int on; int ch; int pitch; float vel; };
    std::vector<Ev> ev;
    for (auto& n : notes) {
        size_t a = (size_t)std::llround((n.start / 100.0 + shift) * SR);
        size_t b = (size_t)std::llround(((n.start + n.dur) / 100.0 + shift) * SR);
        if (b <= a) b = a + 1;
        ev.push_back({a, 1, ch[n.instr], n.pitch, n.vel / 127.f});
        ev.push_back({b, 0, ch[n.instr], n.pitch, 0});
    }
    std::stable_sort(ev.begin(), ev.end(), [](const Ev& x, const Ev& y) {
        return x.f != y.f ? x.f < y.f : x.on < y.on;
    });
    size_t pos = 0;
    auto run_to = [&](size_t f) {
        f = std::min(f, total_frames);
        while (pos < f) {
            int n = (int)std::min<size_t>(f - pos, 4096);
            tsf_render_float(sf, buf.data() + pos * 2, n, 0);
            pos += n;
        }
    };
    for (auto& e : ev) {
        run_to(e.f);
        if (e.on) tsf_channel_note_on(sf, e.ch, e.pitch, e.vel);
        else tsf_channel_note_off(sf, e.ch, e.pitch);
    }
    run_to(total_frames);
    return buf;
}

static bool write_wav24(const std::string& path, const std::vector<float>& s, float gain) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    uint32_t data = (uint32_t)(s.size() * 3);
    auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); w32(36 + data);
    std::fwrite("WAVEfmt ", 1, 8, f); w32(16);
    w16(1); w16(2); w32(SR); w32(SR * 2 * 3); w16(6); w16(24);
    std::fwrite("data", 1, 4, f); w32(data);
    std::vector<uint8_t> out(s.size() * 3);
    for (size_t i = 0; i < s.size(); i++) {
        float x = std::clamp(s[i] * gain, -1.f, 1.f);
        int32_t v = (int32_t)std::lrint(x * 8388607.0f);
        out[i * 3] = v & 0xFF;
        out[i * 3 + 1] = (v >> 8) & 0xFF;
        out[i * 3 + 2] = (v >> 16) & 0xFF;
    }
    bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

bool render_wavs(const std::string& sf2, const std::vector<Note>& all,
                 const std::vector<Stem>& stems, const std::string& mix_path, double shift,
                 std::string* err) {
    tsf* sf = tsf_load_filename(sf2.c_str());
    if (!sf) { if (err) *err = "SoundFont non leggibile: " + sf2; return false; }
    tsf_set_output(sf, TSF_STEREO_INTERLEAVED, SR, 0);
    tsf_set_max_voices(sf, 256);

    int end = 0;
    for (auto& n : all) end = std::max(end, n.start + n.dur);
    size_t frames = (size_t)((end / 100.0 + shift + 2.5) * SR);

    auto mix = render(sf, all, shift, frames);
    float peak = 0;
    for (float x : mix) peak = std::max(peak, std::fabs(x));
    // stesso guadagno per mix e stem, con margine di circa -1 dBFS
    float gain = peak > 0 ? std::min(4.0f, 0.89f / peak) : 1.f;
    bool ok = write_wav24(mix_path, mix, gain);
    for (auto& s : stems) ok = write_wav24(s.path, render(sf, s.notes, shift, frames), gain) && ok;
    tsf_close(sf);
    if (!ok && err) *err = "scrittura WAV non riuscita";
    return ok;
}

}  // namespace exportmt
