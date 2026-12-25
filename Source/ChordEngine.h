#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <vector>

struct Note { int pitch; double start, length; float velocity; bool bass; }; // tiempos en negras
struct Settings { int genre = 6, key = 9, mode = 0, bars = 4, color = 0, inversion = 0, seed = 1; };
struct Song { std::vector<Note> notes; juce::StringArray chords; double beats = 16.0; };

struct Genre {
    const char* name; int bpm, size; float swing;
    const char *chordRhythm, *bassRhythm;   // 16 pasos: x/r/f/o ataca, - sostiene, . silencio
    int minor[3][4], major[3][4];           // grados de la escala (0 = tónica)
};

static const Genre genres[] = {
  {"Merengue", 140, 3, 0.0f, "..x...x...x...x.", "r...f...r...f...",
   {{0,4,4,0},{0,3,4,0},{0,6,5,4}}, {{0,4,4,0},{0,3,4,0},{0,1,4,0}}},
  {"Rap", 90, 4, 0.18f, "x-----..x---....", "r--...r...r-....",
   {{0,5,3,4},{0,0,5,6},{0,3,0,5}}, {{0,5,1,4},{3,2,1,0},{0,2,3,4}}},
  {"Hip Hop", 86, 5, 0.22f, "x------...x----.", "r-----..r.r---..",
   {{0,3,6,2},{5,4,0,0},{3,4,0,5}}, {{1,4,0,5},{3,2,1,0},{0,5,1,4}}},
  {"Dance", 126, 3, 0.0f, "..x-..x-..x-..x-", "..r...r...r...o.",
   {{0,5,2,6},{5,6,0,0},{0,6,5,6}}, {{0,4,5,3},{5,3,0,4},{3,4,5,5}}},
  {"R&B", 72, 5, 0.12f, "x-------x---x---", "r-----..r---..f.",
   {{0,3,6,2},{5,6,4,0},{3,2,1,0}}, {{3,2,1,0},{0,5,1,4},{3,4,2,5}}},
  {"Afrobeat", 108, 4, 0.08f, "x..x..x...x.x...", "r.....r...f..r..",
   {{0,3,5,4},{0,5,2,6},{5,3,0,6}}, {{0,3,5,4},{3,4,5,4},{0,5,3,4}}},
  {"Reguetón", 94, 3, 0.0f, "x-....x-....x-..", "r..r..r.r..r..r.",
   {{0,5,2,6},{0,3,6,2},{5,6,0,0}}, {{0,4,5,3},{5,3,0,4},{3,4,2,5}}},
  {"Salsa", 180, 4, 0.0f, "x..x..x...x..x..", "......f-....r---",
   {{0,3,4,0},{0,6,5,4},{1,4,0,0}}, {{0,3,4,3},{1,4,0,0},{0,5,1,4}}}
};

inline Song makeSong(const Settings& s) {
    const auto& g = genres[s.genre];
    const int scales[2][7] = {{0,2,3,5,7,8,10},{0,2,4,5,7,9,11}};
    static const char* names[] = {"C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
    juce::Random rng(s.seed);
    const int first = rng.nextInt(3), second = (first + 1 + rng.nextInt(2)) % 3;
    auto step = [&](int d) { return scales[s.mode][d % 7] + 12 * (d / 7); };
    Song song; song.beats = s.bars * 4.0;
    double centre = 62.0;

    for (int bar = 0; bar < s.bars; ++bar) {
        const int prog = (bar / 4) % 2 == 0 ? first : second;
        const int degree = (s.mode == 0 ? g.minor : g.major)[prog][bar % 4];
        const int root = step(degree);
        std::vector<int> iv {0, step(degree + 2) - root, step(degree + 4) - root};
        // V mayor en tonalidad menor para salsa y merengue
        if (s.mode == 0 && degree == 4 && (s.genre == 0 || s.genre == 7)) iv[1] = 4;
        int size = s.color == 0 ? g.size : (s.color == 2 ? 4 : s.color == 3 ? 5 : 3);
        if (s.color == 4) iv[1] = 2;
        if (s.color == 5) iv[1] = 5;
        if (size >= 4) iv.push_back(step(degree + 6) - root);
        if (size >= 5 && step(degree + 8) - root == 14) iv.push_back(14);

        juce::String name = names[(s.key + root) % 12];
        const bool minor3 = iv[1] == 3, dim = minor3 && iv[2] == 6;
        const bool seventh = iv.size() > 3, ninth = iv.size() > 4;
        if (iv[1] == 2) name << "sus2"; else if (iv[1] == 5) name << "sus4";
        else if (minor3) name << (dim ? (seventh ? "m" : "dim") : "m");
        if (seventh) name << (iv[3] == 11 ? "maj" : "") << (ninth ? "9" : "7");
        if (dim && seventh) name << "b5";
        song.chords.add(name);

        // Conducción de voces: cada nota va a la octava más cercana al acorde anterior
        std::vector<int> voicing;
        for (int i : iv) {
            int p = (s.key + root + i) % 12;
            while (p < centre - 6.0) p += 12;
            voicing.push_back(p);
        }
        std::sort(voicing.begin(), voicing.end());
        double sum = 0; for (int p : voicing) sum += p;
        centre = juce::jlimit(58.0, 68.0, sum / (double) voicing.size());
        for (int i = 0; i < s.inversion; ++i) { voicing[0] += 12; std::sort(voicing.begin(), voicing.end()); }

        auto play = [&](const char* pattern, bool bass) {
            for (int i = 0; i < 16; ++i) {
                const char c = pattern[i];
                if (c == '.' || c == '-') continue;
                int end = i + 1; while (end < 16 && pattern[end] == '-') ++end;
                const double swing = (i % 2) ? g.swing * 0.25 : 0.0;
                const double start = bar * 4.0 + i * 0.25 + swing;
                const double len = (end - i) * 0.25 - swing - 0.02;
                const float vel = (i % 4 == 0 ? 0.82f : 0.70f) + rng.nextFloat() * 0.1f;
                if (bass) {
                    int p = 36 + (s.key + root) % 12;
                    if (c == 'f') p += iv[2];
                    if (c == 'o') p += 12;
                    song.notes.push_back({p, start, len, vel, true});
                } else
                    for (int p : voicing) song.notes.push_back({p, start, len, vel, false});
            }
        };
        play(g.chordRhythm, false);
        play(g.bassRhythm, true);
    }
    return song;
}
