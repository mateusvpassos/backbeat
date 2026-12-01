#include "looper/LooperMath.h"

#include <algorithm>
#include <cmath>

namespace bb::looper
{

namespace
{
    Pos mod (Pos a, Pos n) noexcept { return n > 0 ? ((a % n) + n) % n : 0; }
}

Pos nextBoundary (Pos after, Pos anchor, Pos length) noexcept
{
    if (after <= anchor || length <= 0)
        return anchor;
    const Pos d = after - anchor;
    return anchor + ((d + length - 1) / length) * length;
}

Pos phase (Pos t, Pos anchor, Pos length) noexcept
{
    return mod (t - anchor, length);
}

Pos closeFirstLength (Pos recorded, bool sync, double bpm, int beatsPerBar, double sampleRate)
{
    if (sampleRate <= 0.0)
        return std::max<Pos> (1, recorded);   // sem taxa não há como medir segundos nem compassos
    if (sync && bpm > 0.0)   // BPM inválido: tamanho livre
    {
        const Pos bar = std::max<Pos> (1, std::llround (60.0 / bpm * std::max (1, beatsPerBar) * sampleRate));
        const Pos bars = std::max<Pos> (1, std::llround (double (recorded) / double (bar)));
        return bars * bar;
    }
    return std::max<Pos> (recorded, std::llround (0.25 * sampleRate));
}

Pos snapTrimLength (Pos len, bool sync, double bpm, double sampleRate)
{
    if (sampleRate <= 0.0)
        return std::max<Pos> (1, len);
    if (sync && bpm > 0.0)
    {
        const Pos beat = std::max<Pos> (1, std::llround (60.0 / bpm * sampleRate));
        return std::max<Pos> (1, std::llround (double (len) / double (beat))) * beat;
    }
    return std::max<Pos> (len, std::llround (0.1 * sampleRate));
}

void wrapLayer (juce::AudioBuffer<float>& layer, const juce::AudioBuffer<float>& take, Pos startOffset, bool fade)
{
    const int total = layer.getNumSamples(), n = take.getNumSamples();
    if (total <= 0 || n <= 0 || take.getNumChannels() == 0)
        return;
    const int start = int (mod (startOffset, total));
    const int f = fade ? std::min (256, n >> 2) : 0;

    for (int c = 0; c < layer.getNumChannels(); ++c)
    {
        const float* src = take.getReadPointer (std::min (c, take.getNumChannels() - 1));
        float* dst = layer.getWritePointer (c);
        int d = start;
        for (int i = 0; i < n; ++i)
        {
            float v = src[i];
            if (i < f)            v *= float (i) / float (f);
            else if (i >= n - f)  v *= float (n - 1 - i) / float (f);
            dst[d] += v;
            if (++d == total) d = 0;
        }
    }
}

juce::AudioBuffer<float> rotateCrop (const juce::AudioBuffer<float>& src, Pos start, Pos length)
{
    const int n = int (std::max<Pos> (0, length)), total = src.getNumSamples();
    juce::AudioBuffer<float> out (std::max (1, src.getNumChannels()), n);
    out.clear();
    if (total <= 0 || n == 0)
        return out;
    const int s = int (mod (start, total));
    for (int c = 0; c < src.getNumChannels(); ++c)
    {
        const float* in = src.getReadPointer (c);
        float* o = out.getWritePointer (c);
        int j = s;
        for (int i = 0; i < n; ++i)
        {
            o[i] = in[j];
            if (++j == total) j = 0;
        }
    }
    return out;
}

void remix (juce::AudioBuffer<float>& out, const std::vector<const juce::AudioBuffer<float>*>& layers)
{
    out.clear();
    for (const auto* l : layers)
    {
        if (l == nullptr || l->getNumChannels() == 0)
            continue;
        const int n = std::min (out.getNumSamples(), l->getNumSamples());
        for (int c = 0; c < out.getNumChannels(); ++c)
            out.addFrom (c, 0, *l, std::min (c, l->getNumChannels() - 1), 0, n);
    }
}

int firstAbove (const float* const* ch, int numCh, int n, float thresholdLinear) noexcept
{
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < numCh; ++c)
            if (std::abs (ch[c][i]) >= thresholdLinear)
                return i;
    return -1;
}

float dbToLinear (float db) noexcept
{
    return std::pow (10.0f, db / 20.0f);
}

} // namespace bb::looper
