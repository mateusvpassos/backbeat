// Testes da fase 2: TimelinePlayer (disco -> filas lock-free -> render).

#include <juce_audio_formats/juce_audio_formats.h>

#include "engine/TimelinePlayer.h"

#include <cmath>

namespace bb
{

namespace
{
    constexpr double rate = 48000.0;
    constexpr int block = 256;

    juce::File tempWav (const juce::String& name)
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
    }

    juce::File writeConstantWav (const juce::String& name, int length, float value)
    {
        const auto file = tempWav (name);
        juce::AudioBuffer<float> data (2, length);
        for (int ch = 0; ch < 2; ++ch)
            juce::FloatVectorOperations::fill (data.getWritePointer (ch), value, length);

        juce::WavAudioFormat wav;
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                  .withSampleRate (rate)
                                                  .withNumChannels (2)
                                                  .withBitsPerSample (24));
        w->writeFromAudioSampleBuffer (data, 0, length);
        return file;
    }

    // Rampa: amostra i vale i / 100000 (nos dois canais).
    float rampAt (tl::SamplePos i) { return (float) i / 100000.0f; }

    juce::File writeRampWav (const juce::String& name, int length)
    {
        const auto file = tempWav (name);
        juce::AudioBuffer<float> data (2, length);
        for (int i = 0; i < length; ++i)
            for (int ch = 0; ch < 2; ++ch)
                data.setSample (ch, i, rampAt (i));

        juce::WavAudioFormat wav;
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                  .withSampleRate (rate)
                                                  .withNumChannels (2)
                                                  .withBitsPerSample (24));
        w->writeFromAudioSampleBuffer (data, 0, length);
        return file;
    }

    PlaybackPlan planWith (std::initializer_list<std::pair<int, PlannedClip>> clips)
    {
        PlaybackPlan p;
        for (auto& [slot, c] : clips)
            p.slots[(size_t) slot].push_back (c);
        return p;
    }

    // Renderiza numBlocks blocos no barramento de slots e devolve o canal esquerdo do slot concatenado
    // (confere que o direito é igual). O barramento começa sujo: render() precisa escrever tudo.
    std::vector<float> renderBlocks (TimelinePlayer& player, int numBlocks, bool& channelsMatch, int slot = 0)
    {
        std::vector<float> out;
        juce::AudioBuffer<float> bus (2 * tl::maxTracks, block);
        for (int b = 0; b < numBlocks; ++b)
        {
            for (int ch = 0; ch < bus.getNumChannels(); ++ch)
                juce::FloatVectorOperations::fill (bus.getWritePointer (ch), 9.0f, block);
            player.render (bus, block);
            for (int i = 0; i < block; ++i)
            {
                out.push_back (bus.getSample (2 * slot, i));
                channelsMatch = channelsMatch && bus.getSample (2 * slot, i) == bus.getSample (2 * slot + 1, i);
            }
        }
        return out;
    }

    bool near (float a, float b) { return std::abs (a - b) < 1.0e-5f; }
}

class TimelinePlayerTests final : public juce::UnitTest
{
public:
    TimelinePlayerTests() : juce::UnitTest ("TimelinePlayer", "Backbeat") {}

    void runTest() override
    {
        const auto quarter = writeConstantWav ("backbeat-tlp-025.wav", 4000, 0.25f);
        const auto half = writeConstantWav ("backbeat-tlp-050.wav", (int) rate * 4, 0.5f);

        beginTest (L"clipe em [1000,3000) toca só nessa janela");
        {
            TimelinePlayer p;
            p.prepare (rate, block);
            p.setPlan (planWith ({ { 0, { quarter, 1000, 0, 2000 } } }));
            expect (p.cue (0));
            p.fillNowForTests();
            bool same = true;
            const auto out = renderBlocks (p, 12, same);
            expect (same);
            int bad = 0;
            for (int i = 0; i < (int) out.size(); ++i)
                bad += near (out[(size_t) i], (i >= 1000 && i < 3000) ? 0.25f : 0.0f) ? 0 : 1;
            expectEquals (bad, 0);
            expectEquals ((int) p.getUnderruns(), 0);
        }

        beginTest (L"cue(1500) começa no meio do clipe");
        {
            TimelinePlayer p;
            p.prepare (rate, block);
            p.setPlan (planWith ({ { 0, { quarter, 1000, 0, 2000 } } }));
            expect (p.cue (1500));
            p.fillNowForTests();
            bool same = true;
            const auto out = renderBlocks (p, 12, same);
            expect (near (out[0], 0.25f));
            expect (near (out[1499], 0.25f));
            expect (near (out[1500], 0.0f));
        }

        beginTest (L"loop [0,512) repete o clipe por 4 ciclos");
        {
            TimelinePlayer p;
            p.prepare (rate, block);
            p.setPlan (planWith ({ { 0, { half, 0, 0, 256 } } }));
            p.setTransportLoop (0, 512, true);
            expect (p.cue (0));
            p.fillNowForTests();
            bool same = true;
            const auto out = renderBlocks (p, 8, same);
            int bad = 0;
            for (int i = 0; i < 4 * 512; ++i)
                bad += near (out[(size_t) i], (i % 512) < 256 ? 0.5f : 0.0f) ? 0 : 1;
            expectEquals (bad, 0);
        }

        beginTest (L"cada slot cru nos seus canais (2i, 2i+1), sem somar");
        {
            TimelinePlayer s;
            s.prepare (rate, block);
            s.setPlan (planWith ({ { 0, { half, 0, 0, 10000 } }, { 1, { quarter, 0, 0, 4000 } } }));
            expect (s.cue (0));
            s.fillNowForTests();
            bool same = true;
            juce::AudioBuffer<float> bus (2 * tl::maxTracks, block);
            bus.clear();
            s.render (bus, block);
            int bad = 0;
            for (int i = 0; i < block; ++i)
            {
                bad += near (bus.getSample (0, i), 0.5f) && near (bus.getSample (1, i), 0.5f) ? 0 : 1;
                bad += near (bus.getSample (2, i), 0.25f) && near (bus.getSample (3, i), 0.25f) ? 0 : 1;
                for (int ch = 4; ch < 2 * tl::maxTracks; ++ch)
                    bad += bus.getSample (ch, i) == 0.0f ? 0 : 1;
            }
            expectEquals (bad, 0);
            const auto slot1 = renderBlocks (s, 2, same, 1);
            for (auto v : slot1) bad += near (v, 0.25f) ? 0 : 1;
            expectEquals (bad, 0);
            expect (same);
        }

        beginTest (L"filas vazias: silêncio e underrun");
        {
            TimelinePlayer p;
            p.prepare (rate, block);
            p.setPlan (planWith ({ { 0, { half, 0, 0, 10000 } } }));
            bool same = true;
            const auto out = renderBlocks (p, 4, same);
            float maxAbs = 0;
            for (auto v : out) maxAbs = std::max (maxAbs, std::abs (v));
            expectEquals (maxAbs, 0.0f);
            expect (p.getUnderruns() > 0);
        }

        beginTest (L"underrun: descarta o que faltou e segue alinhado com a timeline");
        {
            const auto ramp = writeRampWav ("backbeat-tlp-rampa.wav", 48000);
            TimelinePlayer p;
            p.prepare (rate, block);
            p.setPlan (planWith ({ { 0, { ramp, 0, 0, 48000 } } }));
            bool same = true;
            const auto starved = renderBlocks (p, 1, same);   // filas vazias: bloco [0, 256) em silêncio
            expect (p.getUnderruns() == 1);
            float maxAbs = 0;
            for (auto v : starved) maxAbs = std::max (maxAbs, std::abs (v));
            expectEquals (maxAbs, 0.0f);

            p.fillNowForTests();
            const auto out = renderBlocks (p, 4, same);       // timeline [256, 1280)
            int bad = 0;
            for (int i = 0; i < (int) out.size(); ++i)
                bad += near (out[(size_t) i], rampAt (block + i)) ? 0 : 1;
            expectEquals (bad, 0, L"amostra na posição P = clipe em P");
            expect (p.getUnderruns() == 1);
            ramp.deleteFile();
        }

        beginTest (L"setPlan durante o render segue o plano novo depois de 1 s");
        {
            TimelinePlayer p;
            p.prepare (rate, block);
            p.setPlan (planWith ({ { 0, { quarter, 0, 0, 4000 } } }));
            expect (p.cue (0));
            p.fillNowForTests();
            bool same = true;
            renderBlocks (p, 4, same);
            p.setPlan (planWith ({ { 0, { half, 0, 0, (tl::SamplePos) rate * 4 } } }));
            std::vector<float> last;
            for (int b = 0; b < 200; ++b) // 51200 amostras > 1 s
            {
                p.fillNowForTests();
                last = renderBlocks (p, 1, same);
            }
            int bad = 0;
            for (auto v : last) bad += near (v, 0.5f) ? 0 : 1;
            expectEquals (bad, 0);
            expectEquals ((int) p.getUnderruns(), 0);
        }

        beginTest (L"arquivo inexistente: slot em silêncio");
        {
            TimelinePlayer p;
            p.prepare (rate, block);
            p.setPlan (planWith ({ { 0, { tempWav ("backbeat-tlp-nao-existe.wav"), 0, 0, 10000 } } }));
            expect (p.cue (0));
            p.fillNowForTests();
            bool same = true;
            const auto out = renderBlocks (p, 4, same);
            float maxAbs = 0;
            for (auto v : out) maxAbs = std::max (maxAbs, std::abs (v));
            expectEquals (maxAbs, 0.0f);
        }

        beginTest (L"makePlan: faixa i no slot i, clipes missing ficam fora");
        {
            tl::Project proj;
            proj.tracks.resize (2);
            proj.tracks[0].clips.push_back ({ "a", "x.wav", 5, 1, 7, 100, false, 0.0f, 1, 1 });   // com fade próprio: sem o automático dos cortes
            proj.tracks[1].clips.push_back ({ "b", "y.wav", 0, 0, 3, 100, true });
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
            const auto plan = makePlan (proj, dir);
            expectEquals ((int) plan.slots[0].size(), 1);
            expectEquals ((int) plan.slots[1].size(), 0);
            if (plan.slots[0].size() == 1)
            {
                expect (plan.slots[0][0].file == dir.getChildFile ("x.wav"));
                expectEquals ((int) plan.slots[0][0].start, 5);
                expectEquals ((int) plan.slots[0][0].offset, 1);
                expectEquals ((int) plan.slots[0][0].length, 7);
            }
        }

        quarter.deleteFile();
        half.deleteFile();
    }
};

static TimelinePlayerTests timelinePlayerTests;

} // namespace bb
