#include "engine/AudioEngine.h"
#include "engine/InstrumentRack.h"
#include "instruments/BuiltinEffects.h"
#include "util/BuiltinIds.h"

#include <cmath>

namespace bb
{

using namespace inst;

class BuiltinEffectTests final : public juce::UnitTest
{
public:
    BuiltinEffectTests() : juce::UnitTest ("Efeitos embutidos", "Backbeat") {}

    static constexpr double rate = 48000.0;

    static int param (const BuiltinEffect& e, const char* id)
    {
        for (int i = 0; i < (int) e.getParams().size(); ++i)
            if (juce::String (e.getParams()[(size_t) i].id) == id)
                return i;
        jassertfalse;
        return 0;
    }

    static juce::AudioBuffer<float> sine (double hz, float level, int n)
    {
        juce::AudioBuffer<float> b (2, n);
        for (int i = 0; i < n; ++i)
            for (int ch = 0; ch < 2; ++ch)
                b.setSample (ch, i, level * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / rate));
        return b;
    }

    static void run (BuiltinEffect& e, juce::AudioBuffer<float>& b)
    {
        juce::MidiBuffer midi;
        for (int at = 0; at < b.getNumSamples(); at += 256)
        {
            const int n = juce::jmin (256, b.getNumSamples() - at);
            juce::AudioBuffer<float> part (b.getArrayOfWritePointers(), 2, at, n);
            e.processBlock (part, midi);
        }
    }

    // Ganho (dB) de um seno, medido na segunda metade.
    static double gainDb (BuiltinEffect& e, double hz, float level = 0.1f)
    {
        e.prepareToPlay (rate, 256);
        auto b = sine (hz, level, 48000);
        run (e, b);
        return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 24000, 24000) / (level / std::sqrt (2.0f)));
    }

    void runTest() override
    {
        beginTest ("Todos: criam pelo caminho, estado vai e volta, ajuste invalido fica na faixa");
        for (const char* path : builtin::effects)
        {
            juce::String error;
            auto plugin = createBuiltin (path, error);
            auto* e = dynamic_cast<BuiltinEffect*> (plugin.get());
            expect (e != nullptr, path);
            if (e == nullptr)
                continue;
            expect (isBuiltinPath (path) && builtinDisplayName (path) == e->getName());
            juce::PluginDescription d;
            e->fillInPluginDescription (d);
            expect (! d.isInstrument);
            for (int i = 0; i < (int) e->getParams().size(); ++i)
            {
                e->setValue (i, 1.0e9f);
                expectEquals (e->getValue (i), e->getParams()[(size_t) i].max);
            }
            juce::MemoryBlock state;
            e->getStateInformation (state);
            auto other = createBuiltinEffect (path);
            other->setStateInformation (state.getData(), (int) state.getSize());
            for (int i = 0; i < (int) e->getParams().size(); ++i)
                expectWithinAbsoluteError (other->getValue (i), e->getValue (i), 0.001f);

            // Ajustes no máximo com sinal cheio: nada de NaN nem de explosão.
            other->prepareToPlay (rate, 256);
            auto b = sine (220.0, 1.0f, 96000);
            run (*other, b);
            const float peak = b.getMagnitude (0, b.getNumSamples());
            expect (std::isfinite (peak) && peak < 40.0f, juce::String (path) + " pico " + juce::String (peak));
        }

        beginTest ("EQ: plano e identico; grave, medio, agudo e corte mexem so na faixa deles");
        {
            auto eq = createBuiltinEffect (builtin::eq);
            eq->prepareToPlay (rate, 256);
            auto b = sine (300.0, 0.5f, 4800);
            const auto before = b;
            run (*eq, b);
            bool same = true;
            for (int i = 0; i < b.getNumSamples(); ++i)
                same = same && b.getSample (0, i) == before.getSample (0, i);
            expect (same);

            eq->setValue (param (*eq, "grave"), 12.0f);
            expectWithinAbsoluteError (gainDb (*eq, 40.0), 12.0, 1.0);
            expectWithinAbsoluteError (gainDb (*eq, 5000.0), 0.0, 0.3);
            eq->setValue (param (*eq, "grave"), 0.0f);
            eq->setValue (param (*eq, "medio"), -12.0f);
            expectWithinAbsoluteError (gainDb (*eq, 1000.0), -12.0, 0.3);
            expectWithinAbsoluteError (gainDb (*eq, 40.0), 0.0, 0.3);
            eq->setValue (param (*eq, "medio"), 0.0f);
            eq->setValue (param (*eq, "agudo"), 9.0f);
            expectWithinAbsoluteError (gainDb (*eq, 16000.0), 9.0, 1.0);
            eq->setValue (param (*eq, "agudo"), 0.0f);
            eq->setValue (param (*eq, "corte"), 200.0f);
            expect (gainDb (*eq, 50.0) < -20.0);
            expectWithinAbsoluteError (gainDb (*eq, 2000.0), 0.0, 0.3);
        }

        beginTest ("Compressor: abaixo do limiar nao mexe; acima segue a proporcao; ganho soma");
        {
            auto c = createBuiltinEffect (builtin::compressor);
            c->setValue (param (*c, "limiar"), -20.0f);
            c->setValue (param (*c, "proporcao"), 4.0f);
            c->setValue (param (*c, "ataque"), 0.1f);
            c->setValue (param (*c, "soltura"), 1000.0f);
            expectWithinAbsoluteError (gainDb (*c, 1000.0, 0.03f), 0.0, 0.05);
            expectWithinAbsoluteError (gainDb (*c, 1000.0, 1.0f), -15.0, 1.0);   // 20 dB acima, 4:1
            expect (dynamic_cast<CompressorMeter&> (*c).takeReductionDb() > 14.0f);
            c->setValue (param (*c, "ganho"), 6.0f);
            expectWithinAbsoluteError (gainDb (*c, 1000.0, 0.03f), 6.0, 0.05);
        }

        beginTest ("Reverb: mistura 0 identico; com mistura sobra cauda depois do som");
        {
            auto r = createBuiltinEffect (builtin::reverb);
            for (const float mix : { 0.0f, 50.0f })
            {
                r->setValue (param (*r, "mistura"), mix);
                r->prepareToPlay (rate, 256);
                auto b = sine (440.0, 0.5f, 48000);
                b.clear (4800, 43200);
                run (*r, b);
                const float tail = b.getRMSLevel (0, 9600, 9600);
                expect (mix > 0.0f ? tail > 0.001f : tail == 0.0f, "cauda " + juce::String (tail));
            }
        }

        beginTest ("Delay: eco no tempo certo (livre e no andamento) e repeticoes caindo");
        {
            auto d = createBuiltinEffect (builtin::delay);
            d->setValue (param (*d, "mistura"), 100.0f);
            d->setValue (param (*d, "repeticoes"), 50.0f);
            const auto peakAt = [&] (juce::AudioBuffer<float>& b, int from, int n) { return b.getMagnitude (0, from, n); };
            for (const bool synced : { false, true })
            {
                d->setValue (param (*d, "sincronia"), synced ? 3.0f : 0.0f);   // 1/8 a 120 BPM = 250 ms
                d->setValue (param (*d, "tempo"), 100.0f);
                const int len = synced ? 12000 : 4800;
                d->prepareToPlay (rate, 256);
                juce::AudioBuffer<float> b (2, 48000);
                b.clear();
                b.setSample (0, 0, 1.0f);
                run (*d, b);
                expectEquals (b.getSample (0, 0), 1.0f);
                expectEquals (peakAt (b, 1, len - 4), 0.0f);
                expect (peakAt (b, len - 2, 5) > 0.9f, "eco 1");
                const float second = peakAt (b, 2 * len - 10, 40);
                expect (second > 0.05f && second < 0.6f, "eco 2: " + juce::String (second));
            }
        }

        beginTest ("Afinador: passa direto e acha as cordas do violao e do baixo com erro < 3 cents");
        {
            auto t = createBuiltinEffect (builtin::afinador);
            for (const double hz : { 41.2, 82.41, 110.0, 146.83, 196.0, 246.94, 329.63, 660.0 })
            {
                t->prepareToPlay (rate, 256);
                // Corda: fundamental fraca e harmônicos fortes (o que confunde detectores ingênuos).
                juce::AudioBuffer<float> b (2, 24000);
                for (int i = 0; i < b.getNumSamples(); ++i)
                {
                    const double w = juce::MathConstants<double>::twoPi * hz * i / rate;
                    const float s = (float) (0.05 * std::sin (w) + 0.08 * std::sin (2 * w + 0.4) + 0.04 * std::sin (3 * w + 1.0));
                    b.setSample (0, i, s);
                    b.setSample (1, i, s);
                }
                const auto before = b;
                run (*t, b);
                expectEquals (b.getSample (0, 12345), before.getSample (0, 12345));
                const double found = dynamic_cast<PitchSource&> (*t).readPitch();
                const double cents = found > 0 ? 1200.0 * std::log2 (found / hz) : 9999.0;
                expect (std::abs (cents) < 3.0, juce::String (hz) + " Hz: " + juce::String (cents, 2) + " cents");
            }
            t->prepareToPlay (rate, 256);
            expectEquals (dynamic_cast<PitchSource&> (*t).readPitch(), 0.0);
        }
    }
};

static BuiltinEffectTests builtinEffectTests;

} // namespace bb
