// Testes da fase 2: AudioEngine com cursor de timeline (tocar a partir da posição, loop, gravar no cursor).

#include <juce_audio_formats/juce_audio_formats.h>

#include "engine/AudioEngine.h"
#include "engine/TimelinePlayer.h"
#include "rec/DiskWriter.h"
#include "rec/Recorder.h"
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

        void run (int blocks, const float* const* inputs = nullptr, int numInputs = 0)
        {
            for (int b = 0; b < blocks; ++b)
            {
                player.fillNowForTests();   // o teste roda mais rápido que a thread de leitura
                out.clear();
                engine.audioDeviceIOCallbackWithContext (inputs, numInputs, out.getArrayOfWritePointers(), 2, block, {});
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

    // Rampa: amostra i vale i / 100000 (nos dois canais).
    float rampAt (tl::SamplePos i) { return (float) i / 100000.0f; }

    void writeRampWav (const juce::File& file, int length)
    {
        juce::AudioBuffer<float> data (2, length);
        for (int i = 0; i < length; ++i)
            for (int ch = 0; ch < 2; ++ch)
                data.setSample (ch, i, rampAt (i));
        file.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                  .withSampleRate (rate)
                                                  .withNumChannels (2)
                                                  .withBitsPerSample (24));
        w->writeFromAudioSampleBuffer (data, 0, length);
    }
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
            expectEquals ((int) rig.engine.getPlayhead(), 24000, L"parado: cursor volta ao início do play");
            rig.run (3);
            expectEquals ((int) rig.engine.getPlayhead(), 24000);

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

        const auto rampFile = tempFile ("backbeat-tle-rampa.wav");
        writeRampWav (rampFile, 48000);

        beginTest (L"loop [0, 4800) com rampa: cada amostra tocada = timeline na posição do cursor");
        {
            Rig rig { { rampFile, 0, 0, 48000 } };
            rig.engine.setLoop (0, 4800, true);
            expect (rig.engine.requestPlayFrom (1000));

            tl::SamplePos pos = 1000;   // modelo independente do cursor
            int wraps = 0, bad = 0, badPlayhead = 0;
            for (int b = 0; b < 80; ++b)   // 20480 amostras: 4 voltas, blocos atravessando o fim do loop
            {
                if (b == 30)
                    rig.engine.setLoop (0, 2400, true);   // tocando: só guarda, não muda o loop atual
                rig.run (1);
                for (int j = 0; j < block; ++j)
                {
                    if (! near (rig.output[(size_t) (b * block + j)], rampAt (pos)))
                        ++bad;
                    if (++pos >= 4800)
                    {
                        pos -= 4800;
                        ++wraps;
                    }
                }
                badPlayhead += rig.engine.getPlayhead() == pos ? 0 : 1;
            }
            expect (wraps >= 3, juce::String (wraps) + " voltas");
            expectEquals (bad, 0, L"amostras fora da posição do cursor");
            expectEquals (badPlayhead, 0, L"cursor diferente do modelo");
            expectEquals ((int) rig.player.getUnderruns(), 0);
        }

        beginTest (L"gravar com loop ligado não dá a volta: timeline segue reta");
        {
            Rig rig { { rampFile, 0, 0, 48000 } };
            rig.engine.setLoop (0, 4800, true);
            const auto file = tempFile ("backbeat-tle-rec-loop.wav");
            juce::String error;
            auto writer = DiskWriter::createWav (file, rate, 2, 24, 4.0, error);
            expect (writer != nullptr, error);
            if (writer == nullptr)
                return;

            RecordTargets t;
            t.trackWriters[0] = writer.get();
            t.timelineStart = 2000;
            expect (rig.engine.requestRecord (t));
            constexpr int blocks = 40;   // 10240 amostras, passa bem de 4800
            rig.run (blocks);
            int bad = 0;
            for (int k = 0; k < blocks * block; ++k)
                bad += near (rig.output[(size_t) k], rampAt (2000 + k)) ? 0 : 1;
            expectEquals (bad, 0);
            expectEquals ((int) rig.engine.getPlayhead(), 2000 + blocks * block);

            rig.engine.requestStop();
            rig.run (1);
            expectEquals ((int) rig.engine.getPlayhead(), 2000, L"fim da gravação: cursor volta ao início do take");
            writer->finish();
            file.deleteFile();
        }
        rampFile.deleteFile();

        beginTest (L"fim do projeto: tocar avisa que chegou ao fim, exceto dentro do loop");
        {
            Rig rig { { quarterFile, 0, 0, 4800 } };
            expect (rig.engine.requestPlayFrom (1000));
            rig.run (10);                                   // 1000 + 2560 < 4800
            expect (! rig.engine.playbackReachedEnd (4800));
            rig.run (20);                                   // passou de 4800
            expect (rig.engine.playbackReachedEnd (4800));
            rig.engine.requestStop();
            rig.run (1);
            expectEquals ((int) rig.engine.getPlayhead(), 1000);
            expect (! rig.engine.playbackReachedEnd (4800), L"parado nunca chega ao fim");

            rig.engine.setLoop (0, 9600, true);             // loop passa do fim do projeto
            expect (rig.engine.requestPlayFrom (0));
            rig.run (30);                                   // 7680: dentro do loop
            expect (! rig.engine.playbackReachedEnd (4800));
            rig.engine.requestStop();
            rig.run (1);

            expect (rig.engine.requestPlayFrom (6000));     // começou depois do fim: não para
            rig.run (4);
            expect (! rig.engine.playbackReachedEnd (4800));
            rig.engine.requestStop();
            rig.run (1);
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
            t.trackWriters[0] = writer.get();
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

        beginTest (L"cue falhou: pedido recusado e nada publicado");
        {
            testing::FakeDevice device { rate, block };
            AudioEngine engine;
            engine.audioDeviceAboutToStart (&device);
            TimelinePlayer unprepared;                 // sem prepare(): cue() devolve false
            engine.setTimelinePlayer (&unprepared);
            engine.setPlayhead (500);
            expect (! engine.requestPlayFrom (7000));
            RecordTargets t;
            t.timelineStart = 7000;
            expect (! engine.requestRecord (t));
            expectEquals ((int) engine.getPlayhead(), 500, L"cursor não mudou");
            engine.setTimelinePlayer (nullptr);
            expect (engine.requestPlayFrom (0), L"sem pedido pendente preso");
            engine.audioDeviceStopped();
        }

        beginTest (L"faixas: ganho da faixa 2, mudo na faixa 0, entrada do canal de instrumento 5 não interfere");
        {
            const auto halfFile = tempFile ("backbeat-tle-050.wav");
            testing::writeConstantWav (halfFile, 2, (int) rate, 0.5f, 0.5f, rate);
            Rig rig {};
            PlaybackPlan plan;
            plan.slots[0].push_back ({ halfFile, 0, 0, 48000 });
            plan.slots[2].push_back ({ quarterFile, 0, 0, 48000 });
            rig.player.setPlan (std::move (plan));
            rig.engine.setTrackGain (2, 0.25f);
            rig.engine.setTrackMute (0, true);
            rig.engine.setTrackRecordSource (5, 5);    // a faixa 5 grava o canal 5 (desarmada, sem ouvir)
            std::vector<float> live ((size_t) block, 0.3f);
            const float* inputs[] = { live.data() };
            expect (rig.engine.requestPlayFrom (0));
            rig.run (4, inputs, 1);
            for (int b = 0; b < 4; ++b)
            {
                // Trocar a entrada de outro canal (sem ouvir) entre blocos não muda a saída da faixa 2.
                rig.engine.setInstrumentInput (5, b % 2 == 0 ? LiveSource { tl::SourceKind::input, 0, -1 }
                                                             : LiveSource { tl::SourceKind::app, -1, -1, 0 });
                rig.run (1, inputs, 1);
            }
            int bad = 0;
            for (auto v : rig.output)
                bad += near (v, 0.25f * 0.25f) ? 0 : 1;
            expectEquals (bad, 0, L"saída = clipe do slot 2 × 0,25");
            expectWithinAbsoluteError (rig.engine.takeTrackPeak (2), 0.25f * 0.25f, 1.0e-5f, L"medidor depois do fader");
            expectEquals (rig.engine.takeTrackPeak (0), 0.0f, L"slot mudo: medidor zerado");
            rig.engine.setInstrumentInput (2, { tl::SourceKind::input, -1, -1 });
            rig.engine.setTrackRecordSource (2, 2);
            rig.engine.setTrackArmed (2, true);
            rig.engine.setInstrumentMonitor (2, true);
            rig.run (1, inputs, 1);
            expectWithinAbsoluteError (rig.engine.takeTrackPeak (2), 0.25f * 0.25f, 1.0e-5f,
                                       L"armada numa entrada indisponível: medidor mostra a reprodução");
            rig.engine.setInstrumentInput (5, { tl::SourceKind::input, 0, -1 });
            rig.engine.setInstrumentMonitor (5, true);
            rig.engine.setTrackMute (5, true);   // mudo da faixa não cala o instrumento
            rig.output.clear();
            rig.run (1, inputs, 1);
            expectWithinAbsoluteError (rig.engine.takeInstrumentPeak (5), 0.3f, 1.0e-6f, L"a entrada do canal 5 soa (medidor antes do volume)");
            int wrong = 0;
            for (auto v : rig.output)
                wrong += near (v, 0.25f * 0.25f + 0.3f) ? 0 : 1;
            expectEquals (wrong, 0, L"saída = clipe da faixa 2 + entrada ao vivo do canal 5");
            rig.engine.requestStop();
            rig.run (1);
            halfFile.deleteFile();
        }

        quarterFile.deleteFile();
    }
};

class RecorderTakeDirTests final : public juce::UnitTest
{
public:
    RecorderTakeDirTests() : juce::UnitTest (L"Recorder na pasta do take", "rec") {}

    void runTest() override
    {
        testing::FakeDevice device { rate, block };
        AudioEngine engine;
        engine.audioDeviceAboutToStart (&device);
        juce::AudioBuffer<float> out (2, block);
        const auto runBlocks = [&] (int n)
        {
            for (int b = 0; b < n; ++b)
                engine.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, block, {});
        };

        const auto dir = tempFile ("backbeat-tle-take");
        dir.deleteRecursively();

        Recorder::Metadata meta;
        meta.tracks.push_back ({ "t1", "t1", 0, tl::instrumentSource() });
        meta.tracks.push_back ({ "t2", "Guitarra", 3, tl::inputSource (0) });
        engine.setInstrumentInput (0, { tl::SourceKind::instrument });
        engine.setTrackRecordSource (0, 0);

        beginTest (L"stems repetidos ou nenhuma faixa: recusa sem criar nada");
        {
            Recorder rec (engine);
            juce::String error;
            auto dup = meta;
            dup.tracks.push_back ({ "t3", "guitarra", 4, tl::inputSource (1) });   // "Guitarra" com outra caixa
            expect (! rec.startRecording (dir, dup, 0, error));
            expect (error.isNotEmpty());
            expect (! rec.startRecording (dir, {}, 0, error));

            auto sameSlot = meta;
            sameSlot.tracks.push_back ({ "t3", "t3", 3, tl::inputSource (1) });   // slot 3 já é da t2
            error = {};
            expect (! rec.startRecording (dir, sameSlot, 0, error));
            expect (error.contains ("slot 3"), error);

            auto outOfRange = meta;
            outOfRange.tracks.push_back ({ "t3", "t3", tl::maxTracks, tl::inputSource (1) });
            error = {};
            expect (! rec.startRecording (dir, outOfRange, 0, error));
            expect (error.contains ("limite"), error);

            for (const auto* bad : { "a/b", "a\\b", "c:x", "..", " .. ", "fim.", "fim " })
            {
                auto m = meta;
                m.tracks[1].fileStem = bad;
                expect (! rec.startRecording (dir, m, 0, error), juce::String ("stem aceito: ") + bad);
            }
            expect (! dir.exists(), L"nada criado");
        }

        beginTest (L"take guarda timelineStart e um WAV por faixa armada");
        {
            Recorder rec (engine);
            juce::String error;
            expect (rec.startRecording (dir, meta, 12345, error), error);
            runBlocks (20);
            rec.stop();
            runBlocks (1);
            for (int i = 0; i < 400 && rec.getState() != Recorder::State::idle; ++i)
            {
                rec.poll();
                juce::Thread::sleep (5);
            }
            expect (rec.getState() == Recorder::State::idle);

            const auto* take = rec.getLastTake();
            expect (take != nullptr);
            if (take != nullptr)
            {
                expectEquals ((int) take->timelineStart, 12345);
                expectEquals ((int) take->files.size(), 2);
                if (take->files.size() == 2)
                {
                    expect (take->files[0].first == "t1");
                    expect (take->files[0].second == dir.getChildFile ("t1.wav"));
                    expect (take->files[0].second.existsAsFile());
                    expect (take->files[1].first == "t2");
                    expect (take->files[1].second == dir.getChildFile ("Guitarra.wav"));
                    expect (take->files[1].second.existsAsFile());
                }
                expect (take->folder == dir);
                expect (dir.getChildFile ("t1.mid").existsAsFile(), L"faixa de instrumento armada: t1.mid");
                expect (! dir.getChildFile ("Guitarra.mid").existsAsFile(), L"entrada não gera .mid");
                expect (dir.getChildFile ("sessao.json").existsAsFile());
            }
        }

        beginTest (L"pasta do take com arquivos é recusada e nada é apagado");
        {
            Recorder rec (engine);
            juce::String error;
            expect (! rec.startRecording (dir, meta, 0, error));
            expect (error.isNotEmpty());
            expect (dir.getChildFile ("t1.wav").existsAsFile(), L"o take anterior continua lá");
            expect (rec.getState() == Recorder::State::idle);
        }

        beginTest (L"take só de entrada: duração = tamanho do WAV (com a compensação completada)");
        {
            const auto dir2 = tempFile ("backbeat-tle-take-entrada");
            dir2.deleteRecursively();
            Recorder rec (engine);
            Recorder::Metadata m;
            m.inputCompensationSamples = 500;
            m.tracks.push_back ({ "t2", "t2", 3, tl::inputSource (0) });
            engine.setInstrumentInput (3, { tl::SourceKind::input, 0, -1 });   // o motor descarta a compensação
            engine.setTrackRecordSource (3, 3);
            juce::String error;
            expect (rec.startRecording (dir2, m, 0, error), error);
            runBlocks (20);
            rec.stop();
            runBlocks (1);
            for (int i = 0; i < 400 && rec.getState() != Recorder::State::idle; ++i)
            {
                rec.poll();
                juce::Thread::sleep (5);
            }
            const auto* take = rec.getLastTake();
            expect (take != nullptr && take->folder == dir2);
            if (take != nullptr)
                expectEquals ((int) std::llround (take->durationSec * rate), 20 * block, L"20 blocos gravados");
            dir2.deleteRecursively();
        }

        engine.audioDeviceStopped();
        dir.deleteRecursively();
    }
};

static TimelineEngineTests timelineEngineTests;
static RecorderTakeDirTests recorderTakeDirTests;

} // namespace bb
