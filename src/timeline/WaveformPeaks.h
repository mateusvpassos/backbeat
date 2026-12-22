#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include "timeline/Project.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace bb::tl
{

constexpr int samplesPerPeak = 256;

// Um par min/max por bloco de samplesPerPeak amostras, todos os canais juntos.
struct Peaks
{
    std::vector<float> min, max;
    SamplePos totalSamples = 0;
};

Peaks computePeaks (juce::AudioFormatReader&);
float peakInRange (const Peaks&, SamplePos offset, SamplePos length);   // pico absoluto do trecho (blocos inteiros)

// Thread de mensagens. O calculo roda numa ThreadPool de 1 thread.
class PeakCache
{
public:
    explicit PeakCache (std::function<void()> onReady);
    ~PeakCache();

    // nullptr enquanto calcula; dispara o calculo na primeira vez. Ponteiro estavel ate o fim da cache.
    const Peaks* get (const juce::File&);

private:
    struct Entry
    {
        std::unique_ptr<Peaks> peaks;
        bool pending = true;
    };

    std::function<void()> onReady;
    std::map<juce::String, Entry> entries; // so a thread de mensagens toca
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    juce::AudioFormatManager formats;
    juce::ThreadPool pool { 1 };
};

} // namespace bb::tl
