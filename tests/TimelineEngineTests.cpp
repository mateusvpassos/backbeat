// Testes da fase 2: AudioEngine com cursor de timeline (tocar a partir da posição, loop, gravar no cursor).

#include <juce_audio_formats/juce_audio_formats.h>

#include "engine/AudioEngine.h"
#include "engine/TimelinePlayer.h"
#include "rec/DiskWriter.h"
#include "TestHelpers.h"

#include <cmath>
#include <vector>

namespace bb
{

namespace
{
    constexpr double rate = 48000.0;
    constexpr int block = 256;

    juce::File tempFile (const juce::String& name)
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
    }

    // Motor sem plugin (bateria grava silêncio) com um TimelinePlayer ligado; guarda o canal esquerdo.
    struct Rig
    {
        explicit Rig (std::initializer_list<PlannedClip> clips)
        {
            engine.audioDeviceAboutToStart (&device);
            player.prepare (rate, block);
            PlaybackPlan plan;
            for (const auto& c : clips)
                plan.slots[0].push_back (c);
            player.setPlan (std::move (plan));
            engine.setTimelinePlayer (&player);
            out.setSize (2, block);
        }

        ~Rig()
        {
            engine.audioDeviceStopped();
            engine.setTimelinePlayer (nullptr);
        }

        void run (int blocks)
        {
            for (int b = 0; b < blocks; ++b)
            {
                player.fillNowForTests();   // o teste roda mais rápido que a thread de leitura
                out.clear();
                engine.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, block, {});
                output.insert (output.end(), out.getReadPointer (0), out.getReadPointer (0) + block);
            }
        }

        testing::FakeDevice device { rate, block };
        AudioEngine engine;
        TimelinePlayer player;
        juce::AudioBuffer<float> out;
        std::vector<float> output;
    };

    bool near (float a, float b) { return std::abs (a - b) < 1.0e-5f; }
}

class TimelineEngineTests final : public juce::UnitTest
{
public:
    TimelineEngineTests() : juce::UnitTest (L"Motor com timeline", "engine") {}

    void runTest() override
    {
        const auto quarterFile = tempFile ("backbeat-tle-025.wav");
        testing::writeConstantWav (quarterFile, 2, (int) rate * 4, 0.25f, 0.25f, rate);

        beginTest (L"tocar a partir de 24000: silêncio até o clipe e cursor andando");
        {
            Rig rig { { quarterFile, 48000, 0, 48000 } };   // clipe em [48000, 96000)
            expect (rig.engine.requestPlayFrom (24000));
            expectEquals ((int) rig.engine.getPlayhead(), 24000, "cursor no início pedido");

            bool playheadOk = true;
            for (int b = 0; b < 400; ++b)
            {
                rig.run (1);
                playheadOk = playheadOk && rig.engine.getPlayhead() == 24000 + (tl::SamplePos) (b + 1) * block;
            }
            expect (playheadOk, L"o cursor anda um bloco por bloco");
            expect (rig.engine.getTransportState() == TransportState::playing);

            int wrong = -1;
            for (int i = 0; i < (int) rig.output.size() && wrong < 0; ++i)
            {
                const float want = i < 24000 ? 0.0f : (i < 72000 ? 0.25f : 0.0f);
                if (! near (rig.output[(size_t) i], want))
                    wrong = i;
            }
            expectEquals (wrong, -1, L"primeira amostra errada");
            expectEquals ((int) rig.player.getUnderruns(), 0);

            rig.engine.requestStop();
            rig.run (1);
            expect (rig.engine.getTransportState() == TransportState::idle);
            const auto stoppedAt = rig.engine.getPlayhead();
            expectEquals ((int) stoppedAt, 24000 + 400 * block, L"parado: cursor fica onde parou");
            rig.run (3);
            expectEquals ((int) rig.engine.getPlayhead(), (int) stoppedAt);

            rig.engine.setPlayhead (1000);
            expectEquals ((int) rig.engine.getPlayhead(), 1000, L"parado: dá para mover o cursor");
        }

        beginTest (L"loop [0, 4800): o cursor volta para o começo");
        {
            Rig rig { { quarterFile, 0, 0, 48000 } };
            rig.engine.setLoop (0, 4800, true);
            expect (rig.engine.requestPlayFrom (0));
            rig.run ((10000 + block - 1) / block);
            expect (rig.engine.getPlayhead() < 4800, "cursor em " + juce::String (rig.engine.getPlayhead()));

            rig.engine.requestStop();
            rig.run (1);
            rig.engine.setLoop (0, 4800, true);
            expect (rig.engine.requestPlayFrom (6000));   // começou depois do fim do loop: segue reto
            rig.run (40);
            expectEquals ((int) rig.engine.getPlayhead(), 6000 + 40 * block);
        }

        beginTest (L"gravar no cursor 96000: timeline toca, WAV com a duração do take e clique no tempo 4");
        {
            Rig rig { { quarterFile, 90000, 0, 150000 } };   // clipe em [90000, 240000)
            rig.engine.setTempo (120.0);                    // 24000 amostras por tempo
            rig.engine.setBeatsPerBar (4);
            rig.engine.setMetronomeOn (true);
            rig.engine.setLoop (0, 4800, true);             // a gravação ignora o loop

            const auto file = tempFile ("backbeat-tle-bateria.wav");
            juce::String error;
            auto writer = DiskWriter::createWav (file, rate, 2, 24, 4.0, error);
            expect (writer != nullptr, error);
            if (writer == nullptr)
                return;

            RecordTargets t;
            t.drum = writer.get();
            t.countInBeats = 4;
            t.timelineStart = 96000;
            expect (rig.engine.requestRecord (t));

            constexpr int countInSamples = 96000;           // 4 * 24000, já múltiplo de 256 (375 blocos)
            rig.run (countInSamples / block);
            expect (rig.engine.getTransportState() == TransportState::countIn);
            expectEquals ((int) rig.engine.getPlayhead(), 96000, L"na contagem o cursor espera no ponto de gravar");

            constexpr int takeBlocks = 200;
            rig.run (takeBlocks);
            expect (rig.engine.getTransportState() == TransportState::recording);
            expectEquals ((int) rig.engine.getPlayhead(), 96000 + takeBlocks * block);
            expect (rig.engine.getMetronomeBeat() == (96000 + takeBlocks * block - 1) / 24000);

            rig.engine.requestStop();
            rig.run (1);
            expect (rig.engine.takeResourcesReleased());
            writer->finish();
            expectEquals ((int) writer->getWrittenSamples(), takeBlocks * block, L"bateria.wav com a duração do take");

            // Contagem: só o metrônomo (4 cliques), timeline calada.
            int clicks = 0, quiet = 1 << 20;
            for (int i = 0; i < countInSamples; ++i)
            {
                if (std::abs (rig.output[(size_t) i]) > 1.0e-5f)
                {
                    if (quiet > 500)
                        ++clicks;
                    quiet = 0;
                }
                else
                {
                    ++quiet;
                }
            }
            expectEquals (clicks, 4);

            // Depois da contagem: timeline (0,25) + clique do tempo 4 já na primeira amostra.
            const auto residual = [&] (int i) { return rig.output[(size_t) i] - 0.25f; };
            bool silentBefore = true;
            for (int i = countInSamples - 2000; i < countInSamples; ++i)
                silentBefore = silentBefore && near (rig.output[(size_t) i], 0.0f);
            expect (silentBefore, L"nada soando logo antes do tempo 4");
            expect (near (residual (countInSamples), 0.0f), L"clique começa em zero (seno)");
            expect (std::abs (residual (countInSamples + 1)) > 1.0e-4f, L"clique do tempo 4 na 1ª amostra do take");
            expect (near (residual (countInSamples + 5000), 0.0f), L"timeline tocando durante a gravação");
            expectEquals ((int) rig.player.getUnderruns(), 0);
            file.deleteFile();
        }

        beginTest (L"taxa do projeto diferente da do dispositivo: não toca nem grava");
        {
            Rig rig { { quarterFile, 0, 0, 48000 } };
            rig.engine.setExpectedSampleRate (44100);
            expect (! rig.engine.sampleRateMatches());
            expect (! rig.engine.requestPlayFrom (0));
            RecordTargets t;
            expect (! rig.engine.requestRecord (t));
            rig.run (1);
            expect (rig.engine.getTransportState() == TransportState::idle);

            rig.engine.setExpectedSampleRate (48000);
            expect (rig.engine.sampleRateMatches());
            expect (rig.engine.requestPlayFrom (0));
        }

        quarterFile.deleteFile();
    }
};

static TimelineEngineTests timelineEngineTests;

} // namespace bb
