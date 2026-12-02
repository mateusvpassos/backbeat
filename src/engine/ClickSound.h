#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>

namespace bb
{

// Clique do metrônomo e da contagem (35 ms; ataque 0,6 ms, queda 8 ms). Aloca: só fora da thread de áudio.
inline constexpr double clickAccentHz = 2000.0, clickBeatHz = 1300.0;
inline constexpr float clickAccentLevel = 0.9f, clickBeatLevel = 0.7f;

inline int clickLengthFor (double sampleRate)
{
    return juce::jmax (1, juce::roundToInt (0.035 * sampleRate));
}

inline void makeClick (juce::AudioBuffer<float>& b, double sampleRate, double freq, float level)
{
    const int length = clickLengthFor (sampleRate);
    b.setSize (1, length, false, true, false);
    auto* d = b.getWritePointer (0);
    for (int i = 0; i < length; ++i)
    {
        const double t = i / sampleRate;
        const double env = (1.0 - std::exp (-t / 0.0006)) * std::exp (-t / 0.008);
        d[i] = level * (float) (env * std::sin (juce::MathConstants<double>::twoPi * freq * t));
    }
}

} // namespace bb
