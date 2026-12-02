#include "practice/TempoMap.h"

#include <algorithm>

namespace bb::practice
{

TempoMap::TempoMap (const std::vector<TempoSeg>& in)
{
    std::vector<TempoSeg> s = in.empty() ? std::vector<TempoSeg> { { 0.0, 120.0 } } : in;
    std::stable_sort (s.begin(), s.end(), [] (const TempoSeg& a, const TempoSeg& b) { return a.b < b.b; });
    if (s.front().b > 0.0)
        s.insert (s.begin(), TempoSeg { 0.0, s.front().bpm });

    std::vector<Seg> all;
    double t = 0.0;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (i > 0)
            t += (s[i].b - s[i - 1].b) * 60.0 / s[i - 1].bpm;
        all.push_back ({ s[i].b, s[i].bpm, t });
    }
    // segmentos no mesmo tempo: vale o último
    for (size_t i = 0; i < all.size(); ++i)
        if (i + 1 == all.size() || all[i + 1].b > all[i].b)
            segs.push_back (all[i]);
}

const TempoMap::Seg& TempoMap::atBeat (double beat) const
{
    const Seg* s = &segs.front();
    for (const auto& x : segs)
    {
        if (x.b <= beat) s = &x;
        else break;
    }
    return *s;
}

const TempoMap::Seg& TempoMap::atSeconds (double sec) const
{
    const Seg* s = &segs.front();
    for (const auto& x : segs)
    {
        if (x.t <= sec) s = &x;
        else break;
    }
    return *s;
}

double TempoMap::toSeconds (double beat) const
{
    const auto& s = atBeat (beat);
    return s.t + (beat - s.b) * 60.0 / s.bpm;
}

double TempoMap::toBeats (double sec) const
{
    const auto& s = atSeconds (sec);
    return s.b + (sec - s.t) * s.bpm / 60.0;
}

double TempoMap::bpmAt (double beat) const { return atBeat (beat).bpm; }

} // namespace bb::practice
