// Testes da fase 2: exportar a mixagem da timeline.

#include "TestHelpers.h"
#include "timeline/TimelineExporter.h"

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

    juce::AudioBuffer<float> readAll (const juce::File& f)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (new juce::FileInputStream (f), true));
        juce::AudioBuffer<float> b;
        if (r == nullptr)
            return b;
        b.setSize ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
        return b;
    }

    Track makeTrack (const juce::String& id, const juce::String& file, SamplePos start, SamplePos len)
    {
        Track t;
        t.id = id;
        Clip c;
        c.id = id + "c";
        c.file = file;
        c.start = start;
        c.length = len;
        c.fileLength = len;
        t.clips.push_back (c);
        return t;
    }
}

class TimelineExporterTests final : public juce::UnitTest
{
public:
    TimelineExporterTests() : juce::UnitTest ("TimelineExporter", "Backbeat") {}

    void runTest() override
    {
        auto dir = freshDir ("bb_tlexport");
        auto audio = dir.getChildFile ("audio");
        audio.createDirectory();
        const auto out = dir.getChildFile ("mix.wav");
        testing::writeConstantWav (audio.getChildFile ("a.wav"), 1, 1000, 0.25f, 0.25f, 48000);
        testing::writeConstantWav (audio.getChildFile ("b.wav"), 2, 1000, 0.25f, 0.25f, 48000);
        testing::writeConstantWav (audio.getChildFile ("loud.wav"), 1, 1000, 0.8f, 0.8f, 48000);

        Project p;
        p.sampleRate = 48000;

        beginTest ("duas faixas somam; comprimento = projectEnd");
        {
            p.tracks = { makeTrack ("t1", "a.wav", 0, 1000), makeTrack ("t2", "b.wav", 500, 1000) };
            auto r = tl::exportProject (p, audio, out, 1.0f);
            expect (r.ok, r.error);
            auto b = readAll (out);
            expectEquals (b.getNumSamples(), 1500);
            expectWithinAbsoluteError (b.getSample (0, 250), 0.25f, 0.001f);
            expectWithinAbsoluteError (b.getSample (1, 750), 0.5f, 0.001f);
            expectWithinAbsoluteError (b.getSample (0, 1250), 0.25f, 0.001f);
            expect (r.appliedGain == 1.0f);
            expect (! out.getSiblingFile ("mix.tmp.wav").exists());
        }

        beginTest ("mudo fica fora; solo toca so a soloed; mudo vence solo");
        {
            p.tracks[0].mute = true;
            auto r = tl::exportProject (p, audio, out, 1.0f);
            expect (r.ok, r.error);
            auto b = readAll (out);
            expectEquals (b.getNumSamples(), 1500);
            expectWithinAbsoluteError (b.getSample (0, 250), 0.0f, 0.001f);
            expectWithinAbsoluteError (b.getSample (0, 750), 0.25f, 0.001f);

            p.tracks[0].mute = false;
            p.tracks[1].solo = true;
            r = tl::exportProject (p, audio, out, 1.0f);
            b = readAll (out);
            expectWithinAbsoluteError (b.getSample (0, 250), 0.0f, 0.001f);
            expectWithinAbsoluteError (b.getSample (0, 750), 0.25f, 0.001f);

            p.tracks[1].mute = true;
            r = tl::exportProject (p, audio, out, 1.0f);
            expect (! r.ok);
            p.tracks[1].mute = false;
            p.tracks[1].solo = false;
        }

        beginTest ("ganho da faixa em dB");
        {
            p.tracks[0].gainDb = -6.0206f;
            auto r = tl::exportProject (p, audio, out, 1.0f);
            expect (r.ok, r.error);
            auto b = readAll (out);
            expectWithinAbsoluteError (b.getSample (0, 250), 0.125f, 0.001f);
            p.tracks[0].gainDb = 0;
        }

        beginTest ("soma acima de 0 dBFS normaliza a -1 dBFS");
        {
            p.tracks = { makeTrack ("t1", "loud.wav", 0, 1000), makeTrack ("t2", "loud.wav", 0, 1000) };
            auto r = tl::exportProject (p, audio, out, 1.0f);
            expect (r.ok, r.error);
            expect (r.appliedGain < 1.0f);
            auto b = readAll (out);
            expectWithinAbsoluteError (b.getMagnitude (0, b.getNumSamples()), 0.8913f, 0.002f);
        }

        beginTest ("clipe missing fica fora; projeto vazio falha com erro");
        {
            p.tracks = { makeTrack ("t1", "a.wav", 0, 1000), makeTrack ("t2", "sumiu.wav", 0, 3000) };
            p.tracks[1].clips[0].missing = true;
            auto r = tl::exportProject (p, audio, out, 1.0f);
            expect (r.ok, r.error);
            expectEquals (readAll (out).getNumSamples(), 1000);

            p.tracks.clear();
            r = tl::exportProject (p, audio, out, 1.0f);
            expect (! r.ok);
            expect (r.error.isNotEmpty());
        }

        dir.deleteRecursively();
    }
};

static TimelineExporterTests timelineExporterTests;

} // namespace bb
