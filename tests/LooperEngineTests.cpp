// Motor do looper na thread de áudio: relógio, reprodução dos buffers publicados, mudo com rampa, aparar sem
// pulo, fila de gravação com a origem do slot e metrônomo seguindo o looper.

#include "engine/AudioEngine.h"
#include "engine/LooperEngine.h"
#include "TestHelpers.h"

#include <cmath>
#include <memory>
#include <vector>

namespace bb::testing
{

namespace
{
    constexpr double rate = 48000.0;
    constexpr int block = 256;
    constexpr int fade = 480;   // 10 ms a 48 kHz: rampas e crossfade

    struct LooperRig
    {
        LooperRig()  { engine.setOutputLimiterOn (false); engine.audioDeviceAboutToStart (&device); out.setSize (2, block); }
        ~LooperRig() { engine.audioDeviceStopped(); }

        LooperEngine& looper() { return engine.getLooper(); }

        // Roda blocos; com `withInput`, o canal de entrada 1 recebe inputValue(posição global).
        void run (int blocks, bool withInput = false)
        {
            std::vector<float> in ((size_t) block);
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < block; ++i)
                    in[(size_t) i] = inputValue (rendered + i);
                const float* inputs[] = { in.data() };
                out.clear();
                engine.audioDeviceIOCallbackWithContext (withInput ? inputs : nullptr, withInput ? 1 : 0,
                                                         out.getArrayOfWritePointers(), 2, block, {});
                outL.insert (outL.end(), out.getReadPointer (0), out.getReadPointer (0) + block);
                outR.insert (outR.end(), out.getReadPointer (1), out.getReadPointer (1) + block);
                rendered += block;
            }
        }

        static float inputValue (int pos) { return float ((pos % 1000) + 1) * 1.0e-4f; }

        FakeDevice device { rate, block };
        AudioEngine engine;
        juce::AudioBuffer<float> out;
        std::vector<float> outL, outR;
        int rendered = 0;
    };

    // Seno de período `length` (passo natural máx. 0,8 * 2pi / 400 = 0,013 por amostra).
    std::shared_ptr<juce::AudioBuffer<float>> sine (int length, float amplitude = 0.8f)
    {
        auto b = std::make_shared<juce::AudioBuffer<float>> (1, length);
        for (int i = 0; i < length; ++i)
            b->setSample (0, i, amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * i / length));
        return b;
    }

    float maxJump (const std::vector<float>& v, int from, int to)
    {
        float m = 0.0f;
        for (int i = juce::jmax (1, from); i < to; ++i)
            m = juce::jmax (m, std::abs (v[(size_t) i] - v[(size_t) i - 1]));
        return m;
    }

    // Instrumento falso: saída constante 0,25 nos dois canais.
    class ConstantPlugin final : public juce::AudioPluginInstance
    {
    public:
        ConstantPlugin() : juce::AudioPluginInstance (BusesProperties().withOutput ("Saida", juce::AudioChannelSet::stereo(), true)) {}
        void fillInPluginDescription (juce::PluginDescription& d) const override { d.name = "Constante"; d.isInstrument = true; }
        const juce::String getName() const override { return "Constante"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            for (int c = 0; c < buffer.getNumChannels(); ++c)
                juce::FloatVectorOperations::fill (buffer.getWritePointer (c), 0.25f, buffer.getNumSamples());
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
    };

    std::shared_ptr<juce::AudioBuffer<float>> ramp (int length, float step, float offset = 0.0f)
    {
        auto b = std::make_shared<juce::AudioBuffer<float>> (1, length);
        for (int i = 0; i < length; ++i)
            b->setSample (0, i, offset + step * float (i));
        return b;
    }
}

class LooperEngineTests final : public juce::UnitTest
{
public:
    LooperEngineTests() : juce::UnitTest ("LooperEngine", "Backbeat") {}

    void runTest() override
    {
        beginTest (L"buffer publicado toca na fase certa depois de requestPlay");
        {
            LooperRig rig;
            auto buf = ramp (400, 1.0e-3f, 0.1f);
            rig.looper().publish (0, buf, 400);
            rig.run (2);
            expectEquals (rig.outL[100], 0.0f, "parado não toca");
            expect (! rig.looper().isPlaying());

            rig.looper().requestPlay (1000);
            rig.run (4);
            expect (rig.looper().isPlaying());
            bool ok = true;
            for (int k = fade; k < 4 * block; ++k)   // depois da subida de 10 ms
            {
                const float want = buf->getSample (0, (1000 + k) % 400);
                ok = ok && std::abs (rig.outL[(size_t) (2 * block + k)] - want) < 1.0e-6f
                        && std::abs (rig.outR[(size_t) (2 * block + k)] - want) < 1.0e-6f;
            }
            expect (ok, "mix[(clock - anchor) mod len], mono nos dois lados");
            expectEquals (rig.looper().clock(), LooperEngine::Pos (1000 + 4 * block));

            rig.looper().requestStop();
            rig.run (3);   // desce em 480 amostras (2 blocos) e congela
            expect (! rig.looper().isPlaying());
            expectEquals (rig.looper().clock(), LooperEngine::Pos (1000 + 6 * block), "relógio para depois da descida");
            expectEquals (rig.outL.back(), 0.0f);

            rig.looper().requestPlay();   // -1 = continua de onde parou
            rig.run (3);
            expectEquals (rig.looper().clock(), LooperEngine::Pos (1000 + 9 * block));
            expectWithinAbsoluteError (rig.outL.back(), buf->getSample (0, (1000 + 9 * block - 1) % 400), 1.0e-6f);
        }

        beginTest (L"dois loops (400 e 800) alinhados pela mesma âncora");
        {
            LooperRig rig;
            auto a = ramp (400, 1.0e-3f);
            auto b = ramp (800, 1.0e-6f, 0.5f);
            rig.looper().publish (0, a, 400);
            rig.looper().publish (1, b, 800);
            rig.looper().shiftAnchor (100);
            rig.looper().requestPlay (0);
            rig.run (8);
            bool ok = true;
            for (int k = fade; k < 8 * block; ++k)
            {
                const auto pa = looper::phase (k, 100, 400), pb = looper::phase (k, 100, 800);
                const float want = a->getSample (0, (int) pa) + b->getSample (0, (int) pb);
                ok = ok && std::abs (rig.outL[(size_t) k] - want) < 1.0e-5f;
            }
            expect (ok);
        }

        beginTest (L"mudo leva ~10 ms a zerar, sem salto");
        {
            LooperRig rig;
            auto one = std::make_shared<juce::AudioBuffer<float>> (2, 400);
            for (int c = 0; c < 2; ++c)
                juce::FloatVectorOperations::fill (one->getWritePointer (c), 1.0f, 400);
            rig.looper().publish (0, one, 400);
            rig.looper().setLoopGain (0, 0.9f);
            rig.looper().requestPlay (0);
            rig.run (4);
            expectWithinAbsoluteError (rig.outL.back(), 0.9f, 1.0e-6f);

            const int muteAt = rig.rendered;
            rig.looper().setLoopMute (0, true);
            rig.run (8);
            float maxJump = 0.0f;
            int zeroAt = -1;
            for (int i = muteAt - 10; i < rig.rendered; ++i)
            {
                maxJump = juce::jmax (maxJump, std::abs (rig.outL[(size_t) i] - rig.outL[(size_t) i - 1]));
                if (zeroAt < 0 && rig.outL[(size_t) i] == 0.0f)
                    zeroAt = i;
            }
            expect (maxJump <= 0.05f, "salto " + juce::String (maxJump));
            const double ms = (zeroAt - muteAt) * 1000.0 / rate;
            expect (ms > 7.0 && ms < 11.0, "zerou em " + juce::String (ms) + " ms");
            expectEquals (rig.outL.back(), 0.0f);

            rig.looper().setLoopMute (0, false);   // volta com rampa também
            rig.run (1);
            expect (rig.outL[(size_t) rig.rendered - block] < 0.01f);
            rig.run (4);
            expectWithinAbsoluteError (rig.outL.back(), 0.9f, 1.0e-6f);
        }

        beginTest (L"aparar (buffers recortados + shiftAnchor no mesmo bloco) mantém a amostra contínua");
        {
            LooperRig rig;
            auto old = ramp (2000, 1.0e-4f);
            rig.looper().publish (0, old, 2000);
            rig.looper().requestPlay (0);
            rig.run (5);   // relógio em 1280

            constexpr int start = 1200, len = 600;   // região [1200, 1800) contém a fase atual e o crossfade
            auto cropped = std::make_shared<juce::AudioBuffer<float>> (looper::rotateCrop (*old, start, len));
            rig.looper().beginUpdate();
            rig.looper().publish (0, cropped, len);
            rig.looper().shiftAnchor (start);
            rig.looper().endUpdate();
            expectEquals (rig.looper().anchor(), LooperEngine::Pos (start));
            rig.run (4);

            const int c0 = 5 * block;
            expectWithinAbsoluteError (rig.outL[(size_t) c0] - rig.outL[(size_t) c0 - 1], 1.0e-4f, 1.0e-6f);
            bool ok = true;
            for (int k = c0; k < rig.rendered; ++k)
                ok = ok && std::abs (rig.outL[(size_t) k] - old->getSample (0, start + (int) looper::phase (k, start, len))) < 1.0e-6f;
            expect (ok, "toca a região recortada na mesma fase");
        }

        beginTest (L"buffer antigo só é solto depois que a thread de áudio confirma");
        {
            LooperRig rig;
            auto first = ramp (400, 1.0e-3f);
            std::weak_ptr<juce::AudioBuffer<float>> weak = first;
            rig.looper().publish (0, std::move (first), 400);
            rig.looper().requestPlay (0);
            rig.run (1);
            rig.looper().publish (0, ramp (400, 2.0e-3f), 400);
            rig.looper().releaseRetired();
            expect (! weak.expired(), "a thread de áudio ainda pode estar usando");
            rig.run (1);
            rig.looper().releaseRetired();
            expect (! weak.expired(), "crossfade em andamento: o antigo ainda toca");
            rig.run (1);   // crossfade de 480 amostras acabou neste bloco
            rig.looper().releaseRetired();
            expect (weak.expired(), "confirmado: solto na thread de mensagens");
            expectWithinAbsoluteError (rig.outL.back(), 2.0e-3f * float ((3 * block - 1) % 400), 1.0e-6f);
        }

        beginTest (L"tocando: publicar num loop vazio, trocar e remover sem estalo");
        {
            LooperRig rig;
            auto a = sine (400);
            auto inverted = std::make_shared<juce::AudioBuffer<float>> (*a);
            inverted->applyGain (-1.0f);   // difere na fase atual
            std::weak_ptr<juce::AudioBuffer<float>> weakInverted = inverted;
            rig.looper().requestPlay (0);
            rig.run (2);

            int at = rig.rendered;
            rig.looper().publish (0, a, 400);
            rig.run (4);
            expect (maxJump (rig.outL, at, rig.rendered) <= 0.05f, "entrar: " + juce::String (maxJump (rig.outL, at, rig.rendered)));
            expectWithinAbsoluteError (rig.outL.back(), a->getSample (0, (rig.rendered - 1) % 400), 1.0e-6f);

            at = rig.rendered;
            rig.looper().publish (0, std::move (inverted), 400);
            rig.run (4);
            expect (maxJump (rig.outL, at, rig.rendered) <= 0.05f, "trocar: " + juce::String (maxJump (rig.outL, at, rig.rendered)));
            expectWithinAbsoluteError (rig.outL.back(), -a->getSample (0, (rig.rendered - 1) % 400), 1.0e-6f);

            at = rig.rendered;
            rig.looper().publish (0, nullptr, 0);
            rig.run (4);
            expect (maxJump (rig.outL, at, rig.rendered) <= 0.05f, "remover: " + juce::String (maxJump (rig.outL, at, rig.rendered)));
            expectEquals (rig.outL.back(), 0.0f);
            rig.looper().releaseRetired();
            expect (weakInverted.expired(), "removido e solto depois do crossfade");
        }

        beginTest (L"parar desce e tocar sobe sem estalo");
        {
            LooperRig rig;
            rig.looper().publish (0, sine (400), 400);
            rig.looper().requestPlay (0);
            rig.run (4);
            expect (maxJump (rig.outL, 1, rig.rendered) <= 0.05f, "início");

            int at = rig.rendered;
            rig.looper().requestStop();
            rig.run (3);
            expect (maxJump (rig.outL, at, rig.rendered) <= 0.05f, "parar");
            float tail = 0.0f;
            for (int i = at + fade / 2; i < at + fade; ++i)
                tail = juce::jmax (tail, std::abs (rig.outL[(size_t) i]));
            expect (tail > 0.05f && tail < 0.5f, "ainda descendo na metade dos 10 ms");
            expectEquals (rig.outL[(size_t) at + fade + 1], 0.0f);
            const auto frozen = rig.looper().clock();
            rig.run (2);
            expectEquals (rig.looper().clock(), frozen, "relógio congelado");

            at = rig.rendered;
            rig.looper().requestPlay();
            rig.run (3);
            expect (maxJump (rig.outL, at, rig.rendered) <= 0.05f, "voltar");
            expect (rig.looper().isPlaying());
        }

        beginTest (L"rampa de 10 ms qualquer que seja o salto; ganhos limitados");
        {
            LooperRig rig;
            auto one = std::make_shared<juce::AudioBuffer<float>> (1, 400);
            juce::FloatVectorOperations::fill (one->getWritePointer (0), 1.0f, 400);
            rig.looper().publish (0, one, 400);
            rig.looper().setLoopGain (0, 0.9f);
            rig.looper().requestPlay (0);
            rig.run (4);

            const int at = rig.rendered;
            rig.looper().setLoopGain (0, 0.45f);
            rig.run (3);
            expectWithinAbsoluteError (rig.outL[(size_t) at + fade / 2 - 1], 0.675f, 0.005f);
            expectWithinAbsoluteError (rig.outL[(size_t) at + fade + 10], 0.45f, 1.0e-5f);

            rig.looper().setLoopGain (0, 5.0f);
            rig.run (3);
            expectWithinAbsoluteError (rig.outL.back(), LooperEngine::maxLoopGain, 1.0e-5f);
            rig.looper().setMasterGain (100.0f);
            rig.run (3);
            expectWithinAbsoluteError (rig.outL.back(), LooperEngine::maxLoopGain * LooperEngine::maxMasterGain, 1.0e-4f);
            rig.looper().setLoopGain (0, -1.0f);
            rig.run (3);
            expectEquals (rig.outL.back(), 0.0f);
        }

        beginTest (L"fila de gravação: entrada do canal de instrumento de origem com o relógio certo");
        {
            LooperRig rig;
            rig.engine.setInstrumentInput (2, { tl::SourceKind::input, 0, -1, -1 });   // mono, sem "ouvir"
            rig.looper().setRecordSource (2, 100);
            rig.run (2, true);
            juce::AudioBuffer<float> chunk;
            LooperEngine::Chunk info;
            expect (! rig.looper().popRecorded (chunk, info), "sem setRecording: nada na fila");

            rig.looper().requestPlay (500);
            rig.looper().setRecording (true);
            const int firstPos = rig.rendered;
            rig.run (6, true);
            rig.looper().setRecording (false);
            rig.run (2, true);

            int total = 0, chunks = 0;
            bool samplesOk = true, clocksOk = true;
            while (rig.looper().popRecorded (chunk, info))
            {
                clocksOk = clocksOk && info.clock == 500 - 100 + total && info.numChannels == 2
                                    && chunk.getNumChannels() == 2 && chunk.getNumSamples() == info.numSamples;
                for (int i = 0; i < info.numSamples; ++i)
                {
                    const float want = LooperRig::inputValue (firstPos + total + i);
                    samplesOk = samplesOk && chunk.getSample (0, i) == want && chunk.getSample (1, i) == want;
                }
                total += info.numSamples;
                ++chunks;
            }
            expectEquals (chunks, 6);
            expectEquals (total, 6 * block, "tamanho total = renderizado gravando");
            expect (clocksOk, "clock = relógio do bloco - descarte da origem");
            expect (samplesOk, "sinal da entrada do canal, mono nos dois canais");
            expectEquals ((int) rig.looper().getRecordDropped(), 0);
            expectEquals (rig.outL[(size_t) firstPos + 10], 0.0f, "origem sem \"ouvir\" não soa");
        }

        beginTest (L"fila de gravação: origem indisponível grava silêncio");
        {
            LooperRig rig;
            rig.engine.setInstrumentInput (0, { tl::SourceKind::input, 5, -1, -1 });   // canal que não existe
            rig.looper().setRecordSource (0);
            rig.looper().setRecording (true);
            rig.looper().requestPlay (0);   // só um relógio andando enfileira
            rig.run (2, true);
            juce::AudioBuffer<float> chunk;
            LooperEngine::Chunk info;
            int total = 0;
            float peak = 1.0f;
            while (rig.looper().popRecorded (chunk, info))
            {
                total += info.numSamples;
                peak = chunk.getMagnitude (0, info.numSamples);
                expect (info.clock >= 0);
            }
            expectEquals (total, 2 * block);
            expectEquals (peak, 0.0f);
        }

        beginTest (L"fila de gravação: instrumento sem ouvir nem armar ainda grava, depois dos efeitos e antes do volume");
        {
            LooperRig rig;
            rig.engine.setInstrumentPlugin (1, std::make_unique<ConstantPlugin>());
            rig.engine.setInstrumentEffect (1, 0, std::make_unique<testing::GainDelayEffect> (2.0f, 0));   // 0,25 × 2
            rig.engine.setInstrumentInput (1, { tl::SourceKind::instrument });
            rig.engine.setInstrumentGain (1, 0.1f);
            rig.looper().setRecordSource (1);
            rig.looper().setRecording (true);
            rig.looper().requestPlay (0);
            rig.run (3);
            juce::AudioBuffer<float> chunk;
            LooperEngine::Chunk info;
            int total = 0;
            bool ok = true;
            while (rig.looper().popRecorded (chunk, info))
            {
                for (int i = 0; i < info.numSamples; ++i)
                    ok = ok && chunk.getSample (0, i) == 0.5f && chunk.getSample (1, i) == 0.5f;
                total += info.numSamples;
            }
            expectEquals (total, 3 * block);
            expect (ok, "saída do instrumento depois do efeito na fila (volume não conta)");
            expectEquals (rig.outL.back(), 0.0f, "sem ouvir: não soa");
        }

        beginTest (L"metrônomo segue o relógio do looper com a timeline parada");
        {
            LooperRig rig;
            rig.engine.setTempo (120.0);   // 24000 amostras por tempo
            rig.engine.setMetronomeOn (true);
            rig.looper().shiftAnchor (500);
            rig.looper().requestPlay (1000);   // relógio - âncora = 500: próximo tempo em 23500
            rig.run (100);
            int first = -1;
            for (int i = 0; i < (int) rig.outL.size() && first < 0; ++i)
                if (std::abs (rig.outL[(size_t) i]) > 1.0e-5f)
                    first = i - 1;   // o clique começa em zero (seno)
            expectEquals (first, 23500);
            expectEquals (rig.engine.getMetronomeBeat(), std::int64_t (1), "tempo 1 = um tempo depois da âncora");
        }

        beginTest (L"fila de gravação: parado não enfileira (relógio velho); ao tocar o bloco sai com o relógio novo");
        {
            LooperRig rig;
            rig.engine.setInstrumentInput (0, { tl::SourceKind::input, 0, -1, -1 });
            rig.looper().setRecordSource (0, 0);
            rig.looper().setRecording (true);
            rig.run (4, true);
            juce::AudioBuffer<float> chunk;
            LooperEngine::Chunk info;
            expect (! rig.looper().popRecorded (chunk, info), "looper parado: nada na fila");
            rig.looper().requestPlay (1000);
            rig.run (1, true);
            expect (rig.looper().popRecorded (chunk, info));
            expectEquals (info.clock, LooperEngine::Pos (1000));
        }

        beginTest (L"contagem do looper clica também com a timeline tocando (metrônomo desligado)");
        {
            LooperRig rig;
            expect (rig.engine.requestPlayFrom (0));
            rig.run (2);   // aplica o pedido
            expect (rig.engine.getTransportState() == TransportState::playing);
            rig.engine.setTempo (120.0);
            rig.looper().requestPlay (0);
            rig.looper().setCountInEnd (96000);
            rig.run (400);
            float peak = 0.0f;
            for (const float v : rig.outL)
                peak = juce::jmax (peak, std::abs (v));
            expect (peak > 0.05f, "clique da contagem");
        }
    }
};

static LooperEngineTests looperEngineTests;

} // namespace bb::testing
