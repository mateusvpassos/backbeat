// Bateria Backbeat (kits do Overtone, mapa GM) renderizada offline, sem dispositivo.
// As amostras são arquivos minúsculos gerados numa pasta temporária, não as reais.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "instruments/DrumKitInstrument.h"
#include "mapping/DrumCatalog.h"

#include <array>
#include <cmath>
#include <cstring>

namespace bb
{

namespace
{
    using namespace inst;

    constexpr double rate = 48000.0;
    constexpr int blockSize = 512;

    void writeSine (const juce::File& file, double freq, double seconds)
    {
        const int length = (int) (rate * seconds);
        juce::AudioBuffer<float> data (1, length);
        for (int i = 0; i < length; ++i)
            data.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * freq * i / rate));

        file.getParentDirectory().createDirectory();
        file.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (1).withBitsPerSample (24);
        auto writer = wav.createWriterFor (stream, options);
        jassert (writer != nullptr);
        writer->writeFromAudioSampleBuffer (data, 0, length);
    }

    // drums: kick (uma amostra 100 Hz), hat (duas: 440 e 880 Hz, para o round robin), snare (3 níveis: 300/500/700 Hz).
    struct DrumDir
    {
        juce::TemporaryFile temp;
        juce::File dir;

        DrumDir() : dir (temp.getFile())
        {
            dir.createDirectory();
            writeSine (dir.getChildFile ("drums/kick_1.wav"), 100.0, 0.4);
            writeSine (dir.getChildFile ("drums/hat_1.wav"), 440.0, 0.3);
            writeSine (dir.getChildFile ("drums/hat_2.wav"), 880.0, 0.3);
            writeSine (dir.getChildFile ("drums/snare_1.wav"), 300.0, 0.3);
            writeSine (dir.getChildFile ("drums/snare_2.wav"), 500.0, 0.3);
            writeSine (dir.getChildFile ("drums/snare_3.wav"), 700.0, 0.3);
            dir.getChildFile ("samples.json").replaceWithText (R"({
                "drums": {
                    "kick": [ "drums/kick_1.wav" ],
                    "hat": [ "drums/hat_1.wav", "drums/hat_2.wav" ],
                    "snare": [ "drums/snare_1.wav", "drums/snare_2.wav", "drums/snare_3.wav" ]
                },
                "instruments": {} })");
        }

        ~DrumDir() { dir.deleteRecursively(); }
    };

    bool waitLoaded (SampleLibrary& lib)
    {
        for (int i = 0; i < 500; ++i)
        {
            if (lib.zonesIfLoaded ("drums") != nullptr)
                return true;
            juce::Thread::sleep (10);
        }
        return false;
    }

    struct Rig
    {
        DrumKitInstrument drums;
        std::vector<float> out;

        explicit Rig (std::shared_ptr<SampleLibrary> lib = nullptr, Kit kit = Kit::acustico)
            : drums (std::move (lib))
        {
            drums.prepareToPlay (rate, blockSize);
            drums.setKit (kit);
            drums.seedRandom (12345);
        }

        void render (int numSamples, juce::MidiBuffer midi = {})
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            for (int done = 0; done < numSamples; done += blockSize)
            {
                juce::MidiBuffer blockMidi;
                for (const auto m : midi)
                    if (m.samplePosition >= done && m.samplePosition < done + blockSize)
                        blockMidi.addEvent (m.getMessage(), m.samplePosition - done);
                drums.processBlock (buffer, blockMidi);
                for (int i = 0; i < blockSize; ++i)
                    out.push_back (buffer.getSample (0, i));
            }
        }

        // note-on no início de um bloco e deixa soar por seconds (multiplo de 512 amostras)
        void hit (int note, int vel, double seconds)
        {
            juce::MidiBuffer m;
            m.addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) vel), 0);
            render (samples (seconds), m);
        }

        static int samples (double seconds) { return (int) std::ceil (seconds * rate / blockSize) * blockSize; }
    };

    size_t at (double seconds) { return (size_t) (seconds * rate); }

    float peak (const std::vector<float>& v, size_t from, size_t to)
    {
        float p = 0;
        for (size_t i = from; i < std::min (to, v.size()); ++i)
            p = std::max (p, std::abs (v[i]));
        return p;
    }

    // Frequência pelos cruzamentos por zero subindo.
    double frequency (const std::vector<float>& v, size_t from, size_t to)
    {
        int crossings = 0;
        size_t first = 0, last = 0;
        for (size_t i = from + 1; i < std::min (to, v.size()); ++i)
            if (v[i - 1] <= 0.0f && v[i] > 0.0f)
            {
                if (crossings == 0)
                    first = i;
                last = i;
                ++crossings;
            }
        return crossings > 1 ? (crossings - 1) * rate / (double) (last - first) : 0.0;
    }
}

class DrumKitTests final : public juce::UnitTest
{
public:
    DrumKitTests() : juce::UnitTest ("Bateria Backbeat", "Backbeat") {}

    void runTest() override
    {
        beginTest (L"23 peças têm nota GM e o mapa inverso volta ao id (ghost = caixa)");
        {
            expectEquals ((int) drumTable().size(), 23);
            for (const auto& d : drumTable())
            {
                const int note = gmNoteFor (d.id);
                expect (note >= 35 && note <= 81, juce::String (d.id));
                expectEquals (drumIdForNote (note), juce::String (strcmp (d.id, "ghost") == 0 ? "snare" : d.id));
            }
            expectEquals (gmNoteFor ("kick"), 36);
            expectEquals (gmNoteFor ("ghost"), 38);
            expectEquals (gmNoteFor ("triangle"), 81);
            expectEquals (gmNoteFor ("nada"), -1);
            expectEquals (drumIdForNote (38), juce::String ("snare"));
            expectEquals (drumIdForNote (20), juce::String());

            const auto catalog = DrumCatalog::builtInBateriaBackbeat();
            expectEquals (catalog.getPieces().size(), 22);   // a caixa fraca divide a nota 38
            expectEquals (catalog.nameFor (36), juce::String (L"Bumbo"));
            expectEquals (catalog.nameFor (63), juce::String (L"Conga"));
        }

        beginTest (L"bumbo Eletrônico: fundamental cai de 160 para 42 Hz");
        {
            Rig rig (nullptr, Kit::eletronico);
            rig.hit (36, 110, 0.5);
            const double early = frequency (rig.out, at (0.025), at (0.055));
            const double late = frequency (rig.out, at (0.15), at (0.30));
            expect (early > 85.0 && early < 170.0, "inicio " + juce::String (early));
            expect (late > 36.0 && late < 50.0, "fim " + juce::String (late));
            expect (early > late * 2.0);
        }

        beginTest (L"nota sem peça = silêncio; note-off é ignorado (one-shot)");
        {
            Rig rig (nullptr, Kit::eletronico);
            rig.hit (20, 127, 0.2);
            expectEquals (peak (rig.out, 0, rig.out.size()), 0.0f);

            Rig off (nullptr, Kit::eletronico);
            off.hit (36, 100, 0.1);
            juce::MidiBuffer m;
            m.addEvent (juce::MidiMessage::noteOff (10, 36), 0);
            m.addEvent (juce::MidiMessage::allNotesOff (10), 1);
            off.render (blockSize, m);
            off.render (Rig::samples (0.1));
            expect (peak (off.out, at (0.12), at (0.2)) > 0.01f);
        }

        beginTest (L"todas as 23 peças soam em todos os kits sem biblioteca (fallback sintetizado)");
        {
            for (const auto kit : { Kit::acustico, Kit::eletronico, Kit::b808, Kit::lofi })
                for (const auto& d : drumTable())
                {
                    Rig rig (nullptr, kit);
                    rig.hit (gmNoteFor (d.id), 120, 0.2);
                    expect (peak (rig.out, 0, rig.out.size()) > 0.001f, juce::String (d.id) + " kit " + juce::String ((int) kit));
                }
        }

        beginTest (L"round robin alterna as amostras; bumbo/caixa escolhem por força");
        {
            DrumDir d;
            auto lib = std::make_shared<SampleLibrary> (d.dir);
            Rig rig (lib, Kit::acustico);
            expect (waitLoaded (*lib));

            for (int i = 0; i < 4; ++i)
                rig.hit (42, 100, 0.32);   // hat: 2 amostras (0,32 s = 30 blocos exatos)
            std::array<double, 4> f {};
            for (size_t i = 0; i < 4; ++i)
                f[i] = frequency (rig.out, at (0.32 * (double) i + 0.03), at (0.32 * (double) i + 0.12));
            expect (std::abs (f[0] - f[1]) > 300.0, "f0 " + juce::String (f[0]) + " f1 " + juce::String (f[1]));
            expectWithinAbsoluteError (f[0], f[2], f[0] * 0.03);
            expectWithinAbsoluteError (f[1], f[3], f[1] * 0.03);
            expect (std::abs (f[0] - 440.0) < 10.0 || std::abs (f[0] - 880.0) < 20.0);

            Rig soft (lib, Kit::acustico), loud (lib, Kit::acustico);
            soft.hit (38, 40, 0.2);    // floor(40/128 x 3) = 0
            loud.hit (38, 127, 0.2);   // floor(127/128 x 3) = 2
            expectWithinAbsoluteError (frequency (soft.out, at (0.03), at (0.15)), 300.0, 10.0);
            expectWithinAbsoluteError (frequency (loud.out, at (0.03), at (0.15)), 700.0, 20.0);
        }

        beginTest (L"enquanto as amostras carregam, toca o sintetizado; depois, as amostras");
        {
            DrumDir d;
            auto lib = std::make_shared<SampleLibrary> (d.dir);
            lib->setLoadingPaused (true);
            Rig rig (lib, Kit::acustico);
            rig.hit (36, 110, 0.5);
            expect (peak (rig.out, 0, rig.out.size()) > 0.05f);
            expect (frequency (rig.out, at (0.15), at (0.30)) < 50.0);   // o bumbo sintetizado (42 Hz), não 100 Hz

            lib->setLoadingPaused (false);
            expect (waitLoaded (*lib));
            Rig loaded (lib, Kit::acustico);
            loaded.hit (36, 110, 0.5);
            expectWithinAbsoluteError (frequency (loaded.out, at (0.05), at (0.3)), 100.0, 3.0);
        }

        beginTest (L"Lo-fi difere do Acústico na mesma nota");
        {
            DrumDir d;
            auto lib = std::make_shared<SampleLibrary> (d.dir);
            Rig clean (lib, Kit::acustico), crushed (lib, Kit::lofi);
            expect (waitLoaded (*lib));
            clean.hit (36, 110, 0.4);
            crushed.hit (36, 110, 0.4);
            expectEquals (clean.out.size(), crushed.out.size());
            double diff = 0;
            for (size_t i = 0; i < clean.out.size(); ++i)
                diff += std::abs (clean.out[i] - crushed.out[i]);
            expect (diff > 1.0, "diferenca " + juce::String (diff));
            expect (peak (crushed.out, 0, crushed.out.size()) > 0.05f);

            // degraus de 1/12 antes do passa-baixa: a saída Lo-fi nunca passa de ~1
            expect (peak (crushed.out, 0, crushed.out.size()) < 1.2f);
        }

        beginTest (L"chimbal fechado corta o aberto");
        {
            Rig free (nullptr, Kit::eletronico), choked (nullptr, Kit::eletronico);
            free.hit (46, 120, 0.4);
            expect (peak (free.out, at (0.15), at (0.25)) > 0.005f);

            juce::MidiBuffer m;
            m.addEvent (juce::MidiMessage::noteOn (10, 46, (juce::uint8) 120), 0);
            m.addEvent (juce::MidiMessage::noteOn (10, 42, (juce::uint8) 120), (int) at (0.05));
            choked.render (Rig::samples (0.4), m);
            expectEquals (peak (choked.out, at (0.15), at (0.4)), 0.0f);
        }

        beginTest (L"semente igual = saída igual (ruído e taxa reproduzíveis)");
        {
            Rig a (nullptr, Kit::eletronico), b (nullptr, Kit::eletronico);
            a.hit (38, 100, 0.2);
            b.hit (38, 100, 0.2);
            expect (a.out == b.out);
        }

        beginTest (L"estado (kit) ida e volta");
        {
            for (const auto kit : { Kit::acustico, Kit::eletronico, Kit::b808, Kit::lofi })
            {
                DrumKitInstrument a (nullptr), b (nullptr);
                a.setKit (kit);
                juce::MemoryBlock state;
                a.getStateInformation (state);
                b.setKit (kit == Kit::lofi ? Kit::b808 : Kit::lofi);
                b.setStateInformation (state.getData(), (int) state.getSize());
                expect (b.getKit() == kit);
            }
            expectEquals (DrumKitInstrument (nullptr).getName(), juce::String ("Bateria Backbeat"));
        }
    }
};

static DrumKitTests drumKitTests;

} // namespace bb
