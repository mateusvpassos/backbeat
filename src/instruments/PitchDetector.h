#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace bb::inst
{

// Altura de uma nota só (YIN): 0 = silêncio ou nada afinável. Do dó grave do baixo de 5 cordas (~30 Hz) a ~1,3 kHz.
// Fora da thread de áudio. `samples` precisa ter pitchWindow (sampleRate) amostras.
inline int pitchWindow (double sampleRate) { return (int) (sampleRate / 30.0) * 2 + 2; }

inline double detectPitch (const std::vector<float>& samples, double sampleRate)
{
    const int maxLag = (int) (sampleRate / 30.0), minLag = (int) (sampleRate / 1400.0), window = maxLag;
    if ((int) samples.size() < window + maxLag + 1)
        return 0.0;
    double energy = 0.0;
    for (int i = 0; i < window; ++i)
        energy += (double) samples[(size_t) i] * samples[(size_t) i];
    if (std::sqrt (energy / window) < 0.001)   // -60 dBFS
        return 0.0;

    // Diferença média acumulada normalizada; a primeira queda abaixo do limiar é o período.
    std::vector<double> d ((size_t) maxLag + 1, 1.0);
    double sum = 0.0;
    for (int lag = 1; lag <= maxLag; ++lag)
    {
        double diff = 0.0;
        for (int i = 0; i < window; ++i)
        {
            const double x = (double) samples[(size_t) i] - samples[(size_t) (i + lag)];
            diff += x * x;
        }
        sum += diff;
        d[(size_t) lag] = sum > 0.0 ? diff * lag / sum : 1.0;
    }
    for (int lag = std::max (2, minLag); lag < maxLag; ++lag)
    {
        if (d[(size_t) lag] >= 0.15)
            continue;
        while (lag + 1 < maxLag && d[(size_t) lag + 1] < d[(size_t) lag])
            ++lag;
        const double a = d[(size_t) lag - 1], b = d[(size_t) lag], c = d[(size_t) lag + 1];
        const double curve = a - 2.0 * b + c;
        return sampleRate / (lag + (curve > 0.0 ? 0.5 * (a - c) / curve : 0.0));
    }
    return 0.0;
}

} // namespace bb::inst
