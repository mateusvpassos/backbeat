#include "rec/TakeRecovery.h"

#include <algorithm>
#include <limits>
#include <map>

namespace bb::takerecovery
{

namespace
{
    const char* const markerName = "gravando.json";
    const char* const midiLogName = "gravando.notas";
}

bool writeMarker (const juce::File& takeDir, const Recorder::Metadata& meta, tl::SamplePos timelineStart, double sampleRate)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("inicio", (juce::int64) timelineStart);
    root->setProperty ("taxa", sampleRate);
    root->setProperty ("bpm", meta.bpm);
    root->setProperty ("compasso", meta.beatsPerBar);
    juce::Array<juce::var> tracks;
    for (const auto& spec : meta.tracks)
    {
        auto* t = new juce::DynamicObject();
        t->setProperty ("faixa", spec.trackId);
        t->setProperty ("arquivo", spec.fileStem);
        t->setProperty ("canal", spec.slot);
        t->setProperty ("midi", spec.source.kind == tl::SourceKind::instrument);
        tracks.add (juce::var (t));
    }
    root->setProperty ("faixas", tracks);
    return takeDir.getChildFile (markerName).replaceWithText (juce::JSON::toString (juce::var (root)), false, false, "\n");
}

juce::File midiLogFile (const juce::File& takeDir)
{
    return takeDir.getChildFile (midiLogName);
}

juce::String midiLogLine (const TimedMidi& e)
{
    juce::String line;
    line << (int) e.slot << ' ' << (juce::int64) e.samplePos << ' ' << (int) e.size;
    for (int i = 0; i < 3; ++i)
        line << ' ' << (int) e.data[i];
    return line + "\n";
}

void clear (const juce::File& takeDir)
{
    takeDir.getChildFile (markerName).deleteFile();
    takeDir.getChildFile (midiLogName).deleteFile();
}

juce::Array<juce::File> findInterrupted (const juce::File& audioDir)
{
    juce::Array<juce::File> found;
    for (const auto& dir : audioDir.findChildFiles (juce::File::findDirectories, false, "take-*"))
        if (dir.getChildFile (markerName).existsAsFile())
            found.add (dir);
    std::sort (found.begin(), found.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileName().compareNatural (b.getFileName()) < 0; });
    return found;
}

bool repairWav (const juce::File& file)
{
    juce::int64 dataSizeAt = -1, dataStart = 0;
    int blockAlign = 0;
    const auto fileSize = file.getSize();
    {
        juce::FileInputStream in (file);
        char id[5] {};
        if (! in.openedOk() || in.read (id, 4) != 4)
            return false;
        if (juce::String (id) == "RF64")
            return true;   // mais de 4 GB: vale o último cabeçalho que o DiskWriter escreveu
        if (juce::String (id) != "RIFF")
            return false;
        in.readInt();
        if (in.read (id, 4) != 4 || juce::String (id) != "WAVE")
            return false;
        while (in.getPosition() + 8 <= fileSize)
        {
            if (in.read (id, 4) != 4)
                return false;
            const auto sizeAt = in.getPosition();
            const auto size = (juce::int64) (juce::uint32) in.readInt();
            const auto start = in.getPosition();
            if (juce::String (id) == "fmt ")
            {
                in.setPosition (start + 12);
                blockAlign = (int) (juce::uint16) in.readShort();
            }
            else if (juce::String (id) == "data")
            {
                dataSizeAt = sizeAt;
                dataStart = start;
                break;
            }
            in.setPosition (start + size + (size & 1));
        }
    }
    if (dataSizeAt < 0 || blockAlign <= 0)
        return false;

    const auto dataBytes = (fileSize - dataStart) / blockAlign * blockAlign;
    if (dataBytes + dataStart > (juce::int64) std::numeric_limits<juce::uint32>::max())
        return true;

    juce::FileOutputStream out (file);   // abre no fim, sem truncar
    if (! out.openedOk() || ! out.setPosition (dataSizeAt) || ! out.writeInt ((int) (juce::uint32) dataBytes)
        || ! out.setPosition (4) || ! out.writeInt ((int) (juce::uint32) (dataStart + dataBytes + (dataBytes & 1) - 8)))
        return false;
    if ((dataBytes & 1) != 0 && dataStart + dataBytes == fileSize)
    {
        out.setPosition (fileSize);
        out.writeByte (0);
    }
    out.flush();
    return out.getStatus().wasOk();
}

bool rebuild (const juce::File& takeDir, Recorder::Take& take)
{
    const auto root = juce::JSON::parse (takeDir.getChildFile (markerName));
    const auto* tracks = root.getProperty ("faixas", {}).getArray();
    const double rate = root.getProperty ("taxa", 0.0);
    if (tracks == nullptr || rate <= 0.0)
        return false;

    take = {};
    take.folder = takeDir;
    take.timelineStart = (juce::int64) root.getProperty ("inicio", 0);

    std::map<int, std::vector<TakeEvent>> notes;   // por canal
    for (const auto& line : juce::StringArray::fromLines (midiLogFile (takeDir).loadFileAsString()))
    {
        const auto f = juce::StringArray::fromTokens (line, " ", {});
        if (f.size() != 6)
            continue;   // última linha cortada pela queda
        TakeEvent e;
        e.timeSec = (double) f[1].getLargeIntValue() / rate;
        e.size = (std::uint8_t) juce::jlimit (1, 3, f[2].getIntValue());
        for (int i = 0; i < 3; ++i)
            e.data[i] = (std::uint8_t) f[3 + i].getIntValue();
        if (e.data[0] >= 0x80 && e.data[0] < 0xF0)
            notes[f[0].getIntValue()].push_back (e);
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    for (const auto& t : *tracks)
    {
        const auto stem = t.getProperty ("arquivo", {}).toString();
        const auto wav = takeDir.getChildFile (stem + ".wav");
        if (stem.isEmpty() || ! wav.isAChildOf (takeDir) || ! repairWav (wav))
            continue;
        const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (wav));
        if (reader == nullptr || reader->lengthInSamples <= 0)
            continue;
        take.durationSec = juce::jmax (take.durationSec, (double) reader->lengthInSamples / reader->sampleRate);
        take.files.emplace_back (t.getProperty ("faixa", {}).toString(), wav);

        const auto midi = takeDir.getChildFile (stem + ".mid");
        if ((bool) t.getProperty ("midi", false) && ! midi.existsAsFile())
            takefiles::writeMidiFile (midi, notes[(int) t.getProperty ("canal", -1)], root.getProperty ("bpm", 120.0),
                                      stem, root.getProperty ("compasso", 4));
    }
    return ! take.files.empty();
}

} // namespace bb::takerecovery
