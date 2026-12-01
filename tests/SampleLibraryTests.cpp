// Sons gravados do Sons Backbeat: SampleLibrary (manifesto, carga fora da thread de áudio), escolha de zona
// e a voz que toca a amostra. Usa arquivos minúsculos gerados numa pasta temporária, não as amostras reais.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "instruments/SampleLibrary.h"
#include "instruments/SonsInstrument.h"

#include <cmath>

namespace bb
{

namespace
{
    using namespace inst;

    constexpr double deviceRate = 48000.0;
    constexpr int blockSize = 512;

    // Seno de freq Hz, amplitude 0,5, gravado como WAV (ou OGG) mono na taxa dada.
    void writeSine (const juce::File& file, double rate, double freq, double seconds, bool ogg = false)
    {
        const int length = (int) (rate * seconds);
        juce::AudioBuffer<float> data (1, length);
        for (int i = 0; i < length; ++i)
            data.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * freq * i / rate));

        file.getParentDirectory().createDirectory();
        file.deleteFile();
        std::unique_ptr<juce::AudioFormat> format;
        if (ogg)
            format = std::make_unique<juce::OggVorbisAudioFormat>();
        else
            format = std::make_unique<juce::WavAudioFormat>();

        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        const auto options = juce::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (1)
                                 .withBitsPerSample (ogg ? 16 : 24).withQualityOptionIndex (ogg ? 4 : 0);
        auto writer = format->createWriterFor (stream, options);
        jassert (writer != nullptr);
        writer->writeFromAudioSampleBuffer (data, 0, length);
    }

    // Pasta temporária com samples.json: piano (60 hard 440 Hz a 24 kHz, 60 soft, 72 hard OGG) e pipeorgan
    // (60 hard, 1,5 s).
    struct SampleDir
    {
        juce::TemporaryFile temp;
        juce::File dir;

        SampleDir() : dir (temp.getFile())
        {
            dir.createDirectory();
            writeSine (dir.getChildFile ("piano/60_hard.wav"), 24000.0, 440.0, 1.5);
            writeSine (dir.getChildFile ("piano/60_soft.wav"), 48000.0, 440.0, 1.5);
            writeSine (dir.getChildFile ("piano/72_hard.ogg"), 44100.0, 523.25, 0.3, true);
            writeSine (dir.getChildFile ("pipeorgan/60_hard.wav"), 48000.0, 440.0, 1.5);
            dir.getChildFile ("samples.json").replaceWithText (R"({
                "drums": {},
                "instruments": {
                    "piano": [ { "note": 60, "layer": "hard", "file": "piano/60_hard.wav" },
                               { "note": 60, "layer": "soft", "file": "piano/60_soft.wav" },
                               { "note": 72, "layer": "hard", "file": "piano/72_hard.ogg" } ],
                    "pipeorgan": [ { "note": 60, "layer": "hard", "file": "pipeorgan/60_hard.wav" } ]
                } })");
        }

        ~SampleDir() { dir.deleteRecursively(); }
    };

    const std::vector<Zone>* waitLoaded (SampleLibrary& lib, const juce::String& name)
    {
        for (int i = 0; i < 500; ++i)
        {
            if (auto* z = lib.zonesIfLoaded (name))
                return z;
            juce::Thread::sleep (10);
        }
        return nullptr;
    }

    struct Rig
    {
        SonsInstrument synth;
        std::vector<float> left;

        explicit Rig (std::shared_ptr<SampleLibrary> lib) : synth (std::move (lib))
        {
            synth.prepareToPlay (deviceRate, blockSize);
            Knobs k;
            k.reverb = 0;
            k.delay = 0;
            synth.setKnobs (k);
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
                synth.processBlock (buffer, blockMidi);
                for (int i = 0; i < blockSize; ++i)
                    left.push_back (buffer.getSample (0, i));
            }
        }

        void noteOn (int note, int vel = 100) { juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) vel), 0); render (blockSize, m); }
        void noteOff (int note) { juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOff (1, note), 0); render (blockSize, m); }
    };

    int samples (double seconds) { return (int) std::ceil (seconds * deviceRate); }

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
        return crossings > 1 ? (crossings - 1) * deviceRate / (double) (last - first) : 0.0;
    }

    Zone zone (int note, bool soft)
    {
        Zone z;
        z.note = note;
        z.soft = soft;
        return z;
    }
}

class SampleLibraryTests final : public juce::UnitTest
{
public:
    SampleLibraryTests() : juce::UnitTest ("Sons gravados", "instrumentos") {}

    void runTest() override
    {
        beginTest (L"manifesto lido e zonas carregadas (WAV e OGG)");
        {
            SampleDir d;
            SampleLibrary lib (d.dir);
            expect (lib.zonesIfLoaded ("piano") == nullptr);
            lib.requestLoad ("piano");
            lib.requestLoad ("piano");   // idempotente
            lib.requestLoad ("nada");    // fora do manifesto: ignorado
            const auto* zones = waitLoaded (lib, "piano");
            expect (zones != nullptr);
            if (zones != nullptr)
            {
                expectEquals ((int) zones->size(), 3);
                expectEquals ((*zones)[0].note, 60);
                expect (! (*zones)[0].soft);
                expect ((*zones)[1].soft);
                expectEquals ((*zones)[0].sampleRate, 24000.0);
                expectEquals ((*zones)[0].audio.getNumSamples(), 36000);
                expectEquals ((*zones)[2].note, 72);
                expectEquals ((*zones)[2].sampleRate, 44100.0);
                expect ((*zones)[2].audio.getNumSamples() > 10000);
                expect ((*zones)[2].audio.getMagnitude (0, (*zones)[2].audio.getNumSamples()) > 0.3f);
            }
            expect (lib.zonesIfLoaded ("pipeorgan") == nullptr);
            expect (lib.zonesIfLoaded ("nada") == nullptr);

            expect (SampleLibrary::shared (d.dir) == SampleLibrary::shared (d.dir));
        }

        beginTest (L"pickZone: mais próxima e camada pela força");
        {
            std::vector<Zone> zones;
            zones.push_back (zone (48, false));
            zones.push_back (zone (60, false));
            zones.push_back (zone (48, true));
            zones.push_back (zone (60, true));
            expectEquals (pickZone (zones, 58, 100)->note, 60);
            expectEquals (pickZone (zones, 50, 100)->note, 48);
            expect (pickZone (zones, 60, 83)->soft);
            expect (! pickZone (zones, 60, 84)->soft);

            std::vector<Zone> hardOnly;
            hardOnly.push_back (zone (40, false));
            hardOnly.push_back (zone (52, false));
            expect (! pickZone (hardOnly, 50, 10)->soft);
            expectEquals (pickZone (hardOnly, 50, 10)->note, 52);
            expect (pickZone ({}, 60, 100) == nullptr);
        }

        beginTest (L"fallback antes de carregar, amostra depois, sem travar o processBlock");
        {
            SampleDir d;
            auto lib = std::make_shared<SampleLibrary> (d.dir);
            lib->setLoadingPaused (true);
            Rig r (lib);
            r.synth.setPreset ("grand");

            // carga segurada: o processBlock não espera e toca o piano elétrico sintetizado
            r.noteOn (60, 100);
            r.render (samples (0.5));
            expect (lib->zonesIfLoaded ("piano") == nullptr);
            expect (peak (r.left, 0, r.left.size()) > 0.0f);
            expect (std::abs (frequency (r.left, (size_t) samples (0.05), (size_t) samples (0.45)) - 440.0) > 440.0 * 0.1);
            r.noteOff (60);
            r.render (samples (1.0));

            lib->setLoadingPaused (false);
            expect (waitLoaded (*lib, "piano") != nullptr);

            // agora a amostra: zona 60 (440 Hz gravado a 24 kHz) tocada na 60 = 440 Hz no dispositivo a 48 kHz
            const size_t at = r.left.size();
            r.noteOn (60, 100);
            r.render (samples (0.5));
            expectWithinAbsoluteError (frequency (r.left, at + (size_t) samples (0.05), at + (size_t) samples (0.45)), 440.0, 440.0 * 0.02);
        }

        beginTest (L"zona da nota 60 tocando a 72 soa no dobro da frequência");
        {
            SampleDir d;
            auto lib = std::make_shared<SampleLibrary> (d.dir);
            lib->requestLoad ("piano");
            expect (waitLoaded (*lib, "piano") != nullptr);

            // camada soft só tem a zona 60 (gravada a 48 kHz): força 60 na nota 72 → 880 Hz
            Rig r (lib);
            r.synth.setPreset ("grand");
            r.noteOn (72, 60);
            r.render (samples (0.5));
            expect (peak (r.left, 0, r.left.size()) > 0.0f);
            expectWithinAbsoluteError (frequency (r.left, (size_t) samples (0.05), (size_t) samples (0.45)), 880.0, 880.0 * 0.02);
        }

        beginTest (L"órgão de tubos sustenta além da duração da amostra; os outros param no fim");
        {
            SampleDir d;
            auto lib = std::make_shared<SampleLibrary> (d.dir);
            lib->requestLoad ("pipeorgan");
            lib->requestLoad ("piano");
            expect (waitLoaded (*lib, "pipeorgan") != nullptr);
            expect (waitLoaded (*lib, "piano") != nullptr);

            Rig organ (lib);
            organ.synth.setPreset ("pipeorgan");
            organ.noteOn (60, 100);
            organ.render (samples (4.0));
            expect (peak (organ.left, (size_t) samples (3.0), (size_t) samples (3.5)) > 0.1f);
            expectWithinAbsoluteError (frequency (organ.left, (size_t) samples (3.0), (size_t) samples (3.5)), 440.0, 440.0 * 0.02);

            Rig piano (lib);
            piano.synth.setPreset ("grand");
            piano.noteOn (60, 100);   // zona 60 hard: 1,5 s
            piano.render (samples (2.5));
            expect (peak (piano.left, (size_t) samples (1.0), (size_t) samples (1.4)) > 0.1f);
            expectEquals (peak (piano.left, (size_t) samples (1.6), (size_t) samples (2.5)), 0.0f);
            expectEquals (piano.synth.getActiveVoiceCount(), 0);
        }

        beginTest (L"fim da gravação sem loop não estala (fade em vez de corte)");
        {
            // 441,25 Hz por 0,5 s: o arquivo termina no meio de um ciclo (amplitude alta no último ponto)
            juce::TemporaryFile temp;
            const auto dir = temp.getFile();
            dir.createDirectory();
            writeSine (dir.getChildFile ("piano/60_hard.wav"), 48000.0, 441.25, 0.5);
            dir.getChildFile ("samples.json").replaceWithText (R"({ "drums": {}, "instruments": {
                "piano": [ { "note": 60, "layer": "hard", "file": "piano/60_hard.wav" } ] } })");

            auto lib = std::make_shared<SampleLibrary> (dir);
            lib->requestLoad ("piano");
            expect (waitLoaded (*lib, "piano") != nullptr);

            Rig piano (lib);
            piano.synth.setPreset ("grand");
            piano.noteOn (60, 127);
            piano.render (samples (1.0));

            float maxStep = 0;
            for (size_t i = 1; i < piano.left.size(); ++i)
                maxStep = std::max (maxStep, std::abs (piano.left[i] - piano.left[i - 1]));
            expect (maxStep < 0.05f, "salto maximo " + juce::String (maxStep));
            expectEquals (piano.synth.getActiveVoiceCount(), 0);
            dir.deleteRecursively();
        }
    }
};

static SampleLibraryTests sampleLibraryTests;

} // namespace bb
