#include "timeline/EffectRender.h"

#include "timeline/ClipEnvelope.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>

namespace bb::tl
{

namespace
{
    class RenderHead final : public juce::AudioPlayHead
    {
    public:
        double bpm = 120.0, rate = 48000.0;
        int beats = 4;
        SamplePos pos = 0;

        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo p;
            p.setBpm (bpm);
            p.setTimeSignature (TimeSignature { beats, 4 });
            p.setTimeInSamples (pos);
            p.setTimeInSeconds ((double) pos / rate);
            p.setPpqPosition ((double) pos / rate * bpm / 60.0);
            p.setIsPlaying (true);
            return p;
        }
    };
}

EffectRenderJob notesRenderJob (const Project& p, int trackIndex, const juce::String& onlyClip)
{
    EffectRenderJob j;
    auto track = p.tracks[(size_t) trackIndex];
    SamplePos from = midiClipMaxLength, to = 0, next = midiClipMaxLength;
    for (const auto& c : track.clips)
        if (c.isMidi() && (onlyClip.isEmpty() || c.id == onlyClip))
        {
            from = std::min (from, c.start);
            to = std::max (to, c.start + c.length);
        }
    for (const auto& c : track.clips)
        if (onlyClip.isNotEmpty() && c.id != onlyClip && c.start >= to)
            next = std::min (next, c.start);
    if (onlyClip.isNotEmpty())
        track.clips.erase (std::remove_if (track.clips.begin(), track.clips.end(), [&] (const Clip& c) { return c.id != onlyClip; }), track.clips.end());
    j.notes = trackSequence (track, trackIndex);
    j.sampleRate = p.sampleRate;
    j.timelineStart = to > from ? from : 0;
    j.length = std::max<SamplePos> (0, to - from);
    j.maxTail = std::min<SamplePos> (6 * (SamplePos) p.sampleRate, next - to);
    j.bpm = p.bpm;
    j.beatsPerBar = p.beatsPerBar;
    if (const auto* inst = trackInstrument (p, track))
    {
        const float gain = juce::Decibels::decibelsToGain (inst->gainDb, -60.0f);
        j.gainL = gain * panLeft (inst->pan);
        j.gainR = gain * panRight (inst->pan);
    }
    return j;
}

void replaceNotesWithAudio (Track& t, const juce::String& file, SamplePos start, SamplePos length)
{
    t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [] (const Clip& c) { return c.isMidi(); }), t.clips.end());
    Clip c;
    c.id = newId();
    c.file = file;
    c.start = start;
    c.length = c.fileLength = length;
    t.clips.push_back (std::move (c));   // por cima dos de áudio: a exportação soma
}

EffectRenderResult renderEffects (const EffectRenderJob& job, EffectChain& chain, const std::function<bool (float)>& progress)
{
    std::vector<juce::AudioPluginInstance*> plugins;
    for (auto& p : chain)
        plugins.push_back (p.get());
    return renderEffects (job, plugins, progress);
}

EffectRenderResult renderEffects (const EffectRenderJob& job, const std::vector<juce::AudioPluginInstance*>& chain,
                                  const std::function<bool (float)>& progress)
{
    constexpr int block = 512;
    EffectRenderResult result;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const bool notesOnly = job.source == juce::File();
    std::unique_ptr<juce::AudioFormatReader> reader (notesOnly ? nullptr : formats.createReaderFor (job.source));
    if ((reader == nullptr && ! notesOnly) || job.length <= 0)
    {
        result.error = L"Não foi possível ler " + job.source.getFileName() + ".";
        return result;
    }

    const double rate = notesOnly ? job.sampleRate : reader->sampleRate;
    size_t nextNote = 0;
    RenderHead head;
    head.bpm = job.bpm;
    head.beats = job.beatsPerBar;
    head.rate = rate;
    SamplePos latency = 0;
    int channels = 2;
    for (auto* p : chain)
    {
        p->setPlayHead (&head);
        p->setNonRealtime (true);
        p->setRateAndBufferSizeDetails (rate, block);
        p->prepareToPlay (rate, block);
        latency += p->getLatencySamples();
        channels = juce::jmax (channels, p->getTotalNumInputChannels(), p->getTotalNumOutputChannels());
    }
    const auto finish = [&]
    {
        for (auto* p : chain)
        {
            p->releaseResources();
            p->setPlayHead (nullptr);
            p->setNonRealtime (false);
        }
    };

    job.dest.getParentDirectory().createDirectory();
    job.dest.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (job.dest);
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    if (static_cast<juce::FileOutputStream&> (*stream).openedOk())
        writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                  .withSampleRate (rate)
                                                  .withNumChannels (2)
                                                  .withBitsPerSample (32)
                                                  .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (writer == nullptr)
    {
        finish();
        result.error = L"Não foi possível criar " + job.dest.getFileName() + ".";
        return result;
    }

    const auto fail = [&] (const juce::String& error)
    {
        writer.reset();
        job.dest.deleteFile();
        finish();
        result.error = error;
        result.cancelled = error.isEmpty();
        return result;
    };

    juce::AudioBuffer<float> audio (channels, block);
    juce::MidiBuffer midi;
    const auto wanted = job.length + juce::jmax<SamplePos> (0, job.maxTail);
    const auto quietToStop = (SamplePos) (0.25 * rate);
    SamplePos written = 0, quiet = 0;
    for (SamplePos in = 0; written < wanted; in += block)
    {
        audio.setSize (channels, block, false, false, true);
        audio.clear();
        if (const int n = (int) juce::jlimit<SamplePos> (0, block, job.length - in); n > 0)
        {
            juce::AudioBuffer<float> stereo (audio.getArrayOfWritePointers(), 2, block);
            if (reader != nullptr && ! reader->read (&stereo, 0, n, job.offset + in, true, true))
                return fail (L"Erro ao ler " + job.source.getFileName() + ".");
        }
        head.pos = job.timelineStart + in;
        for (auto* p : chain)
        {
            midi.clear();
            if (p == chain.front())
            {
                if (in == 0)   // nota que ficou soando ao vivo não entra no arquivo
                    for (int ch = 1; ch <= 16; ++ch)
                        midi.addEvent (juce::MidiMessage::allNotesOff (ch), 0);
                for (; nextNote < job.notes.size() && job.notes[nextNote].pos < head.pos + block; ++nextNote)
                    midi.addEvent (job.notes[nextNote].data, job.notes[nextNote].size,
                                   (int) juce::jmax<SamplePos> (0, job.notes[nextNote].pos - head.pos));
            }
            p->processBlock (audio, midi);
            if (p->getTotalNumOutputChannels() == 1)
                audio.copyFrom (1, 0, audio, 0, 0, block);
        }

        const int skip = (int) juce::jlimit<SamplePos> (0, block, latency - in);   // latência: o começo não é som
        const int n = (int) juce::jmin<SamplePos> (block - skip, wanted - written);
        if (n > 0)
        {
            audio.applyGain (0, skip, n, job.gainL);
            audio.applyGain (1, skip, n, job.gainR);
            const float* data[] = { audio.getReadPointer (0, skip), audio.getReadPointer (1, skip) };
            if (! writer->writeFromFloatArrays (data, 2, n))
                return fail (L"Erro ao gravar (disco cheio?).");
            written += n;
            const float peak = juce::jmax (audio.getMagnitude (0, skip, n), audio.getMagnitude (1, skip, n));
            quiet = peak < 0.0005f ? quiet + n : 0;   // -66 dBFS
            if (written >= job.length && quiet >= quietToStop)
                break;   // a cauda acabou
        }
        if (progress && ! progress ((float) juce::jmin (1.0, (double) written / (double) job.length)))
            return fail ({});
    }

    writer.reset();
    finish();
    result.ok = true;
    result.length = written;
    return result;
}

} // namespace bb::tl
