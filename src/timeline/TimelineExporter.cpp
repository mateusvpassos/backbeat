#include "timeline/TimelineExporter.h"

#include "timeline/ClipEnvelope.h"

#include <map>
#include <memory>
#include <vector>

namespace bb::tl
{

namespace
{
    struct Item
    {
        juce::AudioFormatReader* reader = nullptr;
        SamplePos start = 0, offset = 0, length = 0;
        float gainL = 1.0f, gainR = 1.0f;
        ClipEnvelope envelope;
    };
}

mixexport::Result exportProject (const Project& project, const juce::File& audioDir, const juce::File& outFile,
                                 float masterGain, const std::function<bool (float)>& progress)
{
    mixexport::Result result;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    bool anySolo = false;
    for (auto& t : project.tracks)
        anySolo = anySolo || t.solo;

    std::map<juce::String, std::unique_ptr<juce::AudioFormatReader>> readers;
    std::vector<Item> items;
    SamplePos end = 0;
    int tracksUsed = 0;

    for (auto& t : project.tracks)
    {
        const bool audible = ! t.mute && (! anySolo || t.solo);
        const float gain = mixexport::dbToGain (t.gainDb);
        if (! audible || gain <= 0.0f)
            continue;

        bool used = false;
        for (auto& c : t.clips)
        {
            if (c.missing || c.length <= 0)
                continue;
            auto& slot = readers[c.file];
            if (slot == nullptr)
            {
                const auto file = audioDir.getChildFile (c.file);
                slot.reset (file.existsAsFile() ? formats.createReaderFor (file) : nullptr);
                if (slot == nullptr)
                {
                    result.error = L"Não foi possível ler " + c.file + ".";
                    return result;
                }
                if (std::abs (slot->sampleRate - project.sampleRate) > 0.5)
                {
                    result.error = c.file + L" tem outra taxa de amostragem.";
                    return result;
                }
            }
            items.push_back ({ slot.get(), c.start, c.offset, c.length, gain * panLeft (t.pan), gain * panRight (t.pan), envelopeOf (c) });
            end = juce::jmax (end, c.start + c.length);
            used = true;
        }
        if (used)
            ++tracksUsed;
    }

    if (items.empty() || end <= 0)
    {
        result.error = L"O projeto não tem nada para exportar.";
        return result;
    }
    if (masterGain <= 0.0f)
    {
        result.error = L"O volume master está no mínimo.";
        return result;
    }

    result.tracksUsed = tracksUsed;
    result.seconds = (double) end / project.sampleRate;

    juce::AudioBuffer<float> temp (2, 16384);
    auto fill = [&] (juce::int64 pos, int len, juce::AudioBuffer<float>& mix)
    {
        mix.clear (0, len);
        for (auto& it : items)
        {
            const auto a = juce::jmax (pos, it.start);
            const auto b = juce::jmin (pos + len, it.start + it.length);
            if (a >= b)
                continue;
            const int n = (int) (b - a), dst = (int) (a - pos);
            const int ch = (int) it.reader->numChannels;
            temp.clear();
            it.reader->read (&temp, 0, n, it.offset + (a - it.start), true, ch > 1);
            it.envelope.apply (temp, n, a - it.start, it.length);
            mix.addFrom (0, dst, temp, 0, 0, n, it.gainL * masterGain);
            mix.addFrom (1, dst, temp, ch > 1 ? 1 : 0, 0, n, it.gainR * masterGain);
        }
    };

    return mixexport::normalizeAndWrite (project.sampleRate, end, outFile, fill, progress, result);
}

} // namespace bb::tl
