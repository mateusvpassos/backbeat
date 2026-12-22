#include "timeline/TimelineExporter.h"

#include "timeline/ClipEnvelope.h"

#include <algorithm>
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

static mixexport::Result exportFrom (const Project& project, const juce::File& audioDir, const juce::File& outFile,
                                     float masterGain, const std::function<bool (float)>& progress, SamplePos minimumLength)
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
        for (size_t k = 0; k < t.clips.size(); ++k)
        {
            const auto& c = t.clips[k];
            if (c.missing || c.isMidi() || c.length <= 0)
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
            const auto s = soundingClip (t.clips, k, project.sampleRate);
            items.push_back ({ slot.get(), s.start, s.offset, s.length, gain * panLeft (t.pan), gain * panRight (t.pan), s.envelope });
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

    end = juce::jmax (end, minimumLength);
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

mixexport::Result exportProject (const Project& project, const juce::File& audioDir, const juce::File& outFile,
                                 float masterGain, const std::function<bool (float)>& progress)
{
    return exportFrom (project, audioDir, outFile, masterGain, progress, 0);
}

mixexport::Result exportTracks (const Project& project, const juce::File& audioDir, const juce::File& folder,
                                const std::function<bool (float)>& progress)
{
    mixexport::Result total;
    const bool anySolo = std::any_of (project.tracks.begin(), project.tracks.end(), [] (const Track& t) { return t.solo; });
    std::vector<size_t> wanted;
    for (size_t i = 0; i < project.tracks.size(); ++i)
    {
        const auto& t = project.tracks[i];
        if (! t.mute && (! anySolo || t.solo) && mixexport::dbToGain (t.gainDb) > 0.0f
            && std::any_of (t.clips.begin(), t.clips.end(), [] (const Clip& c) { return ! c.missing && ! c.isMidi() && c.length > 0; }))
            wanted.push_back (i);
    }
    if (wanted.empty())
    {
        total.error = L"O projeto não tem nada para exportar.";
        return total;
    }

    if (const auto created = folder.createDirectory(); created.failed())
    {
        total.error = L"Não foi possível criar a pasta " + folder.getFullPathName();
        return total;
    }

    const auto length = projectEnd (project);
    float gain = 1.0f, lowest = 1.0f;
    for (int pass = 0; pass < 2; ++pass)   // 2ª volta só se alguma faixa passou de 0 dBFS
    {
        for (size_t n = 0; n < wanted.size(); ++n)
        {
            auto one = project;
            for (size_t i = 0; i < one.tracks.size(); ++i)
            {
                one.tracks[i].solo = false;
                one.tracks[i].mute = i != wanted[n];
            }
            const auto name = juce::String ((int) wanted[n] + 1).paddedLeft ('0', 2) + " "
                            + juce::File::createLegalFileName (project.tracks[wanted[n]].name).trim();
            const auto r = exportFrom (one, audioDir, folder.getChildFile (name.trim() + ".wav"), gain,
                                       [&] (float f) { return ! progress || progress (((float) n + f) / (float) wanted.size()); }, length);
            if (! r.ok)
                return r;
            lowest = juce::jmin (lowest, r.appliedGain);
            total.seconds = r.seconds;
        }
        if (pass == 1 || lowest >= 1.0f)
            break;
        gain = lowest * 0.999f;   // folga: nenhuma volta a passar do limite por arredondamento
    }
    total.ok = true;
    total.file = folder;
    total.tracksUsed = (int) wanted.size();
    total.appliedGain = gain;
    return total;
}

} // namespace bb::tl
