#include "practice/Chart.h"

#include "practice/TempoMap.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace bb::practice
{

const std::array<int, 8> padLaneNotes { 36, 38, 42, 46, 39, 45, 56, 49 };

namespace
{
    // pistas: 0 bumbo, 1 caixa, 2 chimbal, 3 aberto, 4 palmas, 5 tom, 6 cowbell, 7 prato
    enum Lane { kick, snare, hat, openhat, clap, tom, cowbell, crash, laneCount };

    struct Diff
    {
        int maxChord;
        double gap;
        std::vector<int> pads;
        bool accents;
        bool easy;
        std::map<int, int> collapse;   // pistas que somem viram outra parecida
    };

    const Diff& diffOf (Difficulty d)
    {
        static const std::vector<int> all { kick, snare, hat, openhat, clap, tom, cowbell, crash };
        static const Diff easy { 1, 1.0, { kick, snare, hat, crash }, false, true, { { openhat, hat }, { clap, snare }, { tom, snare }, { cowbell, hat } } };
        static const Diff medium { 2, 0.5, { kick, snare, hat, openhat, tom, crash }, false, false, { { clap, snare }, { cowbell, hat } } };
        static const Diff hard { 6, 0.0, all, false, false, {} };
        static const Diff expert { 10, 0.0, all, true, false, {} };
        switch (d)
        {
            case Difficulty::easy: return easy;
            case Difficulty::medium: return medium;
            case Difficulty::hard: return hard;
            case Difficulty::expert: return expert;
        }
        return medium;
    }

    // nota nos dados (b em tempos) com o que o chart.js guarda além da nota final
    struct Raw
    {
        double b, t, end;
        int lane, n, v;
        bool hold = false, accent = false;
        int phrase = 0;
        bool gold = false;
    };

    bool isBlack (int n)
    {
        const int pc = ((n % 12) + 12) % 12;
        return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    }

    // deslocamento em oitavas que põe mais notas dentro do teclado
    int fitShift (const std::vector<Note>& notes, int lo, int hi)
    {
        static const int shifts[] = { 0, -12, 12, -24, 24, -36, 36, -48, 48 };
        int best = 0, bestIn = -1;
        for (int s : shifts)
        {
            int n = 0;
            for (const auto& x : notes)
                if (x.n + s >= lo && x.n + s <= hi)
                    ++n;
            if (n > bestIn)
            {
                best = s;
                bestIn = n;
            }
        }
        return best;
    }

    int fold (int n, int lo, int hi)
    {
        if (hi - lo < 11)
            return std::min (hi, std::max (lo, n));
        while (n < lo) n += 12;
        while (n > hi) n -= 12;
        return n;
    }

    struct Group { double b; std::vector<Note> notes; };

    // agrupa notas que começam juntas (acordes)
    std::vector<Group> groups (const std::vector<Note>& notes)
    {
        std::vector<Group> out;
        for (const auto& x : notes)
        {
            if (! out.empty() && std::abs (out.back().b - x.b) < 0.03)
                out.back().notes.push_back (x);
            else
                out.push_back ({ x.b, { x } });
        }
        return out;
    }

    struct Mapped { Note note; int src; };

    // vozes de fora primeiro (melodia em cima, baixo embaixo), depois as do meio
    std::vector<size_t> pickVoices (const std::vector<Mapped>& list, int maxVoices)
    {
        std::vector<size_t> s (list.size());
        for (size_t i = 0; i < s.size(); ++i) s[i] = i;
        std::stable_sort (s.begin(), s.end(), [&] (size_t a, size_t b) { return list[a].note.n > list[b].note.n; });
        if ((int) s.size() <= maxVoices)
            return s;
        std::vector<size_t> keep { s.front() };
        if (maxVoices > 1)
            keep.push_back (s.back());
        for (size_t i = 1; (int) keep.size() < maxVoices; ++i)
            keep.push_back (s[i]);
        return keep;
    }

    double songLength (const Song& song)
    {
        double end = song.lengthBeats;
        for (const auto& p : song.parts)
            for (const auto& x : p.notes)
                end = std::max (end, x.b + x.d);
        return end;
    }
}

std::vector<int> padLanesFor (Difficulty d)
{
    return diffOf (d).pads;
}

int laneForGmDrum (int note)
{
    switch (note)
    {
        case 35: case 36: return kick;
        case 37: case 39: return clap;
        case 38: case 40: return snare;
        case 41: case 43: case 45: case 47: case 48: case 50: return tom;
        case 42: case 44: return hat;
        case 46: case 51: case 53: case 59: return openhat;
        case 49: case 52: case 55: case 57: return crash;
        case 54: case 56: return cowbell;
        default: return -1;
    }
}

std::vector<int> playableParts (const Song& song, Mode mode)
{
    std::vector<int> out;
    for (size_t i = 0; i < song.parts.size(); ++i)
    {
        const auto& p = song.parts[i];
        if ((mode == Mode::pads ? p.drums : ! p.drums) && ! p.autoPart && ! p.notes.empty())
            out.push_back ((int) i);
    }
    return out;
}

int defaultPart (const Song& song, Mode mode)
{
    if (mode == Mode::keys && song.player >= 0 && song.player < (int) song.parts.size() && ! song.parts[(size_t) song.player].drums)
        return song.player;
    const auto list = playableParts (song, mode);
    if (list.empty())
        return -1;
    int best = list.front();
    for (int i : list)
        if (song.parts[(size_t) i].notes.size() > song.parts[(size_t) best].notes.size())
            best = i;
    return best;
}

Chart buildChart (const Song& song, Mode mode, Difficulty difficulty, int partIndex, std::pair<int, int> range)
{
    const Diff& D = diffOf (difficulty);
    const TempoMap map (song.tempo);
    const int meter = song.meter > 0 ? song.meter : 4;
    const int part = partIndex >= 0 ? partIndex : defaultPart (song, mode);
    const int lo = range.first, hi = range.second;
    const bool partValid = part >= 0 && part < (int) song.parts.size();

    // Difícil/Mestre nas músicas da biblioteca: a mão esquerda (ou o baixo) entra junto, se o teclado tiver espaço
    int extra = -1;
    if (mode == Mode::keys && song.builtin && D.maxChord > 2 && hi - lo >= 35)
        for (size_t i = 0; i < song.parts.size(); ++i)
        {
            const auto& p = song.parts[i];
            if ((int) i != part && ! p.drums && (p.name.containsIgnoreCase ("esquerda") || p.name.containsIgnoreCase ("baixo")))
            {
                extra = (int) i;
                break;
            }
        }

    std::vector<Note> src;
    if (partValid)
        src = song.parts[(size_t) part].notes;
    if (extra >= 0)
        src.insert (src.end(), song.parts[(size_t) extra].notes.begin(), song.parts[(size_t) extra].notes.end());
    std::stable_sort (src.begin(), src.end(), [] (const Note& a, const Note& b) { return a.b != b.b ? a.b < b.b : a.n > b.n; });

    std::vector<Raw> notes;
    std::vector<ChartNote> acc;

    auto toAcc = [&] (const Note& x, int partIdx)
    {
        const auto& p = song.parts[(size_t) partIdx];
        ChartNote a;
        a.t = map.toSeconds (x.b);
        a.v = x.v;
        a.part = partIdx;
        if (p.drums)
        {
            const int lane = laneForGmDrum (x.n);
            if (lane < 0)
                return;
            a.lane = lane;
            a.n = padLaneNotes[(size_t) lane];
            a.d = 0;
        }
        else
        {
            a.lane = a.n = x.n;
            a.d = map.toSeconds (x.b + std::max (x.d, 0.1)) - a.t;
        }
        acc.push_back (a);
    };
    // quando a parte do jogador está fora da música (índice inválido), nada vai para a banda por ela
    auto toAccPart = [&] (const Note& x) { if (partValid) toAcc (x, part); };

    if (mode == Mode::pads)
    {
        std::map<int, double> last;
        for (const auto& g : groups (src))
        {
            std::set<int> seen;
            for (const auto& x : g.notes)
            {
                int id = laneForGmDrum (x.n);
                if (id < 0)
                    continue;
                if (const auto c = D.collapse.find (id); c != D.collapse.end())
                    id = c->second;
                const bool allowed = std::find (D.pads.begin(), D.pads.end(), id) != D.pads.end();
                const auto l = last.find (id);
                const bool drop = ! allowed || seen.count (id) > 0 || (D.easy && x.v < 60)
                                  || (l != last.end() && g.b - l->second < D.gap - 1e-6);
                if (drop)
                {
                    if (seen.count (id) == 0)
                        toAccPart (x);
                    continue;
                }
                seen.insert (id);
                last[id] = g.b;
                const double t = map.toSeconds (x.b);
                notes.push_back ({ x.b, t, t, id, x.n, x.v });
            }
        }
    }
    else
    {
        const int shift = fitShift (src, lo, hi);
        double lastB = -1e9;
        for (const auto& g : groups (src))
        {
            if (g.b - lastB < D.gap - 1e-6)
            {
                for (const auto& x : g.notes)
                    toAccPart (x);
                continue;
            }
            std::vector<Mapped> mapped;
            for (const auto& x : g.notes)
            {
                const int n = fold (x.n + shift, lo, hi);
                if (std::none_of (mapped.begin(), mapped.end(), [n] (const Mapped& m) { return m.note.n == n; }))
                {
                    Note m = x;
                    m.n = n;
                    mapped.push_back ({ m, x.n });
                }
            }
            const auto keep = pickVoices (mapped, D.maxChord);
            for (size_t i = 0; i < mapped.size(); ++i)
                if (std::find (keep.begin(), keep.end(), i) == keep.end())
                {
                    Note orig = mapped[i].note;
                    orig.n = mapped[i].src;
                    toAccPart (orig);
                }
            lastB = g.b;
            for (size_t k : keep)
            {
                const auto& x = mapped[k].note;
                const double t = map.toSeconds (x.b);
                const double dur = x.d != 0.0 ? x.d : 0.25;
                const double end = map.toSeconds (x.b + dur);
                Raw r { x.b, t, end, x.n, x.n, x.v };
                r.hold = x.d >= 1.4 && end - t >= 0.6;
                r.accent = D.accents && x.v >= 105;
                notes.push_back (r);
            }
        }
    }
    for (size_t i = 0; i < song.parts.size(); ++i)
        if ((int) i != part && (int) i != extra)
            for (const auto& x : song.parts[i].notes)
                toAcc (x, (int) i);

    std::stable_sort (notes.begin(), notes.end(), [] (const Raw& a, const Raw& b) { return a.t < b.t; });
    std::stable_sort (acc.begin(), acc.end(), [] (const ChartNote& a, const ChartNote& b) { return a.t < b.t; });

    // frases de 4 compassos; uma a cada três é dourada: acertar tudo nela enche o medidor
    const double phraseLen = 4.0 * meter;
    std::map<int, int> phraseCount;
    for (auto& x : notes)
    {
        x.phrase = (int) std::floor (x.b / phraseLen + 1e-6);
        ++phraseCount[x.phrase];
    }
    std::set<int> gold;
    for (const auto& [i, count] : phraseCount)
        if (i % 3 == 1 && count >= 4)
            gold.insert (i);
    for (auto& x : notes)
        x.gold = gold.count (x.phrase) > 0;

    Chart ch;
    ch.goldPhrases.assign (gold.begin(), gold.end());

    const double lenB = std::min (std::ceil (songLength (song) / meter) * meter, maxSongBeats);   // nunca cresce sem limite
    for (int b = 0; b <= (int) lenB; ++b)
        ch.beatLines.push_back (map.toSeconds (b));

    double lastT = 0;
    if (! notes.empty())
        lastT = notes.back().end;
    if (! acc.empty())
        lastT = std::max (lastT, acc.back().d > 0 ? acc.back().t + acc.back().d : acc.back().t);
    ch.lengthSec = lastT + 1.5;

    if (mode == Mode::keys)
    {
        // mostra só o pedaço do teclado que a música usa (completando oitavas), dentro do alcance
        int mn = hi, mx = lo;
        for (const auto& x : notes)
        {
            mn = std::min (mn, x.n);
            mx = std::max (mx, x.n);
        }
        if (notes.empty())
        {
            mn = lo;
            mx = hi;
        }
        int a = std::max (lo, mn - (mn % 12)), z = std::min (hi, mx + (11 - (mx % 12)));
        while (z - a < 23)
        {
            if (a - 12 >= lo) a -= 12;
            else if (z + 12 <= hi) z += 12;
            else break;
        }
        ch.lowNote = std::max (lo, a);
        ch.highNote = std::min (hi, z);
        if (isBlack (ch.lowNote)) --ch.lowNote;
        if (isBlack (ch.highNote)) ++ch.highNote;
    }

    ch.notes.reserve (notes.size());
    for (const auto& r : notes)
    {
        ChartNote c;
        c.t = r.t;
        c.d = r.end - r.t;
        c.lane = r.lane;
        c.n = r.n;
        c.v = r.v;
        c.hold = r.hold;
        c.accent = r.accent;
        c.gold = r.gold;
        c.phrase = r.phrase;
        ch.notes.push_back (c);
    }
    ch.acc = std::move (acc);
    return ch;
}

int songLevel (const Song& song)
{
    Mode mode = Mode::keys;
    if (playableParts (song, Mode::keys).empty())
    {
        if (playableParts (song, Mode::pads).empty())
            return 1;
        mode = Mode::pads;
    }
    const auto ch = buildChart (song, mode, Difficulty::hard, -1, { 21, 108 });
    const double nps = (double) ch.notes.size() / std::max (1.0, ch.lengthSec - 1.5);
    return std::max (1, std::min (5, (int) std::ceil (nps / 1.3)));
}

} // namespace bb::practice
