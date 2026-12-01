#include <juce_audio_basics/juce_audio_basics.h>

#include "looper/LooperMath.h"

#include <vector>

namespace bb::testing
{

class LooperMathTests final : public juce::UnitTest
{
public:
    LooperMathTests() : juce::UnitTest ("LooperMath", "Backbeat") {}

    void runTest() override
    {
        using namespace bb::looper;

        beginTest (L"voltas: nextBoundary e phase");
        expectEquals (nextBoundary (1000, 0, 400), Pos (1200));
        expectEquals (nextBoundary (1200, 0, 400), Pos (1200));
        expectEquals (nextBoundary (1201, 0, 400), Pos (1600));
        expectEquals (nextBoundary (-50, 0, 400), Pos (0));
        expectEquals (nextBoundary (1000, 100, 400), Pos (1300));
        expectEquals (phase (-10, 0, 400), Pos (390));
        expectEquals (phase (810, 0, 400), Pos (10));
        expectEquals (phase (810, 100, 400), Pos (310));
        expectEquals (phase (5, 100, 400), Pos (305));
        expectEquals (nextBoundary (1000, 100, 0), Pos (100), "tamanho 0: a âncora");
        expectEquals (nextBoundary (1000, 100, -400), Pos (100), "tamanho negativo: a âncora");
        expectEquals (phase (810, 0, 0), Pos (0));
        expectEquals (phase (810, 0, -400), Pos (0));

        beginTest (L"fechar o primeiro loop");
        expectEquals (closeFirstLength (130000, true, 120.0, 4, 48000.0), Pos (96000));
        expectEquals (closeFirstLength (150000, true, 120.0, 4, 48000.0), Pos (192000));
        expectEquals (closeFirstLength (10000, true, 120.0, 4, 48000.0), Pos (96000));
        expectEquals (closeFirstLength (5000, false, 120.0, 4, 48000.0), Pos (12000));
        expectEquals (closeFirstLength (50000, false, 120.0, 4, 48000.0), Pos (50000));
        expectEquals (closeFirstLength (50000, true, 0.0, 4, 48000.0), Pos (50000), "BPM 0: livre");
        expectEquals (closeFirstLength (5000, true, -120.0, 4, 48000.0), Pos (12000), "BPM negativo: livre");
        expectEquals (closeFirstLength (130000, true, 120.0, 0, 48000.0), Pos (120000), "compasso 0 vira 1 tempo");
        expectEquals (closeFirstLength (5000, true, 120.0, 4, 0.0), Pos (5000), "taxa 0: o gravado");
        expectEquals (closeFirstLength (0, false, 120.0, 4, -1.0), Pos (1));

        beginTest (L"encaixar o tamanho ao aparar");
        expectEquals (snapTrimLength (30000, true, 120.0, 48000.0), Pos (24000));
        expectEquals (snapTrimLength (100, true, 120.0, 48000.0), Pos (24000));
        expectEquals (snapTrimLength (59000, true, 120.0, 48000.0), Pos (48000));
        expectEquals (snapTrimLength (1000, false, 120.0, 48000.0), Pos (4800));
        expectEquals (snapTrimLength (30000, false, 120.0, 48000.0), Pos (30000));
        expectEquals (snapTrimLength (1000, true, 0.0, 48000.0), Pos (4800), "BPM 0: livre");
        expectEquals (snapTrimLength (1000, true, 120.0, 0.0), Pos (1000), "taxa 0: o pedido");
        expectEquals (snapTrimLength (0, false, 120.0, -48000.0), Pos (1));

        beginTest (L"wrapLayer: take maior que o layer soma o excedente no começo");
        {
            juce::AudioBuffer<float> layer (1, 4), take (1, 6);
            layer.clear();
            for (int i = 0; i < 6; ++i) take.setSample (0, i, float (i + 1));
            wrapLayer (layer, take, 0, false);
            expectEquals (layer.getSample (0, 0), 1.0f + 5.0f);
            expectEquals (layer.getSample (0, 1), 2.0f + 6.0f);
            expectEquals (layer.getSample (0, 2), 3.0f);
            expectEquals (layer.getSample (0, 3), 4.0f);

            layer.clear();
            wrapLayer (layer, take, 3, false);   // começa na amostra 3 e dá a volta
            expectEquals (layer.getSample (0, 3), 1.0f + 5.0f);
            expectEquals (layer.getSample (0, 0), 2.0f + 6.0f);
            wrapLayer (layer, take, -1, false);  // offset negativo = mesmo que 3
            expectEquals (layer.getSample (0, 3), 2.0f * (1.0f + 5.0f));
        }

        beginTest (L"wrapLayer: fade nas pontas");
        {
            juce::AudioBuffer<float> layer (2, 4000), take (2, 2000);
            layer.clear();
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 2000; ++i) take.setSample (c, i, 1.0f);
            wrapLayer (layer, take, 100, true);
            expectWithinAbsoluteError (layer.getSample (0, 100), 0.0f, 1.0e-6f);
            expectWithinAbsoluteError (layer.getSample (1, 100 + 1999), 0.0f, 1.0e-6f);
            expectEquals (layer.getSample (0, 100 + 1000), 1.0f);
            expectWithinAbsoluteError (layer.getSample (0, 100 + 128), 0.5f, 1.0e-6f);
            expectEquals (layer.getSample (0, 100 + 256), 1.0f);

            juce::AudioBuffer<float> small (1, 100), tk (1, 40);   // fade = n/4 = 10
            small.clear();
            for (int i = 0; i < 40; ++i) tk.setSample (0, i, 1.0f);
            wrapLayer (small, tk, 0, true);
            expectEquals (small.getSample (0, 0), 0.0f);
            expectEquals (small.getSample (0, 39), 0.0f);
            expectEquals (small.getSample (0, 10), 1.0f);
            expectWithinAbsoluteError (small.getSample (0, 5), 0.5f, 1.0e-6f);
        }

        beginTest (L"wrapLayer: take mono num layer estéreo");
        {
            juce::AudioBuffer<float> layer (2, 4), take (1, 2);
            layer.clear();
            take.setSample (0, 0, 1.0f);
            take.setSample (0, 1, 2.0f);
            wrapLayer (layer, take, 0, false);
            expectEquals (layer.getSample (1, 1), 2.0f);
        }

        beginTest (L"rotateCrop circular");
        {
            juce::AudioBuffer<float> src (2, 10);
            for (int i = 0; i < 10; ++i) { src.setSample (0, i, float (i)); src.setSample (1, i, float (-i)); }
            auto r = rotateCrop (src, 8, 5);
            expectEquals (r.getNumChannels(), 2);
            expectEquals (r.getNumSamples(), 5);
            const float want[] { 8, 9, 0, 1, 2 };
            for (int i = 0; i < 5; ++i)
            {
                expectEquals (r.getSample (0, i), want[i]);
                expectEquals (r.getSample (1, i), -want[i]);
            }
            expectEquals (rotateCrop (src, -2, 3).getSample (0, 0), 8.0f);
            expectEquals (rotateCrop (src, 13, 3).getSample (0, 0), 3.0f);
        }

        beginTest (L"remix soma as camadas");
        {
            juce::AudioBuffer<float> a (2, 4), b (1, 4), out (2, 4);
            for (int i = 0; i < 4; ++i) { a.setSample (0, i, 1.0f); a.setSample (1, i, 2.0f); b.setSample (0, i, 0.5f); }
            out.setSample (0, 0, 99.0f);   // lixo anterior é descartado
            remix (out, { &a, &b });
            expectEquals (out.getSample (0, 0), 1.5f);
            expectEquals (out.getSample (1, 3), 2.5f);
            remix (out, {});
            expectEquals (out.getSample (0, 0), 0.0f);
        }

        beginTest (L"firstAbove e dbToLinear");
        {
            std::vector<float> l (100, 0.0f), r (100, 0.0f);
            l[60] = 0.3f;
            r[40] = -0.5f;
            const float* ch[] { l.data(), r.data() };
            expectEquals (firstAbove (ch, 2, 100, 0.25f), 40);
            expectEquals (firstAbove (ch, 1, 100, 0.25f), 60);
            expectEquals (firstAbove (ch, 2, 100, 0.5f), 40);
            expectEquals (firstAbove (ch, 2, 100, 0.6f), -1);
            expectEquals (firstAbove (ch, 2, 30, 0.25f), -1);
            expectEquals (firstAbove (ch, 2, 0, 0.25f), -1);
            expectWithinAbsoluteError (dbToLinear (-36.0f), 0.01585f, 1.0e-5f);
            expectWithinAbsoluteError (dbToLinear (0.0f), 1.0f, 1.0e-6f);
        }
    }
};

static LooperMathTests looperMathTests;

} // namespace bb::testing
