#pragma once

#include "practice/Song.h"

#include <vector>

namespace bb::practice
{

// Segmentos de tempo [{ b, bpm }] <-> segundos (tempoMap do chart.js).
class TempoMap
{
public:
    explicit TempoMap (const std::vector<TempoSeg>&);

    double toSeconds (double beat) const;
    double toBeats (double sec) const;
    double bpmAt (double beat) const;

private:
    struct Seg { double b, bpm, t; };
    const Seg& atBeat (double beat) const;
    const Seg& atSeconds (double sec) const;

    std::vector<Seg> segs;
};

} // namespace bb::practice
