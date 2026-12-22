#include "timeline/EffectRender.h"

#include <juce_audio_formats/juce_audio_formats.h>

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

EffectRenderResult renderEffects (const EffectRenderJob& job, EffectChain& chain, const std::function<bool (float)>& progress)
{
    constexpr int block = 512;
    EffectRenderResult result;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (job.source));
    if (reader == nullptr || job.length <= 0)
    {
        result.error = L"Não foi possível ler " + job.source.getFileName() + ".";
        return result;
    }

    RenderHead head;
    head.bpm = job.bpm;
    head.beats = job.beatsPerBar;
    head.rate = reader->sampleRate;
    SamplePos latency = 0;
    int channels = 2;
    for (auto& p : chain)
    {
        p->setPlayHead (&head);
        p->setNonRealtime (true);
        p->setRateAndBufferSizeDetails (reader->sampleRate, block);
        p->prepareToPlay (reader->sampleRate, block);
        latency += p->getLatencySamples();
        channels = juce::jmax (channels, p->getTotalNumInputChannels(), p->getTotalNumOutputChannels());
    }
    const auto finish = [&]
    {
        for (auto& p : chain)
        {
            p->releaseResources();
            p->setPlayHead (nullptr);
        }
    };

    job.dest.getParentDirectory().createDirectory();
    job.dest.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (job.dest);
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    if (static_cast<juce::FileOutputStream&> (*stream).openedOk())
        writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                  .withSampleRate (reader->sampleRate)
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
    const auto quietToStop = (SamplePos) (0.25 * reader->sampleRate);
    SamplePos written = 0, quiet = 0;
    for (SamplePos in = 0; written < wanted; in += block)
    {
        audio.setSize (channels, block, false, false, true);
        audio.clear();
        if (const int n = (int) juce::jlimit<SamplePos> (0, block, job.length - in); n > 0)
        {
            juce::AudioBuffer<float> stereo (audio.getArrayOfWritePointers(), 2, block);
            if (! reader->read (&stereo, 0, n, job.offset + in, true, true))
                return fail (L"Erro ao ler " + job.source.getFileName() + ".");
        }
        head.pos = job.timelineStart + in;
        for (auto& p : chain)
        {
            midi.clear();
            p->processBlock (audio, midi);
            if (p->getTotalNumOutputChannels() == 1)
                audio.copyFrom (1, 0, audio, 0, 0, block);
        }

        const int skip = (int) juce::jlimit<SamplePos> (0, block, latency - in);   // latência: o começo não é som
        const int n = (int) juce::jmin<SamplePos> (block - skip, wanted - written);
        if (n > 0)
        {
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
