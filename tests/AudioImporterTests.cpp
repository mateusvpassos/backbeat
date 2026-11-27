// Testes da fase 2: importar audio para o projeto.

#include "TestHelpers.h"
#include "timeline/AudioImporter.h"

#include <cmath>

namespace bb
{

namespace
{
    using namespace tl;

    juce::File freshDir (const juce::String& name)
    {
        auto d = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
        d.deleteRecursively();
        d.createDirectory();
        return d;
    }

    juce::AudioBuffer<float> readAll (const juce::File& f, double& rate)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (new juce::FileInputStream (f), true));
        juce::AudioBuffer<float> b;
        if (r == nullptr)
            return b;
        rate = r->sampleRate;
        b.setSize ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
        return b;
    }
}

class AudioImporterTests final : public juce::UnitTest
{
public:
    AudioImporterTests() : juce::UnitTest ("AudioImporter", "Backbeat") {}

    void runTest() override
    {
        const auto dir = freshDir ("backbeat-import");
        const auto src = dir.getChildFile ("fonte");
        src.createDirectory();
        const auto dest = dir.getChildFile ("dest");
        dest.createDirectory();

        beginTest (L"mono 44100 vira estereo 48000");
        {
            const auto f = src.getChildFile ("mono.wav");
            bb::testing::writeConstantWav (f, 1, 44100, 0.25f, 0.0f, 44100.0);
            const auto r = convertToProjectWav (f, dest, 48000);
            expect (r.ok, r.error);
            expect (std::abs ((int) r.length - 48000) <= 2);
            double rate = 0.0;
            const auto b = readAll (r.file, rate);
            expectEquals (rate, 48000.0);
            expectEquals (b.getNumChannels(), 2);
            expectEquals ((int) b.getNumSamples(), (int) r.length);
            bool iguais = true;
            for (int i = 0; i < b.getNumSamples(); ++i)
                iguais = iguais && b.getSample (0, i) == b.getSample (1, i);
            expect (iguais);
            expect (std::abs (b.getSample (0, 24000) - 0.25f) < 1e-3f);
        }

        beginTest (L"estereo 48000 nao reamostra");
        {
            const auto f = src.getChildFile ("st.wav");
            bb::testing::writeConstantWav (f, 2, 48000, 0.5f, -0.25f, 48000.0);
            const auto r = convertToProjectWav (f, dest, 48000);
            expect (r.ok, r.error);
            expectEquals ((int) r.length, 48000);
            double rate = 0.0;
            const auto b = readAll (r.file, rate);
            expectEquals (b.getNumSamples(), 48000);
            expect (std::abs (b.getSample (0, 100) - 0.5f) < 1e-4f);
            expect (std::abs (b.getSample (1, 47999) + 0.25f) < 1e-4f);
        }

        beginTest (L"arquivo invalido falha com mensagem");
        {
            const auto a = convertToProjectWav (src.getChildFile ("nao-existe.wav"), dest, 48000);
            expect (! a.ok);
            expect (a.error.isNotEmpty());
            const auto txt = src.getChildFile ("texto.wav");
            txt.replaceWithText ("isto nao e audio");
            const auto b = convertToProjectWav (txt, dest, 48000);
            expect (! b.ok);
            expect (b.error.isNotEmpty());
        }

        beginTest (L"nome repetido ganha sufixo (2)");
        {
            const auto f = src.getChildFile ("rep.wav");
            bb::testing::writeConstantWav (f, 2, 4800, 0.1f, 0.1f, 48000.0);
            const auto a = convertToProjectWav (f, dest, 48000);
            const auto b = convertToProjectWav (f, dest, 48000);
            expect (a.ok && b.ok);
            expectEquals (a.file.getFileName(), juce::String ("rep.wav"));
            expectEquals (b.file.getFileName(), juce::String ("rep (2).wav"));
        }

        beginTest (L"96000 para 48000 sem descontinuidade nos blocos");
        {
            const auto f = src.getChildFile ("sr96.wav");
            const int n = 100000;
            juce::AudioBuffer<float> data (2, n);
            for (int i = 0; i < n; ++i)
            {
                const auto v = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 1000.0f * (float) i / 96000.0f);
                data.setSample (0, i, v);
                data.setSample (1, i, v);
            }
            {
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (f);
                auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                          .withSampleRate (96000.0)
                                                          .withNumChannels (2)
                                                          .withBitsPerSample (24));
                w->writeFromAudioSampleBuffer (data, 0, n);
            }
            const auto r = convertToProjectWav (f, dest, 48000);
            expect (r.ok, r.error);
            expect (std::abs ((int) r.length - n / 2) <= 2);
            double rate = 0.0;
            const auto b = readAll (r.file, rate);
            expectEquals (b.getNumSamples(), (int) r.length);
            float maxDiff = 0.0f;
            for (int i = 1; i < b.getNumSamples(); ++i)
                maxDiff = std::max (maxDiff, std::abs (b.getSample (0, i) - b.getSample (0, i - 1)));
            // seno 1 kHz a 48 kHz, amplitude 0.5: passo maximo ~0.0654
            expect (maxDiff < 0.07f, "maxDiff " + juce::String (maxDiff));
            expect (maxDiff > 0.05f);
        }

        beginTest (L"cancelar nao deixa arquivo no destino");
        {
            const auto f = src.getChildFile ("canc.wav");
            bb::testing::writeConstantWav (f, 2, 480000, 0.1f, 0.1f, 48000.0);
            auto listing = [&]
            {
                juce::StringArray names;
                for (const auto& e : juce::RangedDirectoryIterator (dest, false))
                    names.add (e.getFile().getFileName());
                names.sort (false);
                return names;
            };
            const auto before = listing();
            const auto r = convertToProjectWav (f, dest, 48000, [] (float) { return false; });
            expect (! r.ok);
            expect (r.error.isNotEmpty());
            expect (listing() == before, "destino mudou: " + listing().joinIntoString (","));
        }

        dir.deleteRecursively();
    }
};

static AudioImporterTests audioImporterTests;

} // namespace bb
