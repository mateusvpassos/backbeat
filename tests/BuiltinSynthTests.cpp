// Sons Backbeat (sintetizador do Overtone) renderizado offline, sem dispositivo.

#include <juce_core/juce_core.h>

#include "instruments/SonsInstrument.h"
#include "instruments/SynthPresets.h"

#include <cmath>
#include <map>

namespace bb
{

namespace
{
    using namespace inst;

    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // Renderiza blocos de 512 e junta o canal esquerdo (o sintetizador é mono antes dos efeitos).
    struct Rig
    {
        SonsInstrument synth;
        std::vector<float> left, right;

        Rig() { synth.prepareToPlay (sampleRate, blockSize); }

        void render (int numSamples, juce::MidiBuffer midi = {})
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            for (int done = 0; done < numSamples; done += blockSize)
            {
                juce::MidiBuffer blockMidi;
                for (const auto m : midi)
                    if (m.samplePosition >= done && m.samplePosition < done + blockSize)
                        blockMidi.addEvent (m.getMessage(), m.samplePosition - done);

                synth.processBlock (buffer, blockMidi);
                for (int i = 0; i < blockSize; ++i)
                {
                    left.push_back (buffer.getSample (0, i));
                    right.push_back (buffer.getSample (1, i));
                }
            }
        }

        void noteOn (int note, int vel = 100) { juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) vel), 0); render (blockSize, m); }
        void noteOff (int note) { juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOff (1, note), 0); render (blockSize, m); }

        void dry()
        {
            Knobs k;
            k.reverb = 0;
            k.delay = 0;
            synth.setKnobs (k);
        }
    };

    int samples (double seconds) { return (int) std::ceil (seconds * sampleRate); }

    float peak (const std::vector<float>& v, size_t from, size_t to)
    {
        float p = 0;
        for (size_t i = from; i < std::min (to, v.size()); ++i)
            p = std::max (p, std::abs (v[i]));
        return p;
    }
}

class BuiltinSynthTests final : public juce::UnitTest
{
public:
    BuiltinSynthTests() : juce::UnitTest ("Sons Backbeat", "instrumentos") {}

    void runTest() override
    {
        beginTest ("27 presets nas 6 categorias do Overtone");
        {
            const auto& all = presets();
            expectEquals ((int) all.size(), 27);

            std::map<juce::String, int> counts;
            juce::StringArray order;
            for (const auto& p : all)
            {
                if (! order.contains (p.category))
                    order.add (p.category);
                ++counts[p.category];
            }
            expectEquals (order.joinIntoString (","), juce::String ("Teclas,Gravados,Synth,Baixo,Orquestra,Percussivo"));
            expectEquals (counts["Teclas"], 7);
            expectEquals (counts["Gravados"], 5);
            expectEquals (counts["Synth"], 5);
            expectEquals (counts["Baixo"], 3);
            expectEquals (counts["Orquestra"], 4);
            expectEquals (counts["Percussivo"], 3);

            expect (findPreset ("acid") != nullptr);
            expect (findPreset ("nada") == nullptr);
            expectEquals (findPreset ("organ")->name, juce::String (L"Órgão"));
            expectEquals (findPreset ("ebass")->sampleShift, -12);
            expectEquals (synthFallback (*findPreset ("ebass")).id, juce::String ("bass"));
            expectEquals (synthFallback (*findPreset ("grand")).id, juce::String ("piano"));
            expectEquals (synthFallback (*findPreset ("lead")).id, juce::String ("lead"));
        }

        beginTest (L"sem nota = silêncio exato");
        {
            Rig r;
            r.render (samples (1.0));
            expectEquals (peak (r.left, 0, r.left.size()), 0.0f);
            expectEquals (peak (r.right, 0, r.right.size()), 0.0f);
        }

        beginTest (L"órgão: nota 60 na fundamental de 261,6 Hz");
        {
            Rig r;
            r.dry();
            r.synth.setPreset ("organ");
            r.noteOn (60, 100);
            r.render (samples (1.0));

            const size_t from = (size_t) samples (0.1), to = (size_t) samples (0.9);
            expect (peak (r.left, from, to) > 0.0f);

            int crossings = 0;
            size_t first = 0, last = 0;
            for (size_t i = from + 1; i < to; ++i)
                if (r.left[i - 1] <= 0.0f && r.left[i] > 0.0f)
                {
                    if (crossings++ == 0) first = i;
                    last = i;
                }
            const double hz = (crossings - 1) * sampleRate / (double) (last - first);
            expectWithinAbsoluteError (hz, 261.63, 261.63 * 0.02);
        }

        for (auto id : { "pluck", "organ" })
        {
            beginTest (juce::String ("note-off decai dentro do release: ") + id);
            Rig r;
            r.dry();
            r.synth.setPreset (id);
            r.noteOn (60, 100);
            r.render (samples (0.3));
            expect (peak (r.left, 0, r.left.size()) > 0.01f);

            const size_t offAt = r.left.size();
            r.noteOff (60);
            r.render (samples (0.5));
            const double release = findPreset (id)->r;   // knob release no meio: multiplicador 1
            const size_t quietFrom = offAt + (size_t) samples (release + 0.05);
            expect (peak (r.left, quietFrom, r.left.size()) < 1.0e-4f);
            expect (peak (r.right, quietFrom, r.right.size()) < 1.0e-4f);
            expectEquals (r.synth.getActiveVoiceCount(), 0);
        }

        beginTest (L"40 notas de uma vez: no máximo 32 vozes");
        {
            Rig r;
            r.synth.setPreset ("organ");
            juce::MidiBuffer m;
            for (int n = 0; n < 40; ++n)
                m.addEvent (juce::MidiMessage::noteOn (1, 30 + n, (juce::uint8) 90), n);
            r.render (blockSize * 4, m);
            expectEquals (r.synth.getActiveVoiceCount(), 32);
            expect (peak (r.left, 0, r.left.size()) > 0.0f);
        }

        beginTest ("trocar de som com nota segurada: sem salto nem nota presa");
        {
            Rig r;
            r.synth.setPreset ("organ");
            r.noteOn (60, 110);
            r.noteOn (64, 110);
            r.render (samples (0.4));
            r.synth.setPreset ("acid");
            r.render (samples (0.3));
            r.noteOff (60);
            r.noteOff (64);
            r.render (samples (0.3));

            expectEquals (r.synth.getPresetId(), juce::String ("acid"));
            expectEquals (r.synth.getActiveVoiceCount(), 0);
            float maxJump = 0;
            for (size_t i = 1; i < r.left.size(); ++i)
                maxJump = std::max (maxJump, std::abs (r.left[i] - r.left[i - 1]));
            expect (maxJump <= 0.05f, "salto de " + juce::String (maxJump));

            r.noteOn (48, 100);    // nota nova já no som novo
            r.render (samples (0.1));
            expectEquals (r.synth.getActiveVoiceCount(), 1);
        }

        beginTest (L"bytes crus: SysEx ignorado, pitch bend +200 cents");
        {
            Rig r;
            r.dry();
            r.synth.setPreset ("organ");
            juce::MidiBuffer m;
            const juce::uint8 sysex[] = { 0x7d, 0x01, 0x02, 0x03 };
            m.addEvent (juce::MidiMessage::createSysExMessage (sysex, (int) sizeof (sysex)), 0);
            m.addEvent (juce::MidiMessage::pitchWheel (1, 16383), 0);
            m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            r.render (samples (1.0), m);

            const size_t from = (size_t) samples (0.1), to = (size_t) samples (0.9);
            int crossings = 0;
            size_t first = 0, last = 0;
            for (size_t i = from + 1; i < to; ++i)
                if (r.left[i - 1] <= 0.0f && r.left[i] > 0.0f)
                {
                    if (crossings++ == 0) first = i;
                    last = i;
                }
            const double hz = (crossings - 1) * sampleRate / (double) (last - first);
            expectWithinAbsoluteError (hz, 293.66, 293.66 * 0.02);   // D4: 16383 ≈ +200 cents
        }

        beginTest ("som gravado sem amostras toca o fallback sintetizado");
        {
            for (auto id : { "grand", "ebass" })
            {
                Rig r;
                r.dry();
                r.synth.setPreset (id);
                r.noteOn (48, 100);
                r.render (samples (0.3));
                expect (peak (r.left, 0, r.left.size()) > 0.01f, id);
            }
        }

        beginTest ("estado: som e knobs ida e volta");
        {
            SonsInstrument a;
            a.setPreset ("acid");
            Knobs k;
            k.cutoff = .8f; k.reso = .4f; k.attack = .3f; k.release = .7f; k.reverb = .1f; k.delay = .55f; k.vibrato = .2f;
            a.setKnobs (k);
            juce::MemoryBlock state;
            a.getStateInformation (state);

            SonsInstrument b;
            b.setStateInformation (state.getData(), (int) state.getSize());
            expectEquals (b.getPresetId(), juce::String ("acid"));
            const auto got = b.getKnobs();
            expectWithinAbsoluteError (got.cutoff, k.cutoff, 1e-6f);
            expectWithinAbsoluteError (got.reso, k.reso, 1e-6f);
            expectWithinAbsoluteError (got.attack, k.attack, 1e-6f);
            expectWithinAbsoluteError (got.release, k.release, 1e-6f);
            expectWithinAbsoluteError (got.reverb, k.reverb, 1e-6f);
            expectWithinAbsoluteError (got.delay, k.delay, 1e-6f);
            expectWithinAbsoluteError (got.vibrato, k.vibrato, 1e-6f);

            juce::PluginDescription d;
            b.fillInPluginDescription (d);
            expectEquals (d.fileOrIdentifier, juce::String ("builtin:sons"));
            expectEquals (b.getName(), juce::String ("Sons Backbeat"));
            expect (d.isInstrument);
        }
    }
};

static BuiltinSynthTests builtinSynthTests;

} // namespace bb
