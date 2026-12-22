#include "timeline/WaveformPeaks.h"

#include <juce_events/juce_events.h>

#include <algorithm>

namespace bb::tl
{

float peakInRange (const Peaks& p, SamplePos offset, SamplePos length)
{
    float peak = 0.0f;
    const auto count = (SamplePos) juce::jmin (p.min.size(), p.max.size());
    const auto last = juce::jmin (count, (offset + length + samplesPerPeak - 1) / samplesPerPeak);
    for (auto i = juce::jmax<SamplePos> (0, offset / samplesPerPeak); i < last; ++i)
        peak = juce::jmax (peak, p.max[(size_t) i], -p.min[(size_t) i]);
    return peak;
}

Peaks computePeaks (juce::AudioFormatReader& reader)
{
    Peaks p;
    p.totalSamples = reader.lengthInSamples;
    const auto blocks = (std::size_t) ((p.totalSamples + samplesPerPeak - 1) / samplesPerPeak);
    p.min.assign (blocks, 0.0f);
    p.max.assign (blocks, 0.0f);

    constexpr int chunk = 65536; // multiplo de samplesPerPeak
    const int channels = juce::jmax (1, (int) reader.numChannels);
    juce::AudioBuffer<float> buf (channels, chunk);

    for (SamplePos pos = 0; pos < p.totalSamples; pos += chunk)
    {
        const int n = (int) std::min<SamplePos> (chunk, p.totalSamples - pos);
        buf.clear();
        reader.read (&buf, 0, n, pos, true, channels > 1);

        for (int start = 0; start < n; start += samplesPerPeak)
        {
            const int len = std::min (samplesPerPeak, n - start);
            float lo = 0.0f, hi = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto r = juce::FloatVectorOperations::findMinAndMax (buf.getReadPointer (ch) + start, len);
                lo = std::min (lo, r.getStart());
                hi = std::max (hi, r.getEnd());
            }
            const auto idx = (std::size_t) ((pos + start) / samplesPerPeak);
            p.min[idx] = lo;
            p.max[idx] = hi;
        }
    }
    return p;
}

PeakCache::PeakCache (std::function<void()> cb) : onReady (std::move (cb))
{
    formats.registerBasicFormats();
}

PeakCache::~PeakCache()
{
    alive->store (false);
    pool.removeAllJobs (true, 10000);
}

const Peaks* PeakCache::get (const juce::File& file)
{
    const auto key = file.getFullPathName();
    if (const auto it = entries.find (key); it != entries.end())
        return it->second.peaks.get();

    entries[key];
    auto flag = alive;
    pool.addJob ([this, file, key, flag]
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        auto result = std::make_unique<Peaks>();
        if (reader != nullptr)
            *result = computePeaks (*reader);

        // Entrega na thread de mensagens; se a cache morreu antes, descarta.
        juce::MessageManager::callAsync ([this, key, flag, r = std::shared_ptr<Peaks> (std::move (result))]
        {
            if (! flag->load())
                return;
            auto& e = entries[key];
            e.peaks = std::make_unique<Peaks> (std::move (*r));
            e.pending = false;
            if (onReady)
                onReady();
        });
    });
    return nullptr;
}

} // namespace bb::tl
