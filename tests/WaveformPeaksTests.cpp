// Testes da fase 2: picos da forma de onda.

#include <juce_audio_formats/juce_audio_formats.h>

#include "timeline/WaveformPeaks.h"

#include <cmath>

namespace bb
{

namespace
{
    using namespace tl;

    juce::File peaksFile (const juce::String& name)
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
    }

    void writeWav (const juce::File& file, int length, float amplitude)
    {
        juce::AudioBuffer<float> data (2, length);
        for (int i = 0; i < length; ++i)
        {
            const auto v = amplitude * std::sin (0.2f * (float) i);
            data.setSample (0, i, v);
            data.setSample (1, i, v);
        }
        juce::WavAudioFormat wav;
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                  .withSampleRate (48000.0)
                                                  .withNumChannels (2)
                                                  .withBitsPerSample (24));
        w->writeFromAudioSampleBuffer (data, 0, length);
    }

    Peaks peaksOf (const juce::File& file)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (new juce::FileInputStream (file), true));
        return r != nullptr ? computePeaks (*r) : Peaks{};
    }
}

class WaveformPeaksTests final : public juce::UnitTest
{
public:
    WaveformPeaksTests() : juce::UnitTest ("WaveformPeaks", "Backbeat") {}

    void runTest() override
    {
        beginTest (L"seno de 1000 amostras gera 4 blocos");
        {
            const auto f = peaksFile ("backbeat-peaks-seno.wav");
            writeWav (f, 1000, 0.5f);
            const auto p = peaksOf (f);
            expectEquals ((int) p.min.size(), 4);
            expectEquals ((int) p.max.size(), 4);
            expectEquals ((int) p.totalSamples, 1000);
            float top = 0.0f;
            for (auto v : p.max)
            {
                expect (v <= 0.5001f);
                top = std::max (top, v);
            }
            expect (top > 0.49f);
            f.deleteFile();
        }

        beginTest (L"silencio gera picos zero");
        {
            const auto f = peaksFile ("backbeat-peaks-silencio.wav");
            writeWav (f, 1000, 0.0f);
            const auto p = peaksOf (f);
            expectEquals ((int) p.min.size(), 4);
            for (auto v : p.min)
                expectEquals (v, 0.0f);
            for (auto v : p.max)
                expectEquals (v, 0.0f);
            f.deleteFile();
        }
    }
};

static WaveformPeaksTests waveformPeaksTests;

} // namespace bb
