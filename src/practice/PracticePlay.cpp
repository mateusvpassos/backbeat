#include "practice/PracticePlay.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace bb::practice
{

namespace
{
    bool isBlackKey (int n)
    {
        const int pc = ((n % 12) + 12) % 12;
        return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    }

    constexpr double minNoteSec = 0.05;
}

BandSetup bandFor (const Song& song, const Chart& chart)
{
    BandSetup out;
    std::map<int, int> index;   // parte da música -> parte da banda
    for (const auto& a : chart.acc)
    {
        if (a.part < 0 || a.part >= (int) song.parts.size() || index.count (a.part) != 0 || index.size() >= 255)
            continue;
        index[a.part] = (int) out.presets.size();
        out.presets.push_back (song.parts[(size_t) a.part].preset);
        out.drums.push_back (song.parts[(size_t) a.part].drums);
    }

    // próxima vez que a mesma nota liga na mesma parte (para soltar antes)
    const size_t n = chart.acc.size();
    std::vector<double> nextOn (n, 1e300);
    std::map<std::pair<int, int>, double> seen;
    for (size_t k = n; k-- > 0;)
    {
        const auto& a = chart.acc[k];
        const auto key = std::make_pair (a.part, a.n);
        if (const auto it = seen.find (key); it != seen.end())
            nextOn[k] = it->second;
        seen[key] = a.t;
    }

    for (size_t k = 0; k < n; ++k)
    {
        const auto& a = chart.acc[k];
        const auto it = index.find (a.part);
        if (it == index.end() || a.n < 0 || a.n > 127)
            continue;
        const auto part = (std::uint8_t) it->second;
        const auto note = (std::uint8_t) a.n;
        const auto vel = (std::uint8_t) juce::jlimit (1, 127, a.v);
        const double len = out.drums[(size_t) it->second] ? minNoteSec : std::max (minNoteSec, a.d);
        out.events.push_back ({ a.t, part, note, vel, true });
        const double off = std::min (a.t + len, nextOn[k]);
        if (off > a.t)
            out.events.push_back ({ off, part, note, 0, false });
    }
    std::stable_sort (out.events.begin(), out.events.end(), [] (const BandEvent& x, const BandEvent& y)
    {
        if (x.sec != y.sec)
            return x.sec < y.sec;
        return ! x.on && y.on;   // no mesmo instante, solta antes de ligar
    });
    return out;
}

int keyToPadLane (int note, int rangeLow)
{
    if (isBlackKey (note))
        return -1;
    int i = 0;
    for (int k = rangeLow; k < note; ++k)
        if (! isBlackKey (k))
            ++i;
    return i % 8;
}

int playerLane (Mode mode, int note, int rangeLow, bool keysAsPads)
{
    if (mode == Mode::keys)
        return note;
    if (const int lane = laneForGmDrum (note); lane >= 0)
        return lane;
    return keysAsPads ? keyToPadLane (note, rangeLow) : -1;
}

int pcKeysBase (int lowNote, int octave)
{
    return lowNote + ((12 - (((lowNote % 12) + 12) % 12)) % 12) + octave * 12;
}

Calibration calibrate (const std::vector<double>& clickSec, const std::vector<double>& tapSec, int leadIn)
{
    std::vector<double> d;
    for (double t : tapSec)
    {
        int best = -1;
        for (int i = leadIn; i < (int) clickSec.size(); ++i)
            if (best < 0 || std::abs (t - clickSec[(size_t) i]) < std::abs (t - clickSec[(size_t) best]))
                best = i;
        if (best >= 0 && std::abs (t - clickSec[(size_t) best]) < 0.3)
            d.push_back ((t - clickSec[(size_t) best]) * 1000.0);
    }
    Calibration c;
    c.taps = (int) d.size();
    if (d.size() < 6)
        return c;
    std::sort (d.begin(), d.end());
    const size_t m = d.size();
    c.ok = true;
    c.medianMs = (int) std::lround (d[m / 2]);
    const double spread = d[(size_t) std::floor ((double) m * 0.75)] - d[(size_t) std::floor ((double) m * 0.25)];
    c.spreadMs = (int) std::lround (std::lround (spread) / 2.0);
    return c;
}

int offsetFromMeasured (int measuredMs, double outputLatencySec)
{
    return juce::jlimit (-150, 250, (int) std::lround (measuredMs - outputLatencySec * 1000.0));
}

std::optional<std::pair<int, int>> rangeFromNotes (int first, int second)
{
    const int lo = std::min (first, second), hi = std::max (first, second);
    if (hi - lo < 11)
        return std::nullopt;
    return std::make_pair (lo, hi);
}

} // namespace bb::practice
