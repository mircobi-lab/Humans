#include "amt.hpp"

#include <algorithm>
#include <map>

namespace amt {

std::vector<Note> decode(const std::vector<int>& raw) {
    // 1. solo terne complete
    std::vector<int> tok(raw.begin(), raw.begin() + (raw.size() / 3) * 3);

    // 2. unpad: via le pause
    std::vector<int> t;
    for (size_t i = 0; i + 2 < tok.size(); i += 3) {
        if (tok[i + 2] == REST) continue;
        t.insert(t.end(), {tok[i], tok[i + 1], tok[i + 2]});
    }

    // 3. controlli riportati agli eventi
    for (int& x : t)
        if (x >= CONTROL_OFFSET && x != SEPARATOR) x -= CONTROL_OFFSET;

    // 4. separatori di sequenza: ogni blocco riparte dopo la fine del precedente
    std::vector<Note> notes;
    int offset = 0, track_max = 0;
    for (size_t i = 0; i + 2 < t.size(); i += 3) {
        int time = t[i], dur = t[i + 1], note = t[i + 2];
        if (note == SEPARATOR) {
            offset += track_max;
            track_max = 0;
            continue;
        }
        if (time == SEPARATOR || dur == SEPARATOR) continue;
        time -= TIME_OFFSET;
        dur -= DUR_OFFSET;
        note -= NOTE_OFFSET;
        // token fuori posto (non dovrebbero esserci con la generazione vincolata)
        if (time < 0 || time >= MAX_TIME || dur < 0 || dur >= MAX_DUR || note < 0 || note >= MAX_NOTE)
            continue;
        track_max = std::max(track_max, time + dur);
        notes.push_back({time + offset, dur, note % MAX_PITCH, note / MAX_PITCH, 72});
    }
    std::stable_sort(notes.begin(), notes.end(),
                     [](const Note& a, const Note& b) { return a.start < b.start; });
    return notes;
}

bool too_many_notes(const std::vector<int>& tokens, int max_notes) {
    std::map<int, int> count;
    for (size_t i = 0; i < tokens.size(); i += 3)
        if (++count[tokens[i]] > max_notes) return true;
    return false;
}

}  // namespace amt
