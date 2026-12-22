// Pan, volume e fades do clipe, e efeitos aplicados em áudio já gravado.
#include "TestHelpers.h"
#include "engine/AudioEngine.h"
#include "engine/TimelinePlayer.h"
#include "instruments/BuiltinEffects.h"
#include "timeline/ClipEnvelope.h"
#include "timeline/EffectRender.h"
#include "timeline/ProjectJson.h"
#include "timeline/TimelineExporter.h"
#include "timeline/WaveformPeaks.h"
#include "util/BuiltinIds.h"

namespace bb
{

using namespace tl;

class ClipSoundTests final : public juce::UnitTest
{
public:
    ClipSoundTests() : juce::UnitTest ("Som do clipe", "Backbeat") {}

    static Project oneClip (SamplePos length)
    {
        Project p;
        const auto track = addTrack (p, {}, "A");
        Clip c;
        c.id = "c";
        c.file = "a.wav";
        c.length = c.fileLength = length;
        placeClip (p, track, c);
        return p;
    }

    static juce::AudioBuffer<float> read (const juce::File& f)
    {
        juce::AudioFormatManager m;
        m.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (m.createReaderFor (f));
        juce::AudioBuffer<float> b;
        if (r != nullptr)
        {
            b.setSize (2, (int) r->lengthInSamples);
            r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
        }
        return b;
    }

    void runTest() override
    {
        const auto dir = juce::File::createTempFile ("bb_clipe");
        dir.createDirectory();
        const auto wavFile = dir.getChildFile ("a.wav");
        testing::writeConstantWav (wavFile, 2, 10000, 0.25f, 0.25f, 48000.0);

        beginTest ("JSON: pan, volume e fades vao e voltam; valor fora da faixa e limitado");
        {
            auto p = oneClip (10000);
            InstrumentInput in;
            in.kind = InputKind::midi;
            const auto id = addInstrument (p, in, "I");
            findInstrument (p, id)->pan = 0.5f;
            p.tracks[0].pan = -0.25f;
            auto& c = p.tracks[0].clips[0];
            c.gainDb = 6.0f;
            c.fadeIn = 100;
            c.fadeOut = 200;
            Project q;
            juce::String error;
            expect (fromVar (toVar (p), q, error));
            expectEquals (q.instruments[0].pan, 0.5f);
            expectEquals (q.tracks[0].pan, -0.25f);
            expectEquals (q.tracks[0].clips[0].gainDb, 6.0f);
            expect (q.tracks[0].clips[0].fadeIn == 100 && q.tracks[0].clips[0].fadeOut == 200);
            p.tracks[0].pan = 9.0f;
            p.tracks[0].clips[0].fadeIn = 1000000;
            expect (fromVar (toVar (p), q, error));
            expectEquals (q.tracks[0].pan, 1.0f);
            expect (q.tracks[0].clips[0].fadeIn == 10000);
        }

        beginTest ("Dividir e sobrepor: o fade fica so na ponta que sobrou");
        {
            auto p = oneClip (10000);
            p.tracks[0].clips[0].fadeIn = 100;
            p.tracks[0].clips[0].fadeOut = 200;
            expect (splitClip (p, "c", 5000));
            const auto& cs = p.tracks[0].clips;
            expect (cs[0].fadeIn == 100 && cs[0].fadeOut == 0 && cs[1].fadeIn == 0 && cs[1].fadeOut == 200);
        }

        beginTest ("Exportar: pan, volume do clipe e fades");
        {
            auto p = oneClip (10000);
            p.tracks[0].pan = 0.5f;
            auto& c = p.tracks[0].clips[0];
            c.gainDb = 20.0f * std::log10 (2.0f);
            c.fadeIn = c.fadeOut = 1000;
            const auto out = dir.getChildFile ("mix.wav");
            expect (exportProject (p, dir, out, 1.0f).ok);
            const auto b = read (out);
            expectWithinAbsoluteError (b.getSample (0, 5000), 0.25f, 1.0e-4f);   // 0,5 x metade
            expectWithinAbsoluteError (b.getSample (1, 5000), 0.5f, 1.0e-4f);
            expect (b.getSample (1, 0) < 0.002f && b.getSample (1, 9999) < 0.002f);
            expectWithinAbsoluteError (b.getSample (1, 500), 0.5f * std::sqrt (0.5f), 0.001f);
            expectWithinAbsoluteError (b.getSample (1, 9499), 0.5f * std::sqrt (0.5f), 0.001f);
        }

        beginTest ("Player toca igual ao exportado, com blocos quebrando o fade");
        {
            auto p = oneClip (10000);
            auto& c = p.tracks[0].clips[0];
            c.gainDb = -6.0f;
            c.fadeIn = 3000;
            c.fadeOut = 6000;
            const auto out = dir.getChildFile ("mix2.wav");
            expect (exportProject (p, dir, out, 1.0f).ok);
            const auto want = read (out);

            TimelinePlayer player;
            player.prepare (48000.0, 512);
            player.setPlan (makePlan (p, dir));
            expect (player.cue (0));
            juce::AudioBuffer<float> bus (2 * maxTracks, 10000);
            player.render (bus, 10000);
            float worst = 0.0f;
            for (int i = 0; i < 10000; ++i)
                worst = juce::jmax (worst, std::abs (bus.getSample (0, i) - want.getSample (0, i)));
            expect (worst < 1.0e-4f, "diferenca " + juce::String (worst));
        }

        beginTest ("Motor: pan da faixa abaixa so o lado oposto e o centro nao muda nada");
        {
            auto p = oneClip (10000);
            AudioEngine engine;
            testing::FakeDevice device (48000.0, 256);
            engine.audioDeviceAboutToStart (&device);
            TimelinePlayer player;
            player.prepare (48000.0, 256);
            player.setPlan (makePlan (p, dir));
            player.cue (0);
            engine.setTimelinePlayer (&player);
            for (const float pan : { 0.0f, -1.0f, 0.5f })
            {
                engine.setTrackPan (0, pan);
                expect (player.cue (0));
                expect (engine.requestPlayFrom (0));
                std::vector<float> l (256), r (256);
                float* outs[] { l.data(), r.data() };
                for (int i = 0; i < 4; ++i)
                    engine.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 256, {});
                expectWithinAbsoluteError (l[100], pan > 0 ? 0.125f : 0.25f, 1.0e-4f);
                expectWithinAbsoluteError (r[100], pan < 0 ? 0.0f : 0.25f, 1.0e-4f);
                engine.requestStop();
                engine.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 256, {});
            }
            engine.setTimelinePlayer (nullptr);
            engine.audioDeviceStopped();
        }

        beginTest ("Pico do trecho para normalizar");
        {
            Peaks pk;
            pk.max = { 0.1f, 0.5f, 0.2f };
            pk.min = { -0.2f, -0.1f, -0.9f };
            expectEquals (peakInRange (pk, 0, 256), 0.2f);
            expectEquals (peakInRange (pk, 0, 512), 0.5f);
            expectEquals (peakInRange (pk, 512, 10000), 0.9f);
            auto p = oneClip (100);
            expect (setClipGain (p, "c", 100.0f) && p.tracks[0].clips[0].gainDb == 40.0f);
        }

        beginTest ("Aplicar efeitos: ganho certo, latencia descontada, trecho certo, original intacto");
        {
            const auto ramp = dir.getChildFile ("rampa.wav");
            {
                juce::AudioBuffer<float> b (2, 5000);
                for (int i = 0; i < 5000; ++i)
                    for (int ch = 0; ch < 2; ++ch)
                        b.setSample (ch, i, 0.1f + (float) i / 10000.0f);
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> s = std::make_unique<juce::FileOutputStream> (ramp);
                auto w = wav.createWriterFor (s, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (24));
                w->writeFromAudioSampleBuffer (b, 0, 5000);
            }
            const auto size = ramp.getSize();
            EffectChain chain;
            chain.push_back (std::make_unique<testing::GainDelayEffect> (0.5f, 700));   // mais que um bloco
            EffectRenderJob j;
            j.source = ramp;
            j.dest = dir.getChildFile ("fx.wav");
            j.offset = 1000;
            j.length = 3000;
            const auto r = renderEffects (j, chain);
            expect (r.ok && r.length == 3000, r.error);
            const auto b = read (j.dest);
            expectEquals (b.getNumSamples(), 3000);
            for (const int i : { 0, 1, 1500, 2999 })
                expectWithinAbsoluteError (b.getSample (0, i), 0.5f * (0.1f + (float) (1000 + i) / 10000.0f), 1.0e-4f);
            expect (ramp.getSize() == size);

            // Reverb: a cauda entra e acaba sozinha; cancelar não deixa arquivo.
            EffectChain wet;
            wet.push_back (inst::createBuiltinEffect (builtin::reverb));
            j.maxTail = 48000 * 6;
            const auto tail = renderEffects (j, wet);
            expect (tail.ok && tail.length > 3000 + 4800 && tail.length <= 3000 + j.maxTail, juce::String (tail.length));
            const auto cancelled = renderEffects (j, wet, [] (float) { return false; });
            expect (cancelled.cancelled && ! j.dest.exists());
        }

        dir.deleteRecursively();
    }
};

static ClipSoundTests clipSoundTests;

} // namespace bb
