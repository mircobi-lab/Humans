#include "als.hpp"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

namespace als {

// ------------------------------------------------------------------ gzip

bool gunzip_file(const std::string& path, std::string* out) {
    gzFile f = gzopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    char buf[1 << 16];
    int n;
    while ((n = gzread(f, buf, sizeof buf)) > 0) out->append(buf, n);
    bool ok = n == 0;
    gzclose(f);
    return ok;
}

bool gzip_file(const std::string& path, const std::string& data) {
    gzFile f = gzopen(path.c_str(), "wb6");
    if (!f) return false;
    size_t pos = 0;
    bool ok = true;
    while (pos < data.size() && ok) {
        unsigned n = (unsigned)std::min<size_t>(data.size() - pos, 1 << 20);
        ok = gzwrite(f, data.data() + pos, n) == (int)n;
        pos += n;
    }
    return gzclose(f) == Z_OK && ok;
}

// ------------------------------------------------------------------ nomi delle tracce

std::string canonical_track(const std::string& name) {
    // solo lettere e spazi, maiuscole, senza accenti e senza numeri davanti
    std::string s;
    for (unsigned char c : name) {
        if (std::isalpha(c)) s += (char)std::toupper(c);
        else if (c < 0x80) s += ' ';
        // i byte UTF-8 degli accenti si saltano: "CHITARRE" e "CHITARRÈ" restano uguali
    }
    std::istringstream is(s);
    std::string w, norm;
    while (is >> w) norm += (norm.empty() ? "" : " ") + w;

    static const std::map<std::string, std::string> alias = {
        {"BATTERIA", "BATTERIA"}, {"DRUMS", "BATTERIA"}, {"DRUM", "BATTERIA"}, {"BATT", "BATTERIA"},
        {"BASSO", "BASSO"}, {"BASS", "BASSO"},
        {"CHITARRE", "CHITARRE"}, {"CHITARRA", "CHITARRE"}, {"GUITAR", "CHITARRE"}, {"GUITARS", "CHITARRE"},
        {"TASTIERE", "TASTIERE"}, {"TASTIERA", "TASTIERE"}, {"KEYS", "TASTIERE"}, {"PIANO", "TASTIERE"},
        {"SYNTH", "SYNTH"}, {"SYNTHS", "SYNTH"},
        {"ARCHI", "ARCHI"}, {"STRINGS", "ARCHI"},
        {"FIATI", "FIATI"}, {"BRASS", "FIATI"}, {"HORNS", "FIATI"},
        {"VOCI", "VOCI"}, {"CORO", "VOCI"}, {"CHOIR", "VOCI"},
        {"ALTRO", "ALTRO"}, {"OTHER", "ALTRO"},
        {"MELODIA VOCE", "MELODIA VOCE"}, {"MELODIA", "MELODIA VOCE"}, {"VOCE", "MELODIA VOCE"},
        {"LEAD VOCAL", "MELODIA VOCE"}, {"VOCAL", "MELODIA VOCE"},
    };
    auto it = alias.find(norm);
    return it == alias.end() ? "" : it->second;
}

// ------------------------------------------------------------------ utilita' XML

// fine dell'elemento che apre in `open_pos`, contando gli elementi con lo stesso nome
static size_t element_end(const std::string& s, size_t open_pos, const std::string& tag) {
    size_t gt = s.find('>', open_pos);
    if (gt == std::string::npos) return std::string::npos;
    if (s[gt - 1] == '/') return gt + 1;  // <Tag ... />
    const std::string o = "<" + tag, c = "</" + tag + ">";
    int depth = 1;
    size_t p = gt + 1;
    while (depth > 0) {
        size_t no = s.find(o, p), nc = s.find(c, p);
        if (nc == std::string::npos) return std::string::npos;
        if (no != std::string::npos && no < nc) {
            char after = s[no + o.size()];
            size_t g = s.find('>', no);
            if ((after == ' ' || after == '>' || after == '/') && s[g - 1] != '/') depth++;
            p = no + o.size();
        } else {
            depth--;
            p = nc + c.size();
        }
    }
    return p;
}

static bool set_first_value(std::string& s, const std::string& tag, const std::string& value,
                            size_t from = 0) {
    std::string key = "<" + tag + " Value=\"";
    size_t p = s.find(key, from);
    if (p == std::string::npos) return false;
    p += key.size();
    size_t q = s.find('"', p);
    s.replace(p, q - p, value);
    return true;
}

static std::string attr(const std::string& tag_text, const std::string& name) {
    std::string key = " " + name + "=\"";
    size_t p = tag_text.find(key);
    if (p == std::string::npos) return "";
    p += key.size();
    return tag_text.substr(p, tag_text.find('"', p) - p);
}

static std::string set_attr(std::string tag_text, const std::string& name, const std::string& v) {
    std::string key = " " + name + "=\"";
    size_t p = tag_text.find(key);
    if (p == std::string::npos) return tag_text;
    p += key.size();
    tag_text.replace(p, tag_text.find('"', p) - p, v);
    return tag_text;
}

static std::string num(double x) {
    char b[48];
    std::snprintf(b, sizeof b, "%.10g", x);
    return b;
}

static std::string xml_escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default: o += c;
        }
    }
    return o;
}

// ------------------------------------------------------------------ clip

// Modello di clip di Live 11.0, usato solo se il template non contiene nessun clip MIDI.
static const char* BUILTIN_CLIP = R"(<MidiClip Id="0" Time="0">
<LomId Value="0" />
<LomIdView Value="0" />
<CurrentStart Value="0" />
<CurrentEnd Value="4" />
<Loop>
<LoopStart Value="0" />
<LoopEnd Value="4" />
<StartRelative Value="0" />
<LoopOn Value="false" />
<OutMarker Value="4" />
<HiddenLoopStart Value="0" />
<HiddenLoopEnd Value="4" />
</Loop>
<Name Value="" />
<Annotation Value="" />
<Color Value="10" />
<LaunchMode Value="0" />
<LaunchQuantisation Value="0" />
<TimeSignature>
<TimeSignatures>
<RemoteableTimeSignature Id="0">
<Numerator Value="4" />
<Denominator Value="4" />
<Time Value="0" />
</RemoteableTimeSignature>
</TimeSignatures>
</TimeSignature>
<Envelopes>
<Envelopes />
</Envelopes>
<ScrollerTimePreserver>
<LeftTime Value="0" />
<RightTime Value="16" />
</ScrollerTimePreserver>
<TimeSelection>
<AnchorTime Value="0" />
<OtherTime Value="0" />
</TimeSelection>
<Legato Value="false" />
<Ram Value="false" />
<GrooveSettings>
<GrooveId Value="-1" />
</GrooveSettings>
<Disabled Value="false" />
<VelocityAmount Value="0" />
<FollowAction>
<FollowTime Value="4" />
<IsLinked Value="true" />
<LoopIterations Value="1" />
<FollowActionA Value="4" />
<FollowActionB Value="0" />
<FollowChanceA Value="100" />
<FollowChanceB Value="0" />
<JumpIndexA Value="1" />
<JumpIndexB Value="1" />
<FollowActionEnabled Value="false" />
</FollowAction>
<Grid>
<FixedNumerator Value="1" />
<FixedDenominator Value="16" />
<GridIntervalPixel Value="20" />
<Ntoles Value="2" />
<SnapToGrid Value="true" />
<Fixed Value="false" />
</Grid>
<FreezeStart Value="0" />
<FreezeEnd Value="0" />
<IsWarped Value="true" />
<TakeId Value="1" />
<Notes>
<KeyTracks>
<KeyTrack Id="0">
<Notes>
<MidiNoteEvent Time="0" Duration="1" Velocity="100" VelocityDeviation="0" OffVelocity="64" Probability="1" IsEnabled="true" NoteId="1" />
</Notes>
<MidiKey Value="60" />
</KeyTrack>
</KeyTracks>
<PerNoteEventStore>
<EventLists />
</PerNoteEventStore>
<NoteIdGenerator>
<NextId Value="2" />
</NoteIdGenerator>
</Notes>
<BankSelectCoarse Value="-1" />
<BankSelectFine Value="-1" />
<ProgramChange Value="-1" />
<NoteEditorFoldInZoom Value="-1" />
<NoteEditorFoldInScroll Value="0" />
<NoteEditorFoldOutZoom Value="-1" />
<NoteEditorFoldOutScroll Value="0" />
<NoteEditorFoldScaleZoom Value="-1" />
<NoteEditorFoldScaleScroll Value="0" />
<ScaleInformation>
<RootNote Value="0" />
<Name Value="Major" />
</ScaleInformation>
<IsInKey Value="false" />
<NoteSpellingPreference Value="3" />
<PreferFlatRootNote Value="false" />
<ExpressionGrid>
<FixedNumerator Value="1" />
<FixedDenominator Value="16" />
<GridIntervalPixel Value="20" />
<Ntoles Value="2" />
<SnapToGrid Value="false" />
<Fixed Value="false" />
</ExpressionGrid>
</MidiClip>)";

struct BeatNote { double time, dur; int pitch, vel; };

static std::string make_clip(const std::string& skel, int id, const std::string& name, int color,
                             double length, const std::vector<BeatNote>& notes) {
    std::string c = skel;
    // intestazione
    size_t head_end = c.find('>');
    std::string head = c.substr(0, head_end);
    head = set_attr(set_attr(head, "Id", std::to_string(id)), "Time", "0");
    c.replace(0, head_end, head);

    const std::string L = num(length);
    set_first_value(c, "CurrentStart", "0");
    set_first_value(c, "CurrentEnd", L);
    set_first_value(c, "LoopStart", "0");
    set_first_value(c, "LoopEnd", L);
    set_first_value(c, "StartRelative", "0");
    set_first_value(c, "LoopOn", "false");
    set_first_value(c, "OutMarker", L);
    set_first_value(c, "HiddenLoopStart", "0");
    set_first_value(c, "HiddenLoopEnd", L);
    size_t after_loop = c.find("</Loop>");
    set_first_value(c, "Name", xml_escape(name), after_loop == std::string::npos ? 0 : after_loop);
    set_first_value(c, "Color", std::to_string(color));
    set_first_value(c, "LeftTime", "0");
    set_first_value(c, "RightTime", L);

    // niente inviluppi di clip del template
    size_t env = c.find("<Envelopes>");
    if (env != std::string::npos) {
        size_t end = element_end(c, env, "Envelopes");
        if (end != std::string::npos) c.replace(env, end - env, "<Envelopes>\n<Envelopes />\n</Envelopes>");
    }

    // forma della nota presa dal modello, cosi' gli attributi sono quelli della versione di Live
    std::string note_tpl = "<MidiNoteEvent Time=\"0\" Duration=\"1\" Velocity=\"100\" OffVelocity=\"64\" NoteId=\"1\" />";
    size_t ne = c.find("<MidiNoteEvent ");
    if (ne != std::string::npos) note_tpl = c.substr(ne, c.find("/>", ne) + 2 - ne);

    std::map<int, std::vector<BeatNote>> by_key;
    for (auto& n : notes) by_key[n.pitch].push_back(n);
    std::string kts = "<KeyTracks>\n";
    int kid = 0, nid = 1;
    for (auto& [key, v] : by_key) {
        kts += "<KeyTrack Id=\"" + std::to_string(kid++) + "\">\n<Notes>\n";
        for (auto& n : v) {
            std::string e = note_tpl;
            e = set_attr(e, "Time", num(n.time));
            e = set_attr(e, "Duration", num(n.dur));
            e = set_attr(e, "Velocity", std::to_string(n.vel));
            e = set_attr(e, "NoteId", std::to_string(nid++));
            if (!attr(e, "VelocityDeviation").empty()) e = set_attr(e, "VelocityDeviation", "0");
            if (!attr(e, "Probability").empty()) e = set_attr(e, "Probability", "1");
            if (!attr(e, "IsEnabled").empty()) e = set_attr(e, "IsEnabled", "true");
            kts += e + "\n";
        }
        kts += "</Notes>\n<MidiKey Value=\"" + std::to_string(key) + "\" />\n</KeyTrack>\n";
    }
    kts += "</KeyTracks>";
    size_t k0 = c.find("<KeyTracks");
    if (k0 != std::string::npos) {
        size_t k1 = element_end(c, k0, "KeyTracks");
        c.replace(k0, k1 - k0, kts);
    }
    // MPE e simili riferiti alle note del modello: via
    size_t pe = c.find("<PerNoteEventStore>");
    if (pe != std::string::npos) {
        size_t pe1 = element_end(c, pe, "PerNoteEventStore");
        c.replace(pe, pe1 - pe, "<PerNoteEventStore>\n<EventLists />\n</PerNoteEventStore>");
    }
    size_t ng = c.find("<NoteIdGenerator>");
    if (ng != std::string::npos) set_first_value(c, "NextId", std::to_string(nid), ng);
    return c;
}

// ------------------------------------------------------------------ set

struct TrackSpan { size_t begin, end; std::string name, key; };

static std::vector<TrackSpan> midi_tracks(const std::string& x) {
    std::vector<TrackSpan> out;
    size_t p = 0;
    while ((p = x.find("<MidiTrack Id=\"", p)) != std::string::npos) {
        size_t e = element_end(x, p, "MidiTrack");
        if (e == std::string::npos) break;
        std::string block = x.substr(p, std::min<size_t>(e - p, 20000));
        std::string user, eff;
        size_t u = block.find("<UserName Value=\"");
        if (u != std::string::npos) user = attr(block.substr(u, block.find("/>", u) - u), "Value");
        size_t f = block.find("<EffectiveName Value=\"");
        if (f != std::string::npos) eff = attr(block.substr(f, block.find("/>", f) - f), "Value");
        std::string name = user.empty() ? eff : user;
        out.push_back({p, e, name, canonical_track(name)});
        p = e;
    }
    return out;
}

static int group_color(const std::string& key) {
    static const std::map<std::string, int> col = {
        {"BATTERIA", 14}, {"BASSO", 1}, {"CHITARRE", 4}, {"TASTIERE", 22}, {"SYNTH", 25},
        {"ARCHI", 9}, {"FIATI", 7}, {"VOCI", 18}, {"ALTRO", 13}, {"MELODIA VOCE", 20}};
    auto it = col.find(key);
    return it == col.end() ? 0 : it->second;
}

Result build(const std::string& template_path, const std::string& out_path, double bpm,
             double shift, const std::vector<Part>& parts, const std::string& clip_prefix) {
    Result r;
    std::string x;
    if (!gunzip_file(template_path, &x) || x.find("<Ableton ") == std::string::npos) {
        r.message = "template non leggibile come set di Ableton: " + template_path;
        return r;
    }
    std::string creator;
    {
        size_t a = x.find("<Ableton ");
        creator = attr(x.substr(a, x.find('>', a) - a), "Creator");
    }

    // modello di clip: il primo clip MIDI del template, altrimenti quello interno
    std::string skel = BUILTIN_CLIP;
    bool skel_from_template = false;
    size_t mc = x.find("<MidiClip ");
    if (mc != std::string::npos) {
        size_t me = element_end(x, mc, "MidiClip");
        if (me != std::string::npos) { skel = x.substr(mc, me - mc); skel_from_template = true; }
    }

    auto tracks = midi_tracks(x);
    std::map<std::string, const Part*> want;
    for (auto& p : parts)
        if (!p.notes.empty()) want[p.key] = &p;

    const double beats_per_unit = bpm / 60.0 / 100.0;  // unita' da 10 ms -> battiti
    const double shift_beats = shift * bpm / 60.0;
    std::set<std::string> placed;
    std::ostringstream rep;

    // dal fondo, cosi' le posizioni delle tracce precedenti restano valide
    for (auto it = tracks.rbegin(); it != tracks.rend(); ++it) {
        auto w = want.find(it->key);
        if (w == want.end() || placed.count(it->key)) continue;
        std::string block = x.substr(it->begin, it->end - it->begin);
        size_t ms = block.find("<MainSequencer>");
        size_t aa = ms == std::string::npos ? ms : block.find("<ArrangerAutomation>", ms);
        size_t ev = aa == std::string::npos ? aa : block.find("<Events", aa);
        if (ev == std::string::npos) continue;
        size_t ev_end = element_end(block, ev, "Events");

        std::vector<BeatNote> bn;
        double end = 0;
        for (auto& n : w->second->notes) {
            double t = n.start * beats_per_unit + shift_beats;
            double d = std::max(1.0 / 64, n.dur * beats_per_unit);
            bn.push_back({t, d, n.pitch, std::clamp(n.vel, 1, 127)});
            end = std::max(end, t + d);
        }
        double length = std::max(4.0, std::ceil(end / 4.0) * 4.0);  // battute intere
        std::string clip = make_clip(skel, 0, clip_prefix + " " + it->key, group_color(it->key), length, bn);
        block.replace(ev, ev_end - ev, "<Events>\n" + clip + "\n</Events>");
        x.replace(it->begin, it->end - it->begin, block);
        placed.insert(it->key);
    }

    // tempo: valore manuale e punto iniziale dell'automazione del tempo
    size_t mt = x.find("<MasterTrack>");
    if (mt == std::string::npos) mt = x.find("<MainTrack>");
    size_t tp = mt == std::string::npos ? mt : x.find("<Tempo>", mt);
    if (tp != std::string::npos) {
        size_t tpe = element_end(x, tp, "Tempo");
        std::string tb = x.substr(tp, tpe - tp);
        set_first_value(tb, "Manual", num(bpm));
        std::string at_id;
        size_t at = tb.find("<AutomationTarget Id=\"");
        if (at != std::string::npos) at_id = attr(tb.substr(at, tb.find('>', at) - at), "Id");
        x.replace(tp, tpe - tp, tb);
        if (!at_id.empty()) {
            std::string key = "<PointeeId Value=\"" + at_id + "\" />";
            size_t pk = x.find(key, mt);
            if (pk != std::string::npos) {
                size_t env = x.rfind("<AutomationEnvelope ", pk);
                size_t enve = element_end(x, env, "AutomationEnvelope");
                std::string eb = x.substr(env, enve - env);
                for (size_t f = eb.find("<FloatEvent "); f != std::string::npos; f = eb.find("<FloatEvent ", f + 1)) {
                    size_t fend = eb.find('>', f);
                    std::string tag = set_attr(eb.substr(f, fend - f), "Value", num(bpm));
                    eb.replace(f, fend - f, tag);
                }
                x.replace(env, enve - env, eb);
            }
        }
    }

    // NextPointeeId deve superare ogni Id del set
    long long mx = 0;
    {
        for (const char* key : {" Id=\"", "<PointeeId Value=\""}) {
            const size_t kl = std::char_traits<char>::length(key);
            for (size_t p = x.find(key); p != std::string::npos; p = x.find(key, p + kl)) {
                size_t q = p + kl;
                long long v = 0;
                bool digits = false;
                while (q < x.size() && std::isdigit((unsigned char)x[q])) { v = v * 10 + (x[q++] - '0'); digits = true; }
                if (digits && q < x.size() && x[q] == '"') mx = std::max(mx, v);
            }
        }
        size_t np = x.find("<NextPointeeId Value=\"");
        if (np != std::string::npos) {
            size_t q = np + 22;
            long long cur = std::stoll(x.substr(q, x.find('"', q) - q));
            if (cur <= mx) set_first_value(x, "NextPointeeId", std::to_string(mx + 1), np);
        }
    }

    if (!gzip_file(out_path, x)) { r.message = "scrittura non riuscita: " + out_path; return r; }

    rep << "Progetto Ableton: " << out_path.substr(out_path.find_last_of('/') + 1) << " (template di "
        << (creator.empty() ? "Live" : creator) << ", modello di clip "
        << (skel_from_template ? "preso dal template" : "interno Live 11.0") << ")\n";
    for (auto& [key, p] : want)
        rep << "  " << key << ": "
            << (placed.count(key) ? "clip nella traccia del template" : "MANCA la traccia nel template (il MIDI e' nella cartella della variante)")
            << " (" << p->notes.size() << " note)\n";
    r.ok = true;
    r.message = rep.str();
    return r;
}

}  // namespace als
