// Testes da F3: gravação sincronizada (MIDI x áudio) e arquivos do take.
// Usa um dispositivo falso e um plugin falso que solta um impulso na amostra exata de cada nota.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "engine/AudioEngine.h"
#include "rec/DiskWriter.h"
#include "rec/Recorder.h"
#include "rec/TakeFiles.h"
#include "capture/AppCaptures.h"
#include "capture/LoopbackStream.h"
#include "engine/MidiInputRouter.h"
#include "TestHelpers.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <thread>
#include <vector>

namespace bb
{

namespace
{
    constexpr double testRate = 44100.0;
    constexpr int testBlock = 256;

    using testing::FakeDevice;

    // Plugin que, para cada note-on, escreve 1.0 na amostra da nota + `latency` (simula latência própria).
    class ImpulsePlugin final : public juce::AudioPluginInstance
    {
    public:
        explicit ImpulsePlugin (int latencySamples)
            : juce::AudioPluginInstance (BusesProperties().withOutput ("Saida", juce::AudioChannelSet::stereo(), true)),
              latency (latencySamples)
        {
            setLatencySamples (latency);
        }

        void fillInPluginDescription (juce::PluginDescription& d) const override { d.name = "Impulso"; d.isInstrument = true; }
        const juce::String getName() const override { return "Impulso"; }
        void prepareToPlay (double, int) override { pending.clear(); position = 0; }
        void releaseResources() override {}

        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            const int n = buffer.getNumSamples();
            ++processCalls;
            for (const auto m : midi)
            {
                const auto msg = m.getMessage();
                if (msg.isNoteOn())
                {
                    pending.push_back (position + m.samplePosition + latency);
                    receivedNotes.push_back (msg.getNoteNumber());
                }
                if (msg.isAllNotesOff())
                    ++allNotesOff;
            }

            for (auto it = pending.begin(); it != pending.end();)
            {
                if (*it >= position && *it < position + n)
                {
                    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                        buffer.setSample (ch, (int) (*it - position), 1.0f);
                    it = pending.erase (it);
                }
                else
                {
                    ++it;
                }
            }
            position += n;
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

        std::vector<int> receivedNotes;   // notas que chegaram (depois do mapeamento do slot)
        int allNotesOff = 0, processCalls = 0;

    private:
        const int latency;
        std::int64_t position = 0;
        std::vector<std::int64_t> pending; // só no teste: alocar aqui não importa
    };

    // Faixa 0 gravando o canal de instrumento 0 (o Harness põe um instrumento nele).
    RecordTargets targetsFor (DiskWriter* drum, int latency)
    {
        RecordTargets t;
        t.trackWriters[0] = drum;
        t.latency[0] = latency;
        return t;
    }

    juce::AudioBuffer<float> readWav (const juce::File& file)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (file), true));
        if (reader == nullptr)
            return {};
        juce::AudioBuffer<float> data ((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read (&data, 0, (int) reader->lengthInSamples, 0, true, reader->numChannels > 1);
        return data;
    }

    bool sameSamples (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                if (a.getSample (ch, i) != b.getSample (ch, i))
                    return false;
        return true;
    }

    MidiEvent noteOn (int note, int device = 1)
    {
        MidiEvent e;
        e.size = 3;
        e.data[0] = 0x99;
        e.data[1] = (std::uint8_t) note;
        e.data[2] = 100;
        e.timeSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
        e.device = (std::uint8_t) device;
        return e;
    }

    // Canal de instrumento 0 escutando o dispositivo 1, sem "ouvir" (recebe MIDI só armado ou gravando), gravado pela
    // faixa 0. Por padrão a faixa N grava o canal N (addInstrument/setSource).
    struct Harness
    {
        explicit Harness (int pluginLatency)
        {
            engine.setMidiTiming (AudioEngine::MidiTiming::lowestLatency); // nota no início do bloco seguinte
            engine.setOutputLimiterOn (false);
            engine.audioDeviceAboutToStart (&device);
            addInstrument (0, pluginLatency);
            out.setSize (2, testBlock);
        }

        ImpulsePlugin& addInstrument (int slot, int latency, int midiDevice = 1)
        {
            auto plugin = std::make_unique<ImpulsePlugin> (latency);
            auto& ref = *plugin;
            engine.setInstrumentPlugin (slot, std::move (plugin));
            engine.setInstrumentInput (slot, { tl::SourceKind::instrument });
            engine.setInstrumentMidiInput (slot, midiDevice);
            engine.setTrackRecordSource (slot, slot);
            return ref;
        }

        // Canal `slot` com a entrada dada, gravado pela faixa `slot`.
        void setSource (int slot, const LiveSource& src)
        {
            engine.setInstrumentInput (slot, src);
            engine.setTrackRecordSource (slot, slot);
        }

        ~Harness() { engine.audioDeviceStopped(); }

        // Roda um bloco; devolve as posições (no bloco) onde a saída teve impulso.
        // `input` (opcional): canal de entrada 1 da "Behringer" neste bloco.
        std::vector<int> runBlock (const float* input = nullptr)
        {
            const float* inputs[] = { input };
            return runBlockWithInputs (input != nullptr ? inputs : nullptr, input != nullptr ? 1 : 0);
        }

        // Idem, com vários canais de entrada ativos.
        std::vector<int> runBlockWithInputs (const float* const* inputs, int numInputs)
        {
            out.clear();
            engine.audioDeviceIOCallbackWithContext (inputs, numInputs, out.getArrayOfWritePointers(), 2, testBlock, {});
            std::vector<int> hits;
            for (int i = 0; i < testBlock; ++i)
                if (out.getSample (0, i) > 0.5f)
                    hits.push_back (i);
            return hits;
        }

        FakeDevice device { testRate, testBlock };
        AudioEngine engine;
        juce::AudioBuffer<float> out;
    };

    std::vector<int> impulsesInWav (const juce::File& file, int& totalSamples)
    {
        std::vector<int> hits;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (file), true));
        if (reader == nullptr)
            return hits;

        totalSamples = (int) reader->lengthInSamples;
        juce::AudioBuffer<float> data ((int) reader->numChannels, totalSamples);
        reader->read (&data, 0, totalSamples, 0, true, true);

        for (int i = 0; i < totalSamples; ++i)
            if (data.getSample (0, i) > 0.5f && data.getSample (1, i) > 0.5f)
                hits.push_back (i);
        return hits;
    }
}

class RecordingSyncTest final : public juce::UnitTest
{
public:
    RecordingSyncTest() : juce::UnitTest (L"Gravação sincronizada", "rec") {}

    void runTest() override
    {
        for (const int latency : { 0, 64 })
        {
            beginTest (L"MIDI x WAV alinhados (duas faixas de bateria, slots 0 e 4), latência do plugin " + juce::String (latency));

            Harness h (latency);
            h.addInstrument (4, latency);
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
            const auto file = dir.getChildFile ("backbeat-sync-" + juce::String (latency) + ".wav");
            const auto file2 = dir.getChildFile ("backbeat-sync-" + juce::String (latency) + "-b.wav");
            juce::String error;
            auto writer = DiskWriter::createWav (file, testRate, 2, 24, 2.0, error);
            auto writer2 = DiskWriter::createWav (file2, testRate, 2, 24, 2.0, error);
            expect (writer != nullptr && writer2 != nullptr, error);
            if (writer == nullptr || writer2 == nullptr)
                return;

            h.runBlock(); // bloco antes de gravar
            auto targets = targetsFor (writer.get(), latency);
            targets.trackWriters[4] = writer2.get();
            targets.latency[4] = latency;
            expect (h.engine.requestRecord (targets));

            // Notas chegam antes dos blocos 0, 3, 3 (duas no mesmo bloco) e 10 da gravação.
            const std::vector<int> notesBeforeBlock { 0, 3, 3, 10 };
            for (int block = 0; block < 20; ++block)
            {
                for (const int b : notesBeforeBlock)
                    if (b == block)
                        h.engine.pushMidi (noteOn (38));
                h.runBlock();
            }

            h.engine.requestStop();
            h.runBlock();
            expect (h.engine.takeResourcesReleased(), L"a thread de áudio precisa liberar o writer");
            expect (h.engine.getTransportState() == TransportState::idle);
            writer->finish();
            writer2->finish();

            std::vector<std::uint64_t> midiPositions;
            TimedMidi m;
            while (h.engine.popRecordedMidi (m))
                if ((m.data[0] & 0xF0) == 0x90)
                    midiPositions.push_back (m.samplePos);
            std::sort (midiPositions.begin(), midiPositions.end());

            int total = 0;
            const auto audioHits = impulsesInWav (file, total);

            expectEquals ((int) midiPositions.size(), 8, L"4 notas em cada um dos 2 slots");
            expectEquals (total, 20 * testBlock - latency); // 20 blocos, menos o trecho compensado
            expectEquals ((int) midiPositions.front(), 0);
            expectEquals ((int) midiPositions.back(), 10 * testBlock);

            // Duas notas no mesmo bloco caem na mesma amostra → um impulso só no WAV.
            std::vector<int> uniqueMidi;
            for (auto p : midiPositions)
                if (uniqueMidi.empty() || uniqueMidi.back() != (int) p)
                    uniqueMidi.push_back ((int) p);

            expect (audioHits == uniqueMidi, "impulsos do WAV precisam cair nas mesmas amostras do MIDI");
            expect (sameSamples (readWav (file), readWav (file2)), L"as duas faixas de bateria idênticas amostra a amostra");
            file.deleteFile();
            file2.deleteFile();
        }

        beginTest (L"bloco sem plugin vira silêncio (WAV não encurta)");
        {
            Harness h (0);
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("backbeat-silencio.wav");
            juce::String error;
            auto writer = DiskWriter::createWav (file, testRate, 2, 24, 2.0, error);
            expect (h.engine.requestRecord (targetsFor (writer.get(), 0)));
            h.runBlock();
            h.engine.setInstrumentPlugin (0, nullptr);   // simula troca de plugin no meio da gravação
            h.runBlock();
            h.runBlock();
            h.engine.requestStop();
            h.runBlock();
            writer->finish();
            int total = 0;
            impulsesInWav (file, total);
            expectEquals (total, 3 * testBlock);
            file.deleteFile();
        }

        beginTest (L"programa no slot 2 do motor gravado numa faixa: mesmo início e tamanho da bateria");
        {
            Harness h (0);
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
            const auto drumFile = dir.getChildFile ("backbeat-bateria.wav");
            const auto appFile = dir.getChildFile ("backbeat-programa.wav");
            juce::String error;
            auto drum = DiskWriter::createWav (drumFile, testRate, 2, 24, 2.0, error);
            auto app = DiskWriter::createWav (appFile, testRate, 2, 24, 2.0, error);

            LoopbackStream stream ((int) testRate);
            h.engine.setAppStream (2, &stream);
            h.setSource (1, { tl::SourceKind::app, -1, -1, 2 });

            std::vector<float> tone ((size_t) testBlock * 2, 0.5f); // "música" constante, mesma taxa
            const auto feed = [&] { stream.pushInterleaved (tone.data(), testBlock, 2); };

            for (int i = 0; i < 10; ++i) { feed(); h.runBlock(); }   // programa já tocando antes de gravar

            auto targets = targetsFor (drum.get(), 0);
            targets.trackWriters[1] = app.get();
            expect (h.engine.requestRecord (targets));
            for (int i = 0; i < 40; ++i) { feed(); h.runBlock(); }
            h.engine.requestStop();
            feed();
            h.runBlock();
            drum->finish();
            app->finish();
            h.engine.setAppStream (2, nullptr);

            int drumTotal = 0;
            impulsesInWav (drumFile, drumTotal);
            const auto data = readWav (appFile);
            const int appTotal = data.getNumSamples();
            expectEquals (appTotal, drumTotal, "as duas faixas precisam ter o mesmo tamanho");
            expectEquals (appTotal, 40 * testBlock);
            expectEquals (data.getNumChannels(), 2);
            if (appTotal > 0 && data.getNumChannels() == 2)
            {
                expectWithinAbsoluteError (data.getSample (0, 0), 0.5f, 0.01f);   // já começa com som
                expectWithinAbsoluteError (data.getSample (1, appTotal - 1), 0.5f, 0.01f);
            }
            drumFile.deleteFile();
            appFile.deleteFile();
        }

        beginTest (L"parar antes de a gravação começar");
        {
            Harness h (0);
            juce::String error;
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("backbeat-cancelado.wav");
            auto writer = DiskWriter::createWav (file, testRate, 2, 24, 2.0, error);
            expect (h.engine.requestRecord (targetsFor (writer.get(), 0)));
            h.engine.requestStop(); // antes de qualquer bloco
            expect (h.engine.takeResourcesReleased(), "pedido cancelado libera os recursos na hora");
            h.runBlock();
            expect (h.engine.getTransportState() == TransportState::idle);
            writer->finish();
            file.deleteFile();
        }
    }
};

class TakeFilesTest final : public juce::UnitTest
{
public:
    TakeFilesTest() : juce::UnitTest ("Arquivos do take", "rec") {}

    static TakeEvent ev (double t, std::uint8_t status, std::uint8_t note, std::uint8_t vel)
    {
        TakeEvent e;
        e.timeSec = t;
        e.size = 3;
        e.data[0] = status;
        e.data[1] = note;
        e.data[2] = vel;
        return e;
    }

    void runTest() override
    {
        beginTest ("note-off que faltam");
        {
            std::vector<TakeEvent> events { ev (0.0, 0x99, 38, 100), ev (0.2, 0x99, 38, 90), ev (0.3, 0x99, 36, 80), ev (0.31, 0x89, 36, 0) };
            takefiles::addMissingNoteOffs (events, 0.05);

            int ons = 0, offs = 0;
            for (const auto& e : events)
            {
                if ((e.data[0] & 0xF0) == 0x90 && e.data[2] > 0) ++ons;
                if ((e.data[0] & 0xF0) == 0x80) ++offs;
            }
            expectEquals (ons, 3);
            expectEquals (offs, 3); // 2 criados para a caixa + o do bumbo que já existia

            bool sorted = true;
            for (size_t i = 1; i < events.size(); ++i)
                sorted = sorted && events[i - 1].timeSec <= events[i].timeSec;
            expect (sorted);
        }

        beginTest (".mid ida e volta");
        {
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("backbeat-take.mid");
            std::vector<TakeEvent> events { ev (0.0, 0x99, 36, 100), ev (0.5, 0x99, 38, 110), ev (1.25, 0xB9, 4, 127), ev (1.5, 0x99, 42, 70) };
            expect (takefiles::writeMidiFile (file, events, 120.0, "Bateria"));

            const auto back = takefiles::readMidiFile (file);
            std::vector<double> onTimes;
            for (const auto& e : back)
                if ((e.data[0] & 0xF0) == 0x90 && e.data[2] > 0)
                    onTimes.push_back (e.timeSec);

            expectEquals ((int) onTimes.size(), 3);
            if (onTimes.size() == 3)
            {
                expectWithinAbsoluteError (onTimes[0], 0.0, 0.001);
                expectWithinAbsoluteError (onTimes[1], 0.5, 0.001);
                expectWithinAbsoluteError (onTimes[2], 1.5, 0.001);
            }

            bool hasCc = false;
            for (const auto& e : back)
                hasCc = hasCc || ((e.data[0] & 0xF0) == 0xB0 && e.data[1] == 4 && e.data[2] == 127);
            expect (hasCc, "CC4 do chimbal precisa ir para o .mid");
            file.deleteFile();
        }

        beginTest ("DiskWriter: escreve tudo e conta perdas");
        {
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("backbeat-disk.wav");
            juce::String error;
            auto w = DiskWriter::createWav (file, testRate, 2, 24, 0.1, error); // FIFO pequeno (~4410 amostras)
            expect (w != nullptr, error);

            std::vector<float> ramp (1000);
            for (size_t i = 0; i < ramp.size(); ++i)
                ramp[i] = (float) i / 2000.0f;
            const float* ch[] = { ramp.data(), ramp.data() };

            for (int i = 0; i < 20; ++i)
            {
                w->write (ch, 2, 1000);
                juce::Thread::sleep (10);
            }
            w->finish();

            int total = 0;
            impulsesInWav (file, total);
            expectEquals ((juce::int64) total + (juce::int64) w->getDroppedSamples(), (juce::int64) 20000);
            expectEquals ((int) w->getDroppedSamples(), 0);
            file.deleteFile();
        }
    }
};

// ---------------------------------------------------------------------------
// F5: mixer e entradas da Behringer
// ---------------------------------------------------------------------------

class MixerTest final : public juce::UnitTest
{
public:
    MixerTest() : juce::UnitTest ("Mixer e entradas", "engine") {}

    void runTest() override
    {
        std::vector<float> in0 ((size_t) testBlock, 0.2f), in1 ((size_t) testBlock, 0.4f);
        const float* twoInputs[] = { in0.data(), in1.data() };
        const auto mid = testBlock / 2;

        beginTest (L"entrada mono ouvida no canal 3");
        {
            Harness h (0);
            h.engine.setMasterGain (0.8f);
            h.setSource (3, { tl::SourceKind::input, 0, -1 });
            h.engine.setInstrumentMonitor (3, true);
            h.engine.setInstrumentGain (3, 0.5f);
            h.engine.setTrackGain (3, 0.0f);   // volume da faixa = reprodução: não mexe no som ao vivo
            h.runBlockWithInputs (twoInputs, 2);
            expectWithinAbsoluteError (h.out.getSample (0, mid), 0.2f * 0.5f * 0.8f, 1.0e-6f);
            expectWithinAbsoluteError (h.out.getSample (1, mid), 0.2f * 0.5f * 0.8f, 1.0e-6f);
            expectWithinAbsoluteError (h.engine.takeInstrumentPeak (3), 0.2f, 1.0e-6f, L"medidor antes do volume");
        }

        beginTest (L"entrada estéreo");
        {
            Harness h (0);
            h.setSource (0, { tl::SourceKind::input, 0, 1 });
            h.engine.setInstrumentMonitor (0, true);
            h.engine.setInstrumentGain (0, 0.5f);
            h.runBlockWithInputs (twoInputs, 2);
            expectWithinAbsoluteError (h.out.getSample (0, mid), 0.1f, 1.0e-6f);
            expectWithinAbsoluteError (h.out.getSample (1, mid), 0.2f, 1.0e-6f);
        }

        beginTest (L"solo e mudo das faixas não calam o som ao vivo dos instrumentos");
        {
            Harness h (0);
            h.setSource (0, { tl::SourceKind::input, 0, -1 });
            h.setSource (1, { tl::SourceKind::input, 1, -1 });
            h.engine.setInstrumentMonitor (0, true);
            h.engine.setInstrumentMonitor (1, true);
            h.runBlockWithInputs (twoInputs, 2);
            expectWithinAbsoluteError (h.out.getSample (0, mid), 0.6f, 1.0e-6f, L"as duas somadas");
            h.engine.setTrackSolo (1, true);
            h.runBlockWithInputs (twoInputs, 2);
            expectWithinAbsoluteError (h.out.getSample (0, mid), 0.6f, 1.0e-6f, L"solo vale só para a reprodução");
            h.engine.setTrackMute (0, true);
            h.engine.setTrackMute (1, true);
            h.runBlockWithInputs (twoInputs, 2);
            expectWithinAbsoluteError (h.out.getSample (0, mid), 0.6f, 1.0e-6f, L"mudo também");
            h.engine.setInstrumentMonitor (1, false);
            h.runBlockWithInputs (twoInputs, 2);
            expectWithinAbsoluteError (h.out.getSample (0, mid), 0.2f, 1.0e-6f, L"sem ouvir: só o outro instrumento");
        }

        beginTest (L"instrumento segue o próprio volume; medidor antes do volume; solo de faixa não cala");
        {
            Harness h (0);
            h.engine.setInstrumentMonitor (0, true);
            h.engine.setInstrumentGain (0, 0.5f);
            const auto hit = [&]
            {
                h.engine.pushMidi (noteOn (38));
                float maxOut = 0.0f;
                for (int b = 0; b < 2; ++b)
                {
                    h.runBlock();
                    maxOut = juce::jmax (maxOut, h.out.getMagnitude (0, 0, testBlock));
                }
                return maxOut;
            };
            expectWithinAbsoluteError (hit(), 0.5f, 1.0e-6f, L"impulso do instrumento × volume do instrumento");
            expectWithinAbsoluteError (h.engine.takeInstrumentPeak (0), 1.0f, 1.0e-6f, L"medidor antes do volume");
            expectEquals (h.engine.takeTrackPeak (0), 0.0f, L"faixa desarmada não mostra o instrumento");
            h.engine.setTrackSolo (5, true);   // outra faixa em solo: só a reprodução
            expectWithinAbsoluteError (hit(), 0.5f, 1.0e-6f, L"solo de faixa não cala o instrumento");
            h.engine.setTrackArmed (0, true);
            hit();
            expect (h.engine.takeTrackClip (0), L"armada: medidor da faixa mostra o instrumento; pico >= 0,999: clip");
        }

        beginTest (L"monitor desligado não soma origem ao vivo");
        {
            Harness h (0);
            h.setSource (2, { tl::SourceKind::input, 0, 1 });
            h.engine.setTrackGain (2, 1.0f);
            h.runBlockWithInputs (twoInputs, 2);
            expectEquals (h.out.getMagnitude (0, testBlock), 0.0f);
            expectEquals (h.engine.takeTrackPeak (2), 0.0f);
        }

        beginTest (L"armada sem ouvir: medidor mostra a origem, mixagem não");
        {
            Harness h (0);
            h.setSource (2, { tl::SourceKind::input, 0, 1 });
            h.engine.setTrackArmed (2, true);
            h.runBlockWithInputs (twoInputs, 2);
            expectEquals (h.out.getMagnitude (0, testBlock), 0.0f, L"armada sem ouvir não soa");
            expectWithinAbsoluteError (h.engine.takeTrackPeak (2), 0.4f, 1.0e-6f, L"medidor da entrada");
            h.engine.setTrackArmed (2, false);
            h.runBlockWithInputs (twoInputs, 2);
            expectEquals (h.engine.takeTrackPeak (2), 0.0f, L"desarmada: sem medidor");

            h.addInstrument (1, 0);   // instrumento armado
            h.engine.setTrackArmed (1, true);
            h.engine.pushMidi (noteOn (38));
            float drumPeak = 0.0f;
            for (int b = 0; b < 2; ++b)
            {
                h.runBlockWithInputs (twoInputs, 2);
                drumPeak = juce::jmax (drumPeak, h.engine.takeTrackPeak (1));
                expectEquals (h.out.getMagnitude (0, testBlock), 0.0f, L"Bateria armada não soma no canal");
            }
            expectWithinAbsoluteError (drumPeak, 1.0f, 1.0e-6f, L"medidor do instrumento armado");
        }

        beginTest (L"canal indisponível (left = -1) = silêncio");
        {
            Harness h (0);
            h.setSource (2, { tl::SourceKind::input, -1, -1 });
            h.setSource (3, { tl::SourceKind::input, 7, -1 });   // fora dos canais ativos
            h.engine.setInstrumentMonitor (2, true);
            h.engine.setInstrumentMonitor (3, true);
            h.runBlockWithInputs (twoInputs, 2);
            expectEquals (h.out.getMagnitude (0, testBlock), 0.0f);
            h.runBlock();                                                   // sem entradas
            expectEquals (h.out.getMagnitude (0, testBlock), 0.0f);
        }

        beginTest (L"programa ouvido pela faixa (slot de programa 3), mudo e master");
        {
            Harness h (0);
            LoopbackStream stream ((int) testRate);
            h.engine.setAppStream (3, &stream);
            std::vector<float> chromeTone ((size_t) testBlock * 2, 0.5f);
            const auto block = [&]
            {
                stream.pushInterleaved (chromeTone.data(), testBlock, 2);
                h.runBlock();
                return h.out.getSample (0, mid);
            };

            for (int i = 0; i < 12; ++i)
                block();                                                    // resampler do programa enche e começa
            expectWithinAbsoluteError (block(), 0.0f, 1.0e-6f, L"sem faixa ouvindo o programa: nada");

            h.setSource (4, { tl::SourceKind::app, -1, -1, 3 });
            h.engine.setInstrumentMonitor (4, true);
            expectWithinAbsoluteError (block(), 0.5f, 0.01f);
            h.engine.setInstrumentGain (4, 0.0f);
            expectWithinAbsoluteError (block(), 0.0f, 1.0e-6f);
            expectWithinAbsoluteError (h.engine.takeInstrumentPeak (4), 0.5f, 0.01f, L"volume zero: medidor segue antes do volume");
            h.engine.setInstrumentGain (4, 1.0f);
            h.engine.setMasterGain (0.5f);
            expectWithinAbsoluteError (block(), 0.25f, 0.01f);
            h.engine.setAppStream (3, nullptr);
        }

        beginTest (L"entrada gravada adiantada pela latência e com o tamanho da bateria");
        {
            Harness h (0);
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
            const auto drumFile = dir.getChildFile ("backbeat-f5-bateria.wav");
            const auto inFile = dir.getChildFile ("backbeat-f5-entrada.wav");
            juce::String error;
            auto drum = DiskWriter::createWav (drumFile, testRate, 2, 24, 2.0, error);
            auto input = DiskWriter::createWav (inFile, testRate, 1, 24, 2.0, error);

            constexpr int compensation = 500;     // ex.: 6,8 ms de entrada + 4,5 ms de saída
            constexpr int hitAt = 3000;           // posição (desde o início da gravação) em que a guitarra chega

            h.setSource (3, { tl::SourceKind::input, 0, -1 });
            RecordTargets t;
            t.trackWriters[0] = drum.get();
            t.trackWriters[3] = input.get();
            t.inputCompensation = compensation;
            expect (h.engine.requestRecord (t));

            std::vector<float> in ((size_t) testBlock);
            constexpr int blocks = 30;
            for (int b = 0; b < blocks; ++b)
            {
                std::fill (in.begin(), in.end(), 0.0f);
                if (hitAt / testBlock == b)
                    in[(size_t) (hitAt % testBlock)] = 0.9f;
                h.runBlock (in.data());
            }

            h.engine.requestStop();
            h.runBlock (in.data());
            expect (h.engine.takeResourcesReleased());

            input->writeSilence (compensation);   // o Recorder completa o fim assim
            drum->finish();
            input->finish();

            int drumTotal = 0, inTotal = 0;
            impulsesInWav (drumFile, drumTotal);

            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (inFile), true));
            expect (reader != nullptr);
            if (reader != nullptr)
            {
                inTotal = (int) reader->lengthInSamples;
                juce::AudioBuffer<float> data (1, inTotal);
                reader->read (&data, 0, inTotal, 0, true, false);
                int found = -1;
                for (int i = 0; i < inTotal; ++i)
                    if (data.getSample (0, i) > 0.5f)
                        found = i;
                expectEquals (found, hitAt - compensation, L"a guitarra precisa cair adiantada pela latência");
                expectEquals ((int) reader->numChannels, 1);
            }
            reader.reset();

            expectEquals (inTotal, drumTotal, "entrada e bateria com o mesmo tamanho");
            expectEquals (drumTotal, blocks * testBlock);
            drumFile.deleteFile();
            inFile.deleteFile();
        }

        // Grava uma faixa de entrada com a bateria no slot 0; devolve o WAV da entrada e o tamanho da bateria.
        float recordingPeak = 0.0f;   // medidor da faixa gravada (sem "ouvir")
        const auto recordInputTrack = [&] (const LiveSource& src, int channels, int& drumTotal)
        {
            Harness h (0);
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
            const auto drumFile = dir.getChildFile ("backbeat-f5b-bateria.wav");
            const auto inFile = dir.getChildFile ("backbeat-f5b-entrada.wav");
            juce::String error;
            auto drum = DiskWriter::createWav (drumFile, testRate, 2, 24, 2.0, error);
            auto input = DiskWriter::createWav (inFile, testRate, channels, 24, 2.0, error);
            h.setSource (6, src);
            RecordTargets t;
            t.trackWriters[0] = drum.get();
            t.trackWriters[6] = input.get();
            expect (h.engine.requestRecord (t));
            h.engine.setInstrumentGain (6, 0.5f);   // não vai para o arquivo
            for (int b = 0; b < 12; ++b)
                h.runBlockWithInputs (twoInputs, 2);
            recordingPeak = h.engine.takeTrackPeak (6);
            h.engine.requestStop();
            h.runBlockWithInputs (twoInputs, 2);
            expect (h.engine.takeResourcesReleased());
            drum->finish();
            input->finish();
            drumTotal = readWav (drumFile).getNumSamples();
            auto data = readWav (inFile);
            drumFile.deleteFile();
            inFile.deleteFile();
            return data;
        };

        beginTest (L"entrada estéreo {0,1} gravada: 2 canais = in0/in1");
        {
            int drumTotal = 0;
            const auto data = recordInputTrack ({ tl::SourceKind::input, 0, 1 }, 2, drumTotal);
            expectEquals (data.getNumChannels(), 2);
            expectEquals (data.getNumSamples(), drumTotal);
            expectEquals (drumTotal, 12 * testBlock);
            bool ok = data.getNumChannels() == 2 && data.getNumSamples() > 0;
            for (int i = 0; ok && i < data.getNumSamples(); ++i)
                ok = std::abs (data.getSample (0, i) - 0.2f) < 1.0e-4f && std::abs (data.getSample (1, i) - 0.4f) < 1.0e-4f;
            expect (ok, L"esquerda = entrada 0, direita = entrada 1");
            expectWithinAbsoluteError (recordingPeak, 0.4f, 1.0e-6f, L"gravando: medidor da origem antes do fader");
        }

        beginTest (L"entrada indisponível (left = -1) armada: WAV de silêncio do mesmo tamanho");
        {
            int drumTotal = 0;
            const auto data = recordInputTrack ({ tl::SourceKind::input, -1, -1 }, 1, drumTotal);
            expectEquals (data.getNumSamples(), drumTotal);
            expectEquals (drumTotal, 12 * testBlock);
            expectEquals (data.getMagnitude (0, data.getNumSamples()), 0.0f);
        }
    }
};

// ---------------------------------------------------------------------------
// Instrumento por faixa: MIDI marcado por dispositivo, roteado e mapeado por slot
// ---------------------------------------------------------------------------

class InstrumentTracksTest final : public juce::UnitTest
{
public:
    InstrumentTracksTest() : juce::UnitTest (L"Instrumento por faixa", "engine") {}

    static MappingTable remap (int from, int to)
    {
        auto t = MappingTable::identity();
        t.noteTarget[(size_t) from] = (std::uint8_t) to;
        return t;
    }

    void runTest() override
    {
        beginTest (L"dois slots no dispositivo 1 com mapeamentos diferentes; dispositivo 2 não recebe");
        {
            Harness h (0);
            auto& a = h.addInstrument (2, 0);
            auto& b = h.addInstrument (5, 0);
            auto& other = h.addInstrument (7, 0, 2);
            h.engine.setInstrumentMapping (2, remap (36, 38));
            h.engine.setInstrumentMapping (5, remap (36, 42));
            for (int slot : { 2, 5, 7 })
                h.engine.setInstrumentMonitor (slot, true);
            h.engine.pushMidi (noteOn (36));
            h.runBlock();
            expect (a.receivedNotes == std::vector<int> { 38 }, L"slot 2: 36 → 38");
            expect (b.receivedNotes == std::vector<int> { 42 }, L"slot 5: 36 → 42");
            expect (other.receivedNotes.empty(), L"slot no dispositivo 2 não recebe o dispositivo 1");
            expect (other.processCalls > 0, L"mas roda (ouvindo)");

            h.engine.pushMidi (noteOn (40, 2));
            h.runBlock();
            expect (other.receivedNotes == std::vector<int> { 40 }, L"dispositivo 2 chega no slot 7");
            expectEquals ((int) a.receivedNotes.size(), 1);
        }

        beginTest (L"mapeamento que descarta a nota");
        {
            Harness h (0);
            auto& a = h.addInstrument (3, 0);
            auto t = MappingTable::identity();
            t.noteTarget[36] = MappingTable::ignore;
            h.engine.setInstrumentMapping (3, t);
            h.engine.setInstrumentMonitor (3, true);
            h.engine.pushMidi (noteOn (36));
            h.engine.pushMidi (noteOn (38));
            h.runBlock();
            expect (a.receivedNotes == std::vector<int> { 38 });
        }

        beginTest (L"sem ouvir e desarmado: não recebe MIDI e não soa");
        {
            Harness h (0);
            auto& a = h.addInstrument (4, 0);
            h.engine.pushMidi (noteOn (38));
            float maxOut = 0.0f;
            for (int b = 0; b < 3; ++b)
            {
                h.runBlock();
                maxOut = juce::jmax (maxOut, h.out.getMagnitude (0, 0, testBlock));
            }
            expect (a.receivedNotes.empty());
            expectEquals (a.processCalls, 0, L"instrumento parado não roda");
            expectEquals (maxOut, 0.0f);
            expectEquals (h.engine.takeTrackPeak (4), 0.0f);
        }

        beginTest (L"armado sem ouvir gravando: WAV e MIDI do slot alinhados, mix sem nada dele");
        {
            constexpr int latency = 64;
            Harness h (0);
            h.addInstrument (5, latency);
            h.engine.setTrackArmed (5, true);
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("backbeat-slot5.wav");
            juce::String error;
            auto writer = DiskWriter::createWav (file, testRate, 2, 24, 2.0, error);
            expect (writer != nullptr, error);
            if (writer == nullptr)
                return;

            RecordTargets t;
            t.trackWriters[5] = writer.get();
            t.latency[5] = latency;
            expect (h.engine.requestRecord (t));
            float maxOut = 0.0f;
            for (int block = 0; block < 12; ++block)
            {
                if (block == 1 || block == 6)
                    h.engine.pushMidi (noteOn (38));
                h.runBlock();
                maxOut = juce::jmax (maxOut, h.out.getMagnitude (0, 0, testBlock));
            }
            h.engine.requestStop();
            h.runBlock();
            expect (h.engine.takeResourcesReleased());
            writer->finish();

            std::vector<int> midi;
            bool slotsOk = true;
            TimedMidi m;
            while (h.engine.popRecordedMidi (m))
            {
                slotsOk = slotsOk && m.slot == 5;
                if ((m.data[0] & 0xF0) == 0x90)
                    midi.push_back ((int) m.samplePos);
            }
            int total = 0;
            const auto audio = impulsesInWav (file, total);
            expect (slotsOk, L"MIDI gravado marcado com o slot 5");
            expect (midi == std::vector<int> { testBlock, 6 * testBlock }, L"MIDI nas posições dos blocos");
            expect (audio == midi, L"WAV alinhado ao MIDI do slot amostra a amostra");
            expectEquals (total, 12 * testBlock - latency);
            expectEquals (maxOut, 0.0f, L"armado sem ouvir não soa");
            file.deleteFile();
        }

        beginTest (L"pushUiMidi chega no slot que escuta o dispositivo 0");
        {
            Harness h (0);
            auto& pc = h.addInstrument (1, 0, 0);
            auto& edrum = h.addInstrument (2, 0, 1);
            h.engine.setInstrumentMonitor (1, true);
            h.engine.setInstrumentMonitor (2, true);
            h.engine.pushUiMidi (noteOn (45, 1));   // pushUiMidi força o dispositivo 0
            h.runBlock();
            expect (pc.receivedNotes == std::vector<int> { 45 });
            expect (edrum.receivedNotes.empty());
        }

        beginTest (L"auditionNote vai só ao slot em audição, mesmo com entrada de dispositivo e mapeamento");
        {
            Harness h (0);
            auto& pc = h.addInstrument (1, 0, 0);
            auto& edrum = h.addInstrument (2, 0, 1);
            h.engine.setInstrumentMapping (2, remap (45, 50));
            h.engine.setInstrumentMonitor (1, true);
            h.engine.setInstrumentMonitor (2, true);
            h.engine.auditionNote (45, 100, true);   // nenhum slot em audição: ninguém recebe
            h.runBlock();
            expect (pc.receivedNotes.empty() && edrum.receivedNotes.empty());

            h.engine.setAuditionChannel (2);
            h.engine.auditionNote (45, 100, true);
            h.runBlock();
            expect (edrum.receivedNotes == std::vector<int> { 45 }, L"sem mapeamento: a nota já é a do instrumento");
            expect (pc.receivedNotes.empty(), L"faixa do teclado do PC não ouve o testar");

            h.engine.playNote (46, 100, true);   // teclado do PC continua indo só ao dispositivo 0
            h.runBlock();
            expect (pc.receivedNotes == std::vector<int> { 46 });
            expect (edrum.receivedNotes == std::vector<int> { 45 });

            h.engine.setAuditionChannel (1);   // faixa do PC em audição: recebe uma vez só
            h.engine.auditionNote (47, 100, true);
            h.runBlock();
            expect (pc.receivedNotes == std::vector<int> { 46, 47 });
        }

        beginTest (L"pushTargetedNote chega só ao slot alvo, sem mapeamento, e só com ouvir ou armada");
        {
            Harness h (0);
            auto& pc = h.addInstrument (1, 0, 0);
            auto& edrum = h.addInstrument (2, 0, 1);
            h.engine.setInstrumentMapping (2, remap (45, 50));
            h.engine.pushTargetedNote (2, 45, 100, true);   // nem ouvindo nem armada: ninguém recebe
            h.runBlock();
            expect (pc.receivedNotes.empty() && edrum.receivedNotes.empty());

            h.engine.setInstrumentMonitor (1, true);
            h.engine.setInstrumentMonitor (2, true);
            h.engine.pushTargetedNote (2, 45, 100, true);
            h.runBlock();
            expect (edrum.receivedNotes == std::vector<int> { 45 }, L"sem mapeamento, mesmo com entrada de dispositivo");
            expect (pc.receivedNotes.empty(), L"o outro slot não recebe");

            h.engine.pushTargetedNote (9, 40, 100, true);   // slot sem instrumento: nada
            h.engine.pushTargetedNote (-1, 41, 100, true);
            h.runBlock();
            expect (pc.receivedNotes.empty());
            expect (edrum.receivedNotes == std::vector<int> { 45 });

            h.engine.playNote (46, 100, true);   // a entrada normal do dispositivo 0 segue igual
            h.runBlock();
            expect (pc.receivedNotes == std::vector<int> { 46 });
            expect (edrum.receivedNotes == std::vector<int> { 45 });
        }

        beginTest (L"canais bloqueados: notas do canal 10 do dispositivo não chegam ao slot; endereçadas e outros canais passam");
        {
            Harness h (0);
            auto& keys = h.addInstrument (1, 0, 1);
            auto& other = h.addInstrument (2, 0, 1);
            h.engine.setInstrumentMonitor (1, true);
            h.engine.setInstrumentMonitor (2, true);
            h.engine.setInstrumentBlockedNoteChannels (1, (std::uint16_t) (1u << 9));
            h.runBlock();   // pânico da troca de máscara
            h.engine.pushMidi (noteOn (36));   // 0x99 = canal 10
            auto ch1 = noteOn (60);
            ch1.data[0] = 0x90;
            h.engine.pushMidi (ch1);
            h.runBlock();
            expect (keys.receivedNotes == std::vector<int> { 60 }, L"canal 10 bloqueado, canal 1 passa");
            expect (other.receivedNotes == std::vector<int> { 36, 60 }, L"outro slot do mesmo dispositivo sem máscara");

            h.engine.pushTargetedNote (1, 40, 100, true);   // pad da tela Tocar endereçado: passa
            h.runBlock();
            expect (keys.receivedNotes == std::vector<int> { 60, 40 });

            h.engine.setInstrumentBlockedNoteChannels (1, 0);
            h.runBlock();
            h.engine.pushMidi (noteOn (38));
            h.runBlock();
            expect (keys.receivedNotes == std::vector<int> { 60, 40, 38 }, L"sem máscara volta a receber");
        }

        beginTest (L"trocar o instrumento do slot 3 com o slot 1 tocando: slot 1 intacto, slot 3 em silêncio");
        {
            Harness h (0);
            auto& one = h.addInstrument (1, 0);
            auto& three = h.addInstrument (3, 0);
            h.engine.setInstrumentMonitor (1, true);
            h.engine.setInstrumentMonitor (3, true);
            h.engine.setInstrumentGain (3, 0.5f);   // o canal 3 soa 0,5; o 1 soa 1,0

            // Outra thread segura o lock do instrumento do slot 3 durante um bloco (como numa troca).
            juce::WaitableEvent locked, release;
            std::thread holder ([&]
            {
                const juce::ScopedLock sl (three.getCallbackLock());
                locked.signal();
                release.wait (5000);
            });
            locked.wait (5000);
            h.engine.pushMidi (noteOn (38));
            h.runBlock();
            const float busyOut = h.out.getMagnitude (0, 0, testBlock);
            release.signal();
            holder.join();

            expectWithinAbsoluteError (busyOut, 1.0f, 1.0e-6f, L"só o slot 1 soou");
            expect (one.receivedNotes == std::vector<int> { 38 });
            expect (three.receivedNotes.empty(), L"slot 3 ocupado: perde o bloco");
            h.runBlock();
            expectEquals (three.allNotesOff, 16, L"perdeu MIDI do seu dispositivo: CC123 no bloco seguinte");
            expectEquals (one.allNotesOff, 0);

            auto old = h.engine.setInstrumentPlugin (3, std::make_unique<ImpulsePlugin> (0));
            expect (old.get() == &three, L"devolve o instrumento anterior");
            h.engine.pushMidi (noteOn (38));
            h.runBlock();
            expectWithinAbsoluteError (h.out.getMagnitude (0, 0, testBlock), 1.5f, 1.0e-6f, L"os dois soam");
        }

        beginTest (L"pânico chega a todos os instrumentos (o parado, quando voltar a rodar)");
        {
            Harness h (0);
            auto& a = h.addInstrument (1, 0);
            auto& b = h.addInstrument (2, 0, 0);
            auto& idle = h.addInstrument (3, 0, -1);
            h.engine.setInstrumentMonitor (1, true);
            h.engine.setInstrumentMonitor (2, true);
            h.runBlock();
            h.engine.panic();
            h.runBlock();
            expectEquals (a.allNotesOff, 16);
            expectEquals (b.allNotesOff, 16);
            expectEquals (idle.allNotesOff, 0);
            h.engine.setInstrumentMonitor (3, true);
            h.runBlock();
            expectEquals (idle.allNotesOff, 16);
            h.runBlock();
            expectEquals (a.allNotesOff, 16, L"uma vez só");
        }

        beginTest (L"trocar a entrada ou o mapeamento com nota segurada: CC123 no bloco seguinte");
        {
            Harness h (0);
            auto& a = h.addInstrument (2, 0);
            h.engine.setInstrumentMonitor (2, true);
            h.engine.pushMidi (noteOn (38));
            h.runBlock();
            expectEquals (a.allNotesOff, 0);
            h.engine.setInstrumentMidiInput (2, 1);   // mesmo valor: nada
            h.engine.setInstrumentMapping (2, MappingTable::identity());
            h.runBlock();
            expectEquals (a.allNotesOff, 0, L"sem mudança, sem pânico");
            h.engine.setInstrumentMidiInput (2, 2);
            h.runBlock();
            expectEquals (a.allNotesOff, 16, L"trocou o dispositivo");
            h.engine.setInstrumentMapping (2, remap (36, 38));
            h.runBlock();
            expectEquals (a.allNotesOff, 32, L"trocou o mapeamento");
        }

        beginTest (L"dispositivo 0 não passa pelo mapeamento (pads e teclado já mandam a nota do instrumento)");
        {
            Harness h (0);
            auto& pc = h.addInstrument (1, 0, 0);
            h.engine.setInstrumentMapping (1, remap (45, 50));
            h.engine.setInstrumentMonitor (1, true);
            h.engine.pushUiMidi (noteOn (45));
            h.runBlock();
            expect (pc.receivedNotes == std::vector<int> { 45 });
        }

        beginTest (L"Recorder: dois instrumentos com latências diferentes");
        {
            Harness h (0);
            h.addInstrument (2, 64);
            h.engine.setInstrumentMapping (2, remap (38, 42));   // as notas do slot 2 ficam distinguíveis
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("backbeat-rec-lat");
            dir.deleteRecursively();

            Recorder rec (h.engine);
            Recorder::Metadata meta;
            meta.tracks.push_back ({ "a", "a", 0, tl::instrumentSource(), "PluginA", "PerfilA", "KitA" });
            meta.tracks.push_back ({ "b", "b", 2, tl::instrumentSource(), "PluginB", "", "GM" });
            juce::String error;
            expect (rec.startRecording (dir, meta, 0, error), error);
            for (int block = 0; block < 12; ++block)
            {
                if (block == 2 || block == 7)
                    h.engine.pushMidi (noteOn (38));
                h.runBlock();
            }
            rec.stop();
            h.runBlock();
            for (int i = 0; i < 400 && rec.getState() != Recorder::State::idle; ++i)
            {
                rec.poll();
                juce::Thread::sleep (5);
            }
            expect (rec.getState() == Recorder::State::idle);

            const auto wavA = readWav (dir.getChildFile ("a.wav"));
            const auto wavB = readWav (dir.getChildFile ("b.wav"));
            expectEquals (wavA.getNumSamples(), 12 * testBlock);
            expectEquals (wavB.getNumSamples(), wavA.getNumSamples(), L"latências diferentes, mesmo tamanho");

            int total = 0;
            const auto hitsB = impulsesInWav (dir.getChildFile ("b.wav"), total);
            expect (hitsB == std::vector<int> { 2 * testBlock, 7 * testBlock }, L"slot 2 alinhado ao próprio MIDI");

            // Tempos do .mid = posições dos impulsos do WAV da mesma faixa (o .mid arredonda para 1 tick = ~23 amostras).
            const auto noteSamples = [] (const juce::File& mid)
            {
                std::vector<int> t;
                for (const auto& e : takefiles::readMidiFile (mid))
                    if ((e.data[0] & 0xF0) == 0x90 && e.data[2] > 0)
                        t.push_back ((int) std::lround (e.timeSec * testRate));
                return t;
            };
            for (const auto* stem : { "a", "b" })
            {
                const auto times = noteSamples (dir.getChildFile (juce::String (stem) + ".mid"));
                const auto wavHits = impulsesInWav (dir.getChildFile (juce::String (stem) + ".wav"), total);
                expectEquals ((int) times.size(), (int) wavHits.size(), juce::String (stem) + L": mesmo número de notas e impulsos");
                for (size_t i = 0; i < times.size() && i < wavHits.size(); ++i)
                    expect (std::abs (times[i] - wavHits[i]) <= 12,
                            juce::String (stem) + L".mid nota " + juce::String ((int) i) + " em " + juce::String (times[i])
                                + " x impulso do WAV em " + juce::String (wavHits[i]));
            }
            expect (! dir.getChildFile ("bateria.mid").existsAsFile(), L"sem bateria.mid");

            // sessao.json: plugin, perfil e kit de cada faixa de instrumento gravada.
            const auto session = juce::JSON::parse (dir.getChildFile ("sessao.json"));
            const auto* faixas = session["faixas"].getArray();
            expect (faixas != nullptr && faixas->size() == 2);
            if (faixas != nullptr && faixas->size() == 2)
            {
                expectEquals ((*faixas)[0]["plugin"].toString(), juce::String ("PluginA"));
                expectEquals ((*faixas)[0]["perfil"].toString(), juce::String ("PerfilA"));
                expectEquals ((*faixas)[0]["kit"].toString(), juce::String ("KitA"));
                expectEquals ((*faixas)[1]["plugin"].toString(), juce::String ("PluginB"));
                expectEquals ((*faixas)[1]["kit"].toString(), juce::String ("GM"));
            }
            expect (! session.hasProperty ("plugin"), L"sem plugin no topo (era o da faixa editada)");
            dir.deleteRecursively();
        }

        beginTest (L"duas faixas na mesma entrada MIDI: os dois .mid têm os mesmos eventos");
        {
            Harness h (0);
            h.addInstrument (2, 0);   // as duas ouvem o dispositivo 1, sem mapeamento
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("backbeat-rec-same");
            dir.deleteRecursively();

            Recorder rec (h.engine);
            Recorder::Metadata meta;
            meta.tracks.push_back ({ "a", "a", 0, tl::instrumentSource() });
            meta.tracks.push_back ({ "b", "b", 2, tl::instrumentSource() });
            juce::String error;
            expect (rec.startRecording (dir, meta, 0, error), error);
            for (int block = 0; block < 10; ++block)
            {
                if (block == 2 || block == 5)
                    h.engine.pushMidi (noteOn (38));
                if (block == 3)
                    h.engine.pushMidi (noteOn (42));
                h.runBlock();
            }
            rec.stop();
            h.runBlock();
            for (int i = 0; i < 400 && rec.getState() != Recorder::State::idle; ++i)
            {
                rec.poll();
                juce::Thread::sleep (5);
            }
            expect (rec.getState() == Recorder::State::idle);

            const auto ea = takefiles::readMidiFile (dir.getChildFile ("a.mid"));
            const auto eb = takefiles::readMidiFile (dir.getChildFile ("b.mid"));
            expectEquals ((int) ea.size(), 6, L"3 notas com note-off, em cada faixa");
            expectEquals ((int) eb.size(), (int) ea.size());
            for (size_t i = 0; i < ea.size() && i < eb.size(); ++i)
                expect (ea[i].size == eb[i].size && ea[i].data[0] == eb[i].data[0] && ea[i].data[1] == eb[i].data[1]
                            && ea[i].data[2] == eb[i].data[2] && ea[i].timeSec == eb[i].timeSec,
                        L"evento " + juce::String ((int) i) + L" igual nas duas faixas");
            dir.deleteRecursively();
        }

        beginTest (L"latência por slot");
        {
            Harness h (0);
            h.addInstrument (6, 128);
            expectEquals (h.engine.getInstrumentLatency (6), 128);
            expectEquals (h.engine.getInstrumentLatency (7), 0);
            expectEquals (h.engine.getInstrumentLatency (99), 0);
            RecordTargets t;
            DiskWriter* fake = reinterpret_cast<DiskWriter*> (1);   // só a presença conta
            tl::SourceKind kinds[tl::maxTracks] {};
            t.trackWriters[0] = t.trackWriters[6] = t.trackWriters[8] = t.trackWriters[9] = fake;
            kinds[0] = kinds[6] = tl::SourceKind::instrument;
            kinds[8] = tl::SourceKind::input;
            kinds[9] = tl::SourceKind::app;
            t.latency[0] = 32;
            t.latency[6] = 128;
            t.latency[7] = 999;   // não grava: não conta
            t.inputCompensation = 500;
            expectEquals (recordSkipFor (t, kinds, 0), 32);
            expectEquals (recordSkipFor (t, kinds, 6), 128);
            expectEquals (recordSkipFor (t, kinds, 8), 628, L"entrada: compensação + maior latência");
            expectEquals (recordSkipFor (t, kinds, 9), 128, L"programa: maior latência");
            t.latency[8] = 40;   // efeitos da entrada
            t.latency[9] = 16;   // efeitos do programa
            expectEquals (recordSkipFor (t, kinds, 8), 668, L"entrada: + latência dos próprios efeitos");
            expectEquals (recordSkipFor (t, kinds, 9), 144, L"programa: + latência dos próprios efeitos");
            expectEquals (recordSkipFor (t, kinds, 0), 32, L"efeitos de entrada não mexem nos instrumentos");
        }
    }
};

// ---------------------------------------------------------------------------
// Canais de instrumento: faixas que gravam o mesmo canal, cadeia de efeitos e latência total
// ---------------------------------------------------------------------------

class InstrumentChannelsTest final : public juce::UnitTest
{
public:
    InstrumentChannelsTest() : juce::UnitTest (L"Canais de instrumento", "engine") {}

    // Posições (canal 0) acima de `threshold` num WAV.
    static std::vector<int> hitsAbove (const juce::AudioBuffer<float>& data, float threshold)
    {
        std::vector<int> hits;
        for (int i = 0; i < data.getNumSamples(); ++i)
            if (data.getSample (0, i) > threshold)
                hits.push_back (i);
        return hits;
    }

    void runTest() override
    {
        using testing::GainDelayEffect;
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);

        // Nota no dispositivo 1 e maior pico da saída nos `blocks` blocos seguintes.
        const auto hit = [] (Harness& h, int blocks = 2)
        {
            h.engine.pushMidi (noteOn (38));
            float maxOut = 0.0f;
            for (int b = 0; b < blocks; ++b)
            {
                h.runBlock();
                maxOut = juce::jmax (maxOut, h.out.getMagnitude (0, 0, testBlock));
            }
            return maxOut;
        };

        beginTest (L"duas faixas armadas no mesmo instrumento: dois WAVs e .mid iguais, som ao vivo uma vez");
        {
            Harness h (0);
            h.engine.setTrackRecordSource (3, 0);   // faixas 0 e 3 gravam o canal 0
            h.engine.setInstrumentMonitor (0, true);
            h.engine.setTrackArmed (0, true);
            h.engine.setTrackArmed (3, true);
            const auto fileA = dir.getChildFile ("backbeat-canal-a.wav");
            const auto fileB = dir.getChildFile ("backbeat-canal-b.wav");
            juce::String error;
            auto a = DiskWriter::createWav (fileA, testRate, 2, 24, 2.0, error);
            auto b = DiskWriter::createWav (fileB, testRate, 2, 24, 2.0, error);
            expect (a != nullptr && b != nullptr, error);
            if (a == nullptr || b == nullptr)
                return;

            RecordTargets t;
            t.trackWriters[0] = a.get();
            t.trackWriters[3] = b.get();
            expect (h.engine.requestRecord (t));
            float maxOut = 0.0f;
            for (int block = 0; block < 12; ++block)
            {
                if (block == 2 || block == 7)
                    h.engine.pushMidi (noteOn (38));
                h.runBlock();
                maxOut = juce::jmax (maxOut, h.out.getMagnitude (0, 0, testBlock));
            }
            expectWithinAbsoluteError (h.engine.takeTrackPeak (0), 1.0f, 1.0e-6f, L"medidor da faixa 0 = o instrumento");
            expectWithinAbsoluteError (h.engine.takeTrackPeak (3), 1.0f, 1.0e-6f, L"medidor da faixa 3 = o instrumento");
            h.engine.requestStop();
            h.runBlock();
            expect (h.engine.takeResourcesReleased());
            a->finish();
            b->finish();

            expectWithinAbsoluteError (maxOut, 1.0f, 1.0e-6f, L"som ao vivo uma vez só (não dobra)");
            std::vector<int> midi0, midi3;
            TimedMidi m;
            while (h.engine.popRecordedMidi (m))
                if ((m.data[0] & 0xF0) == 0x90)
                    (m.slot == 0 ? midi0 : midi3).push_back ((int) m.samplePos);
            expect (midi0 == std::vector<int> { 2 * testBlock, 7 * testBlock }, L"MIDI da faixa 0");
            expect (midi3 == midi0, L"a faixa 3 recebe as mesmas notas, marcadas com a faixa 3");
            const auto wavA = readWav (fileA);
            expect (sameSamples (wavA, readWav (fileB)), L"os dois WAVs iguais amostra a amostra");
            expect (hitsAbove (wavA, 0.5f) == midi0, L"WAV alinhado ao MIDI");
            fileA.deleteFile();
            fileB.deleteFile();
        }

        beginTest (L"efeito na cadeia (×0,5, latência 32): WAV = saída × 0,5, alinhado ao .mid pela latência total");
        {
            Harness h (64);   // instrumento com latência 64
            auto fx = std::make_unique<GainDelayEffect> (0.5f, 32);
            auto& effect = *fx;
            expect (h.engine.setInstrumentEffect (0, 2, std::move (fx)) == nullptr, L"vaga 2 vazia (0 e 1 vazias são puladas)");
            expect (h.engine.getInstrumentEffect (0, 2) == &effect);
            expectEquals (h.engine.getInstrumentLatency (0), 96, L"instrumento + efeito");
            h.engine.setInstrumentMonitor (0, true);
            expectWithinAbsoluteError (hit (h, 3), 0.5f, 1.0e-6f, L"som ao vivo passa pelo efeito");

            const auto take = dir.getChildFile ("backbeat-rec-efeito");
            take.deleteRecursively();
            Recorder rec (h.engine);
            Recorder::Metadata meta;
            meta.tracks.push_back ({ "a", "a", 0, tl::instrumentSource() });
            juce::String error;
            expect (rec.startRecording (take, meta, 0, error), error);
            for (int block = 0; block < 12; ++block)
            {
                if (block == 2 || block == 7)
                    h.engine.pushMidi (noteOn (38));
                h.runBlock();
            }
            rec.stop();
            h.runBlock();
            for (int i = 0; i < 400 && rec.getState() != Recorder::State::idle; ++i)
            {
                rec.poll();
                juce::Thread::sleep (5);
            }
            expect (rec.getState() == Recorder::State::idle);

            const auto wav = readWav (take.getChildFile ("a.wav"));
            expectEquals (wav.getNumSamples(), 12 * testBlock - 96, L"descarta a latência total");
            const auto hits = hitsAbove (wav, 0.25f);
            expect (hits == std::vector<int> { 2 * testBlock, 7 * testBlock }, L"impulsos nas posições das notas");
            for (const int at : hits)
                expectWithinAbsoluteError (wav.getSample (0, at), 0.5f, 1.0e-4f, L"saída do instrumento × 0,5");
            std::vector<int> times;
            for (const auto& e : takefiles::readMidiFile (take.getChildFile ("a.mid")))
                if ((e.data[0] & 0xF0) == 0x90 && e.data[2] > 0)
                    times.push_back ((int) std::lround (e.timeSec * testRate));
            expectEquals ((int) times.size(), (int) hits.size());
            for (size_t i = 0; i < times.size() && i < hits.size(); ++i)
                expect (std::abs (times[i] - hits[i]) <= 12, L".mid alinhado ao WAV");
            take.deleteRecursively();

            // Desligado (bypass): pulado e fora da latência.
            const int callsBefore = effect.processCalls;
            h.engine.setInstrumentEffectBypass (0, 2, true);
            expectEquals (h.engine.getInstrumentLatency (0), 64, L"efeito desligado não conta na latência");
            expectWithinAbsoluteError (hit (h, 3), 1.0f, 1.0e-6f, L"desligado: sinal direto");
            expectEquals (effect.processCalls, callsBefore, L"desligado: não processa");
            h.engine.setInstrumentEffectBypass (0, 2, false);
            expectEquals (h.engine.getInstrumentLatency (0), 96);
        }

        beginTest (L"efeito ocupado (trocando): o sinal passa direto naquele bloco; trocar e remover");
        {
            Harness h (0);
            auto fx = std::make_unique<GainDelayEffect> (0.5f, 0);
            auto* first = fx.get();
            h.engine.setInstrumentEffect (0, 0, std::move (fx));
            h.engine.setInstrumentMonitor (0, true);
            expectWithinAbsoluteError (hit (h), 0.5f, 1.0e-6f);

            // Outra thread segura o lock do efeito durante um bloco (como numa troca).
            juce::WaitableEvent locked, release;
            std::thread holder ([&]
            {
                const juce::ScopedLock sl (first->getCallbackLock());
                locked.signal();
                release.wait (5000);
            });
            locked.wait (5000);
            const int callsBefore = first->processCalls;
            h.engine.pushMidi (noteOn (38));
            h.runBlock();
            const float busyOut = h.out.getMagnitude (0, 0, testBlock);
            release.signal();
            holder.join();
            expectWithinAbsoluteError (busyOut, 1.0f, 1.0e-6f, L"efeito ocupado: passa direto (sem silêncio)");
            expectEquals (first->processCalls, callsBefore);
            expectWithinAbsoluteError (hit (h), 0.5f, 1.0e-6f, L"livre de novo: processa");

            auto old = h.engine.setInstrumentEffect (0, 0, std::make_unique<GainDelayEffect> (0.25f, 0));
            expect (old.get() == first, L"devolve o efeito anterior");
            expectWithinAbsoluteError (hit (h), 0.25f, 1.0e-6f, L"efeito novo");
            old = h.engine.setInstrumentEffect (0, 0, nullptr);
            expect (old != nullptr);
            expectWithinAbsoluteError (hit (h), 1.0f, 1.0e-6f, L"removido: sinal direto");
            expect (h.engine.setInstrumentEffect (0, tl::maxEffects, std::make_unique<GainDelayEffect> (0.5f, 0)) != nullptr,
                    L"índice fora da cadeia: devolve o próprio plugin");
        }

        beginTest (L"entrada com efeito: gravada depois do efeito, descartando a latência dele");
        {
            Harness h (0);
            h.setSource (3, { tl::SourceKind::input, 0, -1 });
            h.engine.setInstrumentEffect (3, 0, std::make_unique<GainDelayEffect> (0.5f, 32));
            expectEquals (h.engine.getInstrumentLatency (3), 32);
            const auto file = dir.getChildFile ("backbeat-entrada-efeito.wav");
            juce::String error;
            auto input = DiskWriter::createWav (file, testRate, 1, 24, 2.0, error);
            expect (input != nullptr, error);
            if (input == nullptr)
                return;

            RecordTargets t;
            t.trackWriters[3] = input.get();
            t.latency[3] = h.engine.getInstrumentLatency (3);
            expect (h.engine.requestRecord (t));
            constexpr int hitAt = 3000;
            std::vector<float> in ((size_t) testBlock);
            for (int b = 0; b < 20; ++b)
            {
                std::fill (in.begin(), in.end(), 0.0f);
                if (hitAt / testBlock == b)
                    in[(size_t) (hitAt % testBlock)] = 0.9f;
                h.runBlock (in.data());
            }
            h.engine.requestStop();
            h.runBlock (in.data());
            expect (h.engine.takeResourcesReleased());
            input->finish();
            const auto data = readWav (file);
            const auto hits = hitsAbove (data, 0.2f);
            expect (hits == std::vector<int> { hitAt }, L"no lugar em que entrou (atraso do efeito descontado)");
            if (! hits.empty())
                expectWithinAbsoluteError (data.getSample (0, hits[0]), 0.45f, 1.0e-4f, L"0,9 × 0,5");
            file.deleteFile();
        }

        beginTest (L"canal sem ouvir e sem faixa armada não roda; armar por uma faixa liga o canal");
        {
            Harness h (0);
            auto& b = h.addInstrument (2, 0);
            h.engine.setTrackRecordSource (2, -1);
            h.engine.setTrackRecordSource (5, 2);   // a faixa 5 grava o canal 2
            expectEquals (hit (h), 0.0f);
            expect (b.receivedNotes.empty());
            h.engine.setTrackArmed (5, true);
            expectEquals (hit (h), 0.0f, L"armado sem ouvir não soa");
            expect (b.receivedNotes == std::vector<int> { 38 }, L"mas recebe MIDI");
            expectWithinAbsoluteError (h.engine.takeTrackPeak (5), 1.0f, 1.0e-6f);
            expectWithinAbsoluteError (h.engine.takeInstrumentPeak (2), 1.0f, 1.0e-6f);
        }
    }
};

static InstrumentChannelsTest instrumentChannelsTest;

class AppSlotsTest final : public juce::UnitTest
{
public:
    AppSlotsTest() : juce::UnitTest (L"Slots dos programas capturados", "capture") {}

    void runTest() override
    {
        beginTest (L"estáveis, minúsculas, sem repetidos, no máximo 4");
        {
            const juce::StringArray none;
            auto slots = assignAppSlots (none, { "Chrome.exe", "spotify.exe", "chrome.exe" });
            expectEquals (slots.size(), maxAppSources);
            expect (slots[0] == "chrome.exe" && slots[1] == "spotify.exe" && slots[2].isEmpty() && slots[3].isEmpty(),
                    slots.joinIntoString ("|"));

            // spotify sai, vlc e obs entram: chrome mantém o slot 0; os novos ocupam os livres em ordem.
            slots = assignAppSlots (slots, { "vlc.exe", "chrome.exe", "obs64.exe" });
            expect (slots[0] == "chrome.exe" && slots[1] == "vlc.exe" && slots[2] == "obs64.exe" && slots[3].isEmpty(),
                    slots.joinIntoString ("|"));

            // Mais de 4: o resto fica sem slot; os que continuam não mudam de lugar.
            slots = assignAppSlots (slots, { "a.exe", "b.exe", "obs64.exe", "c.exe", "chrome.exe" });
            expect (slots[0] == "chrome.exe" && slots[2] == "obs64.exe", slots.joinIntoString ("|"));
            expect (slots[1] == "a.exe" && slots[3] == "b.exe", slots.joinIntoString ("|"));
            expect (! slots.contains ("c.exe"));

            slots = assignAppSlots (slots, {});
            for (const auto& s : slots)
                expect (s.isEmpty());
        }
    }
};

static RecordingSyncTest recordingSyncTest;
static AppSlotsTest appSlotsTest;

class MidiSlotsTest final : public juce::UnitTest
{
public:
    MidiSlotsTest() : juce::UnitTest (L"Slots das entradas MIDI", "midi") {}

    void runTest() override
    {
        using Slots = std::array<juce::String, maxMidiInputs>;
        const auto join = [] (const Slots& s)
        {
            juce::StringArray a;
            for (const auto& x : s)
                a.add (x);
            return a.joinIntoString ("|");
        };

        beginTest (L"estáveis, sem repetidos, ignora pc e vazio");
        {
            auto slots = assignMidiSlots (Slots {}, { "x", "pc", "", "y", "x" });
            expect (slots[0] == "x" && slots[1] == "y" && slots[2].isEmpty(), join (slots));

            // x sai, z entra: y mantém o índice; z ocupa o primeiro livre.
            slots = assignMidiSlots (slots, { "y", "z" });
            expect (slots[0] == "z" && slots[1] == "y" && slots[2].isEmpty(), join (slots));

            // x volta: y e z não mudam de lugar.
            slots = assignMidiSlots (slots, { "x", "y", "z" });
            expect (slots[0] == "z" && slots[1] == "y" && slots[2] == "x", join (slots));

            slots = assignMidiSlots (slots, {});
            for (const auto& s : slots)
                expect (s.isEmpty());
        }

        beginTest (L"resolveMidiInput: id existente fica; id sumido acha o único dispositivo de mesmo nome");
        {
            juce::Array<juce::MidiDeviceInfo> devices;
            devices.add (juce::MidiDeviceInfo ("EDRUM", "id-novo"));
            devices.add (juce::MidiDeviceInfo ("Teclado", "id-t1"));
            devices.add (juce::MidiDeviceInfo ("Teclado", "id-t2"));
            expectEquals (resolveMidiInput ("id-t1", "EDRUM", devices), juce::String ("id-t1"), L"id existe: não troca");
            expectEquals (resolveMidiInput ("id-velho", "EDRUM", devices), juce::String ("id-novo"), L"pelo nome");
            expectEquals (resolveMidiInput ("id-velho", "Teclado", devices), juce::String ("id-velho"), L"dois com o nome: não adivinha");
            expectEquals (resolveMidiInput ("id-velho", "Outro", devices), juce::String ("id-velho"), L"desconectado");
            expectEquals (resolveMidiInput ("id-velho", {}, devices), juce::String ("id-velho"), L"sem nome salvo");
            expectEquals (resolveMidiInput ("pc", "EDRUM", devices), juce::String ("pc"));
            expectEquals (resolveMidiInput ({}, "EDRUM", devices), juce::String());
        }

        beginTest (L"no máximo 8; quem continua não é expulso");
        {
            juce::StringArray ten;
            for (int i = 0; i < 10; ++i)
                ten.add ("d" + juce::String (i));
            auto slots = assignMidiSlots (Slots {}, ten);
            int used = 0;
            for (const auto& s : slots)
                used += s.isNotEmpty() ? 1 : 0;
            expectEquals (used, 8);
            expect (slots[7] == "d7" && ! juce::StringArray (join (slots)).contains ("d8"), join (slots));

            juce::StringArray swapped { "d9", "d3" };
            slots = assignMidiSlots (slots, swapped);
            expect (slots[3] == "d3" && slots[0] == "d9", join (slots));
        }
    }
};

static MidiSlotsTest midiSlotsTest;
static TakeFilesTest takeFilesTest;
static MixerTest mixerTest;
static InstrumentTracksTest instrumentTracksTest;

} // namespace bb
