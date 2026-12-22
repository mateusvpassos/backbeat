#include <juce_audio_basics/juce_audio_basics.h>

#include "engine/AudioEngine.h"
#include "engine/OutputLimiter.h"
#include "TestHelpers.h"

#include <limits>

namespace bb
{

class OutputLimiterTests final : public juce::UnitTest
{
public:
    OutputLimiterTests() : juce::UnitTest ("Limitador da saida", "Backbeat") {}

    void runTest() override
    {
        constexpr double rate = 48000.0;
        const auto sine = [] (std::vector<float>& v, double hz, float level)
        {
            for (size_t i = 0; i < v.size(); ++i)
                v[i] = level * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (double) i / rate);
        };

        beginTest ("Abaixo do teto o sinal sai identico");
        {
            OutputLimiter lim;
            lim.prepare (rate);
            std::vector<float> l (4800), r;
            sine (l, 220.0, 0.88f);
            r = l;
            const auto before = l;
            expectEquals (lim.process (l.data(), r.data(), (int) l.size()), 1.0f);
            expect (l == before && r == before);
        }

        beginTest ("Batida +18 dB nunca passa do teto e o ganho volta");
        {
            OutputLimiter lim;
            lim.prepare (rate);
            std::vector<float> l (48000 * 2, 0.0f), r;
            juce::Random rnd (7);
            for (int i = 0; i < 9600; ++i)   // ataque instantaneo, como uma caixa
                l[(size_t) i] = 8.0f * (rnd.nextFloat() * 2.0f - 1.0f) * std::exp (-(float) i / 1500.0f);
            for (size_t i = 60000; i < l.size(); ++i)
                l[i] = 0.1f;
            r = l;
            const float lowest = lim.process (l.data(), r.data(), (int) l.size());
            expect (lowest < 0.2f);
            float peak = 0.0f;
            for (const float s : l)
                peak = juce::jmax (peak, std::abs (s));
            expect (peak <= OutputLimiter::ceiling + 1.0e-5f, "pico " + juce::String (peak));
            expectWithinAbsoluteError (l.back(), 0.1f, 0.0005f);
        }

        beginTest ("Grave continuo de 50 Hz limita sem deformar a onda");
        {
            OutputLimiter lim;
            lim.prepare (rate);
            std::vector<float> l (48000), r;
            sine (l, 50.0, 3.0f);
            const auto in = l;
            r = l;
            lim.process (l.data(), r.data(), (int) l.size());
            // Passado o primeiro ciclo o ganho e constante: a saida e a entrada em outra escala.
            const float g = OutputLimiter::ceiling / 3.0f;
            float worst = 0.0f;
            for (size_t i = 24000; i < l.size(); ++i)
                worst = juce::jmax (worst, std::abs (l[i] - in[i] * g));
            expect (worst < 0.01f, "erro " + juce::String (worst));
        }

        beginTest ("Estereo ligado e valor invalido vira silencio");
        {
            OutputLimiter lim;
            lim.prepare (rate);
            std::vector<float> l { 2.0f, 0.2f, std::numeric_limits<float>::infinity(), 0.2f };
            std::vector<float> r { 0.5f, 0.2f, 0.2f, std::numeric_limits<float>::quiet_NaN() };
            lim.process (l.data(), r.data(), 4);
            expectWithinAbsoluteError (l[0] / r[0], 4.0f, 0.001f);
            expectEquals (l[2], 0.0f);
            expectEquals (r[3], 0.0f);
        }

        beginTest ("Motor: volume master em +24 dB aumenta a saida sem passar do teto");
        {
            AudioEngine engine;
            testing::FakeDevice device (rate, 256);
            engine.audioDeviceAboutToStart (&device);
            engine.setMetronomeOn (true);
            const auto run = [&]
            {
                std::vector<float> a (256), b (256);
                float* outs[] { a.data(), b.data() };
                float peak = 0.0f;
                for (int i = 0; i < 400; ++i)
                {
                    engine.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 256, {});
                    for (const float s : a)
                        peak = juce::jmax (peak, std::abs (s));
                }
                return peak;
            };
            engine.setMasterGain (0.1f);
            const float low = run();
            expect (low > 0.0f && low < 0.2f, "pico " + juce::String (low));
            expect (! engine.takeMasterClip());
            engine.setMasterGain (juce::Decibels::decibelsToGain (24.0f));
            const float high = run();
            expect (high > 0.8f && high <= OutputLimiter::ceiling + 1.0e-5f, "pico " + juce::String (high));
            expect (engine.takeMasterClip());
            engine.audioDeviceStopped();
        }
    }
};

static OutputLimiterTests outputLimiterTests;

} // namespace bb
