// Motor do Praticar na thread de áudio: relógio × velocidade, banda amostra a amostra, contagem, esperar nota,
// laço, pausa e captura das notas do slot do jogador com a posição da música.

#include "engine/AudioEngine.h"
#include "engine/PracticeEngine.h"
#include "TestHelpers.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace bb::testing
{

namespace
{
    constexpr double rate = 48000.0;
    constexpr int block = 256;

    // Instrumento falso: 1.0 na amostra de cada note-on; guarda note-ons e note-offs recebidos.
    class ImpulseInstrument final : public juce::AudioPluginInstance
    {
    public:
        ImpulseInstrument()
            : juce::AudioPluginInstance (BusesProperties().withOutput ("Saida", juce::AudioChannelSet::stereo(), true)) {}

        void fillInPluginDescription (juce::PluginDescription& d) const override { d.name = "Impulso"; d.isInstrument = true; }
        const juce::String getName() const override { return "Impulso"; }
        void prepareToPlay (double, int) override { ++prepared; }
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            for (const auto m : midi)
            {
                const auto msg = m.getMessage();
                if (msg.isNoteOn())
                {
                    noteOns.push_back (msg.getNoteNumber());
                    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                        buffer.setSample (ch, m.samplePosition, 1.0f);
                }
                else if (msg.isNoteOff())
                {
                    noteOffs.push_back (msg.getNoteNumber());
                }
            }
        }
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}

        std::vector<int> noteOns, noteOffs;
        int prepared = 0;
    };

    struct Rig
    {
        Rig()
        {
            engine.audioDeviceAboutToStart (&device);
            out.setSize (2, block);
            practice().setInstrumentFactory ([this] (const juce::String&, bool, const juce::String&)
            {
                auto p = std::make_unique<ImpulseInstrument>();
                band.push_back (p.get());
                return p;
            });
        }
        ~Rig() { engine.audioDeviceStopped(); }

        PracticeEngine& practice() { return engine.getPractice(); }

        void loadBand (std::vector<BandEvent> events, int parts = 1)
        {
            practice().load (std::make_shared<const std::vector<BandEvent>> (std::move (events)),
                             std::vector<juce::String> ((size_t) parts, "piano"), std::vector<bool> ((size_t) parts, false),
                             "acustico");
        }

        void run (int blocks)
        {
            for (int b = 0; b < blocks; ++b)
            {
                out.clear();
                engine.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, block, {});
                outL.insert (outL.end(), out.getReadPointer (0), out.getReadPointer (0) + block);
            }
        }
        void runSeconds (double s) { run ((int) std::ceil (s * rate / block)); }

        // Amostras com |valor| > limiar.
        std::vector<int> hits (float threshold = 0.5f) const
        {
            std::vector<int> h;
            for (size_t i = 0; i < outL.size(); ++i)
                if (std::abs (outL[i]) > threshold)
                    h.push_back ((int) i);
            return h;
        }

        float peak (int from, int to) const
        {
            float p = 0.0f;
            for (int i = from; i < to && i < (int) outL.size(); ++i)
                p = juce::jmax (p, std::abs (outL[(size_t) i]));
            return p;
        }

        FakeDevice device { rate, block };
        AudioEngine engine;
        juce::AudioBuffer<float> out;
        std::vector<float> outL;
        std::vector<ImpulseInstrument*> band;
    };

    BandEvent ev (double sec, int note, bool on, int part = 0)
    {
        return { sec, (std::uint8_t) part, (std::uint8_t) note, (std::uint8_t) (on ? 100 : 0), on };
    }
}

class PracticeEngineTests final : public juce::UnitTest
{
public:
    PracticeEngineTests() : juce::UnitTest ("PracticeEngine", "Backbeat") {}

    void runTest() override
    {
        beginTest (L"evento da banda em 1,0 s soa na amostra 48000 (velocidade 1) e 96000 (velocidade 0,5)");
        for (const double speed : { 1.0, 0.5 })
        {
            Rig rig;
            rig.loadBand ({ ev (1.0, 60, true), ev (1.5, 60, false) });
            expectEquals ((int) rig.band.size(), 1);
            expect (rig.band[0]->prepared > 0, "instrumento preparado no load (thread de mensagens)");
            rig.practice().setBandOn (true);
            rig.practice().start (0.0, 0.0, speed);
            rig.runSeconds (2.0 / speed + 0.1);
            const auto h = rig.hits();
            expectEquals ((int) h.size(), 1);
            if (! h.empty())
                expectEquals (h[0], speed == 1.0 ? 48000 : 96000);
            expect (rig.band[0]->noteOffs.size() == 1, "note-off em 1,5 s");
        }

        beginTest (L"volume da banda");
        {
            Rig rig;
            rig.loadBand ({ ev (0.5, 60, true) });
            rig.practice().setBandOn (true);
            rig.practice().setBandGain (0.5f);
            rig.practice().start (0.0, 0.0, 1.0);
            rig.runSeconds (1.0);
            expectWithinAbsoluteError (rig.outL[24000], 0.5f, 1.0e-6f);
        }

        beginTest (L"banda desligada = silêncio (começa desligada)");
        {
            Rig rig;
            rig.loadBand ({ ev (0.5, 60, true), ev (0.7, 60, false) });
            rig.practice().start (0.0, 0.0, 1.0);
            rig.runSeconds (1.0);
            expectEquals (rig.peak (0, (int) rig.outL.size()), 0.0f);
            expect (rig.band[0]->noteOns.empty());
        }

        beginTest (L"mapa de tempo com mudança de BPM: eventos já em segundos");
        {
            // 120 bpm no 1º compasso (tempo 1 = 0,5 s), 80 bpm depois do tempo 2 (tempo 2,5 = 1,0 + 0,375 s).
            Rig rig;
            rig.loadBand ({ ev (0.5, 60, true), ev (0.6, 60, false), ev (1.375, 62, true), ev (1.4, 62, false) });
            rig.practice().setBandOn (true);
            rig.practice().start (0.0, 0.0, 1.0);
            rig.runSeconds (2.0);
            const auto h = rig.hits();
            expect (h == std::vector<int> { 24000, 66000 });
        }

        beginTest (L"esperar nota: setHoldAt(2,0) congela em 2,0 e retoma");
        {
            Rig rig;
            rig.loadBand ({ ev (2.0, 60, true), ev (2.5, 62, true) });
            rig.practice().setBandOn (true);
            rig.practice().setHoldAt (2.0);
            rig.practice().start (0.0, 0.0, 1.0);
            rig.runSeconds (3.0);
            expectEquals (rig.practice().songPosition(), 2.0);
            rig.run (20);
            expectEquals (rig.practice().songPosition(), 2.0);
            expect (rig.hits() == std::vector<int> { 96000 }, "a nota no ponto de espera toca; a seguinte não");
            expect (rig.band[0]->noteOffs.empty(), "esperando, as notas da banda seguem soando (Rubato)");

            const int frozenAt = (int) rig.outL.size();
            rig.practice().setHoldAt (-1.0);
            rig.runSeconds (0.6);
            expect (rig.hits() == std::vector<int> { 96000, frozenAt + 23999 }, "retoma de 2,0 sem salto");
            expectWithinAbsoluteError (rig.practice().songPosition(), 2.0 + (double) ((int) rig.outL.size() - frozenAt) / rate, 1.0e-9);
        }

        beginTest (L"laço volta ao início do trecho com 1 compasso de contagem");
        {
            Rig rig;
            rig.loadBand ({ ev (0.2, 59, true), ev (1.2, 60, true), ev (1.3, 60, false), ev (2.0, 61, true) });
            rig.practice().setBandOn (true);
            rig.practice().setLoop (1.0, 2.0);
            rig.practice().start (1.0, 0.5, 1.0, 2);   // contagem de 2 tempos de 0,25 s
            rig.runSeconds (3.0);
            // trecho = 0,5 s de contagem + 1,0 s: volta na amostra 72000
            expect (rig.hits() == std::vector<int> { 33600, 72000 + 33600 }, "1,2 s toca nas duas voltas; 0,2 e 2,0 nunca");
            expect (rig.peak (0, 300) > rig.peak (12000, 12300), "acento no 1º clique");
            expect (rig.peak (12000, 12300) > 0.1f, "2º clique");
            expect (rig.peak (72000, 72300) > 0.1f, "contagem de novo na volta");
            expectEquals (rig.peak (2000, 11000), 0.0f);
            expectEquals (rig.peak (36000, 72000), 0.0f);
            expect (rig.peak (144000, 144300) > 0.1f, "2ª volta em 144000");
            expectWithinAbsoluteError (rig.practice().songPosition(), 0.5 + ((int) rig.outL.size() - 1 - 144000) / rate, 1.0e-9);
        }

        beginTest (L"contagem toca cliques antes de fromSec (acento no 1º) e a posição começa em from - contagem");
        {
            Rig rig;
            rig.practice().start (1.0, 1.0, 1.0, 4);
            rig.run (1);
            expectWithinAbsoluteError (rig.practice().songPosition(), (block - 1) / rate, 1.0e-12);
            rig.runSeconds (1.5);
            for (const int at : { 0, 12000, 24000, 36000 })
                expect (rig.peak (at, at + 300) > 0.1f, "clique em " + juce::String (at));
            expect (rig.peak (0, 300) > rig.peak (12000, 12300) * 1.1f, "acento no 1º");
            expectEquals (rig.peak (300 + 1700, 12000), 0.0f);
            expectEquals (rig.peak (36000 + 2000, (int) rig.outL.size()), 0.0f, "nada depois de fromSec");
        }

        beginTest (L"pausar solta as notas e para o relógio; retomar continua");
        {
            Rig rig;
            rig.loadBand ({ ev (0.5, 60, true), ev (1.5, 62, true), ev (3.0, 60, false) });
            rig.practice().setBandOn (true);
            rig.practice().start (0.0, 0.0, 1.0);
            rig.runSeconds (1.0);
            rig.practice().pause();
            rig.run (1);
            const double paused = rig.practice().songPosition();
            expect (rig.band[0]->noteOffs == std::vector<int> { 60 }, "note-off ao pausar");
            rig.runSeconds (1.0);
            expectEquals (rig.practice().songPosition(), paused);
            expect (rig.practice().isRunning());
            const int resumedAt = (int) rig.outL.size();
            rig.practice().resume();
            rig.runSeconds (2.2);   // passa de 3,0 s
            expect (rig.practice().songPosition() > 3.0);
            expect (rig.hits() == std::vector<int> { 24000, resumedAt + (int) std::llround ((1.5 - paused) * rate) - 1 },
                    "1,5 s toca depois de retomar, contando de onde parou");
            expect (rig.band[0]->noteOffs.size() == 1, "o note-off em 3,0 s não repete");
            rig.practice().stop();
            rig.run (1);
            expect (! rig.practice().isRunning());
        }

        beginTest (L"nota do canal de instrumento do jogador capturada com a posição da música (o canal roda sem ouvir)");
        for (const double speed : { 1.0, 0.5 })
        {
            Rig rig;
            auto player = std::make_unique<ImpulseInstrument>();
            rig.engine.setInstrumentPlugin (3, std::move (player));
            LiveSource src;
            src.kind = tl::SourceKind::instrument;
            rig.engine.setInstrumentInput (3, src);   // sem "ouvir": o canal do jogador roda por ser o do jogador
            rig.engine.setInstrumentMidiInput (3, 0);
            rig.practice().setPlayerChannel (3);

            rig.engine.pushTargetedNote (3, 64, 90, true);   // parado: descartada
            rig.run (1);
            PracticeEngine::PlayerNote n {};
            expect (! rig.practice().popPlayerNote (n), "parado não captura");

            rig.practice().start (0.0, 0.0, speed);
            rig.run (10);
            rig.engine.pushTargetedNote (3, 64, 90, true);
            rig.run (1);
            rig.engine.pushTargetedNote (3, 64, 0, false);
            rig.engine.pushTargetedNote (1, 65, 90, true);   // outro canal: não é o jogador
            rig.run (1);

            expect (rig.practice().popPlayerNote (n));
            expectWithinAbsoluteError (n.sec, 10 * block * speed / rate, 1.0e-12);
            expectEquals ((int) n.note, 64);
            expectEquals ((int) n.velocity, 90);
            expectEquals ((int) n.channel, 1);
            expect (n.on);
            expect (rig.practice().popPlayerNote (n));
            expectWithinAbsoluteError (n.sec, 11 * block * speed / rate, 1.0e-12);
            expect (! n.on);
            expect (! rig.practice().popPlayerNote (n));
        }

        beginTest (L"trocar a banda tocando não repete o que já passou");
        {
            Rig rig;
            rig.loadBand ({ ev (0.5, 60, true), ev (1.5, 62, true) });
            rig.practice().setBandOn (true);
            rig.practice().start (0.0, 0.0, 1.0);
            rig.runSeconds (1.0);
            rig.loadBand ({ ev (0.5, 60, true), ev (1.5, 62, true) });
            rig.runSeconds (1.0);
            expectEquals ((int) rig.hits().size(), 2);
            expect (rig.band[1]->noteOns == std::vector<int> { 62 });
        }

        beginTest (L"parar solta as notas da banda");
        {
            Rig rig;
            rig.loadBand ({ ev (0.1, 60, true), ev (0.1, 64, true), ev (3.0, 60, false) });
            rig.practice().setBandOn (true);
            rig.practice().start (0.0, 0.0, 1.0);
            rig.runSeconds (0.5);
            expect (rig.band[0]->noteOffs.empty());
            rig.practice().stop();
            rig.run (1);
            auto offs = rig.band[0]->noteOffs;
            std::sort (offs.begin(), offs.end());
            expect (offs == std::vector<int> { 60, 64 });
        }

        beginTest (L"desligar a banda solta as notas que soavam");
        {
            Rig rig;
            rig.loadBand ({ ev (0.1, 60, true), ev (3.0, 60, false), ev (1.0, 62, true) });
            rig.practice().setBandOn (true);
            rig.practice().start (0.0, 0.0, 1.0);
            rig.runSeconds (0.5);
            rig.practice().setBandOn (false);
            rig.runSeconds (1.0);
            expect (rig.band[0]->noteOffs == std::vector<int> { 60 });
            expect (rig.band[0]->noteOns == std::vector<int> { 60 }, "desligada: nada novo");
        }

        beginTest (L"contagem a 0,5×: cliques no dobro do tempo; nota do jogador na contagem tem posição negativa");
        {
            Rig rig;
            auto player = std::make_unique<ImpulseInstrument>();
            rig.engine.setInstrumentPlugin (0, std::move (player));
            LiveSource src;
            src.kind = tl::SourceKind::instrument;
            rig.engine.setInstrumentInput (0, src);
            rig.engine.setInstrumentMidiInput (0, 0);
            rig.engine.setInstrumentGain (0, 0.0f);   // só a captura: o impulso do jogador não entra na saída
            rig.engine.setInstrumentMonitor (0, true);
            rig.practice().setPlayerChannel (0);

            rig.practice().start (0.5, 1.0, 0.5, 4);   // posição começa em -0,5
            rig.run (10);
            rig.engine.pushTargetedNote (0, 60, 100, true);
            rig.runSeconds (2.2);
            PracticeEngine::PlayerNote n {};
            expect (rig.practice().popPlayerNote (n));
            expectWithinAbsoluteError (n.sec, -0.5 + 10 * block * 0.5 / rate, 1.0e-12);
            expect (n.sec < 0.0);

            for (const int at : { 0, 24000, 48000, 72000 })
                expect (rig.peak (at, at + 300) > 0.1f, "clique em " + juce::String (at));
            expectEquals (rig.peak (2000, 24000), 0.0f);
            expectEquals (rig.peak (74000, (int) rig.outL.size()), 0.0f);
        }

        beginTest (L"antecedência maior que a contagem: cliques só no último compasso; laço volta para from - antecedência");
        {
            Rig rig;
            rig.practice().setLoop (1.0, 1.5);
            rig.practice().start (1.0, 1.5, 1.0, 4, 0.25);   // relógio em -0,5; cliques em 0, 0,25, 0,5, 0,75
            rig.run (1);
            expectWithinAbsoluteError (rig.practice().songPosition(), -0.5 + (block - 1) / rate, 1.0e-12);
            rig.runSeconds (2.8);
            expectEquals (rig.peak (0, 23900), 0.0f, "nada antes do último compasso");
            for (const int at : { 24000, 36000, 48000, 60000 })
                expect (rig.peak (at, at + 300) > 0.1f, "clique em " + juce::String (at));
            expect (rig.peak (24000, 24300) > rig.peak (36000, 36300) * 1.1f, "acento no 1º clique");
            expectEquals (rig.peak (62000, 96000 + 23900), 0.0f);
            // trecho = 1,5 s de antecedência + 0,5 s: volta em 96000 com os cliques de novo 0,5 s depois
            expect (rig.peak (96000 + 24000, 96000 + 24300) > 0.1f, "cliques de novo na volta");
        }

        beginTest (L"cliques que cairiam antes do começo da antecedência não tocam");
        {
            Rig rig;
            rig.practice().start (1.0, 0.5, 1.0, 4, 0.25);   // só os 2 últimos cabem
            rig.runSeconds (1.0);
            expect (rig.peak (0, 300) > 0.1f && rig.peak (12000, 12300) > 0.1f);
            expect (rig.peak (0, 300) > rig.peak (12000, 12300) * 1.1f, "o 1º que toca leva o acento");
            expectEquals (rig.peak (2000, 11900), 0.0f);
            expectEquals (rig.peak (14000, (int) rig.outL.size()), 0.0f);
        }

        beginTest (L"nota do jogador traz o canal MIDI");
        {
            Rig rig;
            rig.engine.setInstrumentPlugin (0, std::make_unique<ImpulseInstrument>());
            LiveSource src;
            src.kind = tl::SourceKind::instrument;
            rig.engine.setInstrumentInput (0, src);
            rig.engine.setInstrumentMidiInput (0, 0);
            rig.engine.setInstrumentGain (0, 0.0f);
            rig.engine.setInstrumentMonitor (0, true);
            rig.practice().setPlayerChannel (0);
            rig.practice().start (0.0, 0.0, 1.0);
            rig.run (2);
            rig.engine.pushTargetedMessage (0, 0x99, 38, 100);
            rig.run (2);
            PracticeEngine::PlayerNote n {};
            expect (rig.practice().popPlayerNote (n));
            expectEquals ((int) n.channel, 10);
            expectEquals ((int) n.note, 38);
            expect (n.on);
        }

        beginTest (L"instrumentos embutidos de verdade: Sons Backbeat por parte e Bateria Backbeat no kit");
        {
            FakeDevice device { rate, block };
            AudioEngine engine;
            engine.audioDeviceAboutToStart (&device);
            auto& practice = engine.getPractice();
            practice.load (std::make_shared<const std::vector<BandEvent>> (std::vector<BandEvent> {
                               ev (0.05, 60, true, 0), ev (0.1, 36, true, 1), ev (0.3, 60, false, 0) }),
                           { "organ", {} }, { false, true }, "808");
            practice.setBandOn (true);
            practice.start (0.0, 0.0, 1.0);
            juce::AudioBuffer<float> out (2, block);
            float peak = 0.0f;
            for (int b = 0; b < 40; ++b)
            {
                out.clear();
                engine.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, block, {});
                peak = juce::jmax (peak, out.getMagnitude (0, 0, block));
            }
            expect (peak > 0.01f, "a banda soa pelos embutidos");
            engine.audioDeviceStopped();
        }
    }
};

static PracticeEngineTests practiceEngineTests;

} // namespace bb::testing
