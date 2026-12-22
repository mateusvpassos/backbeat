// Gravação segura: queda no meio do take, disco cheio, pouco espaço e sinal baixo.

#include "TestHelpers.h"
#include "engine/AudioEngine.h"
#include "rec/TakeRecovery.h"
#include "timeline/ProjectSession.h"

namespace bb
{

namespace
{
    constexpr double rate = 48000.0;
    constexpr int block = 480;

    juce::int64 wavLength (const juce::File& f)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
        return r != nullptr ? r->lengthInSamples : -1;
    }

    // Disco que enche depois de `limit` bytes.
    class FullDisk final : public juce::OutputStream
    {
    public:
        FullDisk (const juce::File& f, juce::int64 max) : out (f), limit (max) {}
        void flush() override { out.flush(); }
        bool setPosition (juce::int64 p) override { return out.setPosition (p); }
        juce::int64 getPosition() override { return out.getPosition(); }
        bool write (const void* d, size_t n) override
        {
            return out.getPosition() + (juce::int64) n <= limit && out.write (d, n);
        }

    private:
        juce::FileOutputStream out;
        const juce::int64 limit;
    };

    // Motor com a entrada 0 (mono, valor constante) no canal 0, gravada pela faixa 0.
    struct InputRig
    {
        InputRig()
        {
            engine.audioDeviceAboutToStart (&device);
            LiveSource src;
            src.kind = tl::SourceKind::input;
            src.left = 0;
            engine.setInstrumentInput (0, src);
            engine.setTrackRecordSource (0, 0);
        }
        ~InputRig() { engine.audioDeviceStopped(); }

        void run (int blocks, float level)
        {
            std::vector<float> in ((size_t) block, level);
            const float* inputs[] { in.data() };
            juce::AudioBuffer<float> out (2, block);
            for (int i = 0; i < blocks; ++i)
                engine.audioDeviceIOCallbackWithContext (inputs, 1, out.getArrayOfWritePointers(), 2, block, {});
        }

        testing::FakeDevice device { rate, block };
        AudioEngine engine;
    };

    Recorder::Metadata inputMeta (const juce::String& trackId)
    {
        Recorder::Metadata meta;
        meta.tracks.push_back ({ trackId, "Guitarra", 0, tl::inputSource (0), {}, {}, {} });
        return meta;
    }

    void pollUntilIdle (Recorder& rec, InputRig& rig)
    {
        for (int i = 0; i < 400 && rec.getState() != Recorder::State::idle; ++i)
        {
            rig.run (1, 0.0f);
            rec.poll();
            juce::Thread::sleep (2);
        }
    }

    void copyTake (const juce::File& from, const juce::File& to)   // foto do disco no instante da queda
    {
        to.deleteRecursively();
        from.copyDirectoryTo (to);
    }
}

class TakeRecoveryTests final : public juce::UnitTest
{
public:
    TakeRecoveryTests() : juce::UnitTest (L"Gravação segura", "gravacao") {}

    void runTest() override
    {
        const auto root = juce::File::createTempFile ("bb-seguro");
        root.createDirectory();

        beginTest (L"cabeçalho atualizado durante a gravação; repairWav recupera o resto");
        for (const int channels : { 1, 2 })
        {
            juce::String error;
            const auto file = root.getChildFile ("vivo.wav"), crash = root.getChildFile ("queda.wav");
            auto w = DiskWriter::createWav (file, rate, channels, 24, 10.0, error);
            std::vector<float> data (4801, 0.25f);
            const float* ch[] { data.data(), data.data() };
            for (int i = 0; i < 45; ++i)   // ~4,5 s em pedaços ímpares
            {
                w->write (ch, 2, (int) data.size());
                juce::Thread::sleep (6);
            }
            for (int i = 0; i < 200 && w->getWrittenSamples() < 45u * 4801u; ++i)
                juce::Thread::sleep (5);
            file.copyFileTo (crash);
            expect (wavLength (crash) >= (juce::int64) (rate * 2.0), L"legível mesmo sem conserto");
            expect (takerecovery::repairWav (crash));
            const auto repaired = wavLength (crash);
            expect (repaired >= 45 * 4801 - 16384 && repaired <= 45 * 4801, juce::String (repaired));
            w->finish();
            const auto closed = wavLength (file);
            expectEquals (closed, (juce::int64) (45 * 4801));
            expect (takerecovery::repairWav (file));
            expectEquals (wavLength (file), closed, L"arquivo inteiro não muda de tamanho");
            expect (w->getPeak() > 0.24f && w->getPeak() < 0.26f);
        }

        beginTest (L"repairWav recusa o que não é WAV");
        {
            const auto f = root.getChildFile ("lixo.wav");
            f.replaceWithText ("isto nao e um wav, so texto comprido o bastante");
            expect (! takerecovery::repairWav (f));
            expect (! takerecovery::repairWav (root.getChildFile ("nao-existe.wav")));
        }

        beginTest (L"queda no meio: abrir o projeto põe o take no lugar, com desfazer, uma vez só");
        {
            const auto folder = root.getChildFile ("Ensaio"), copy = root.getChildFile ("foto");
            juce::String error, trackId;
            {
                tl::ProjectEditor editor;
                tl::ProjectSession session (editor);
                expect (session.create (folder, (int) rate, error), error);
                editor.apply ("faixa", [&] (tl::Project& p)
                {
                    trackId = tl::addTrack (p, {}, "Guitarra");
                    return true;
                });
                expect (session.saveNow (error), error);

                InputRig rig;
                Recorder rec (rig.engine);
                const auto dir = session.nextTakeDir();
                expect (rec.startRecording (dir, inputMeta (trackId), 24000, error), error);
                for (int i = 0; i < 300; ++i)
                {
                    rig.run (1, 0.5f);
                    rec.poll();
                    juce::Thread::sleep (1);
                }
                juce::Thread::sleep (50);
                copyTake (dir, copy);
                rec.stop();
                pollUntilIdle (rec, rig);
                expect (takerecovery::findInterrupted (session.audioDir()).size() == 1, L"marcador fica até o projeto ser salvo");
                copyTake (copy, dir);
            }

            tl::ProjectEditor editor;
            tl::ProjectSession session (editor);
            expect (session.open (folder, error), error);
            expect (session.recoverInterruptedTakes() == juce::StringArray { "take-1" });
            const auto* track = tl::findTrack (editor.project(), trackId);
            expect (track != nullptr && track->clips.size() == 1);
            if (track != nullptr && track->clips.size() == 1)
            {
                expectEquals ((juce::int64) track->clips[0].start, (juce::int64) 24000);
                expect (track->clips[0].length > 130000 && track->clips[0].length <= 144000, juce::String (track->clips[0].length));
                expectEquals (track->clips[0].file, juce::String ("take-1/Guitarra.wav"));
            }
            expect (session.recoverInterruptedTakes().isEmpty(), L"já recuperado");
            editor.undo();
            expect (tl::findTrack (editor.project(), trackId)->clips.empty());
            expect (folder.getChildFile ("audio/take-1/Guitarra.wav").existsAsFile(), L"desfazer não apaga o áudio");
        }

        beginTest (L"diário das notas vira .mid na recuperação");
        {
            const auto dir = root.getChildFile ("notas/take-2");
            dir.createDirectory();
            Recorder::Metadata meta;
            meta.tracks.push_back ({ "t", "Bateria", 3, tl::instrumentSource(), {}, {}, {} });
            expect (takerecovery::writeMarker (dir, meta, 0, rate));
            testing::writeConstantWav (dir.getChildFile ("Bateria.wav"), 2, 96000, 0.1f, 0.1f, rate);
            TimedMidi e;
            e.samplePos = 48000;
            e.size = 3;
            e.slot = 3;
            e.data[0] = 0x99; e.data[1] = 38; e.data[2] = 100;
            takerecovery::midiLogFile (dir).replaceWithText (takerecovery::midiLogLine (e) + "3 500");
            Recorder::Take take;
            expect (takerecovery::rebuild (dir, take));
            const auto events = takefiles::readMidiFile (dir.getChildFile ("Bateria.mid"));
            expect (! events.empty() && events[0].data[1] == 38 && std::abs (events[0].timeSec - 1.0) < 0.002);
        }

        beginTest (L"disco cheio: para, avisa e o que coube abre");
        {
            InputRig rig;
            Recorder rec (rig.engine);
            juce::StringArray errors;
            rec.onMessage = [&] (const juce::String& t, bool isError) { if (isError) errors.add (t); };
            rec.openStream = [] (const juce::File& f) { return std::make_unique<FullDisk> (f, 100000); };
            const auto dir = root.getChildFile ("cheio");
            juce::String error;
            expect (rec.startRecording (dir, inputMeta ("t"), 0, error), error);
            for (int i = 0; i < 400 && rec.getState() == Recorder::State::recording; ++i)
            {
                rig.run (1, 0.5f);
                rec.poll();
                juce::Thread::sleep (2);
            }
            expect (rec.getState() != Recorder::State::recording, L"parou sozinho");
            pollUntilIdle (rec, rig);
            expect (errors.size() == 1 && errors[0].contains ("disco"), errors.joinIntoString ("|"));
            const auto length = wavLength (dir.getChildFile ("Guitarra.wav"));
            expect (length > 20000 && length < 34000, juce::String (length));
        }

        beginTest (L"pouco espaço: recusa abaixo de 1 min e não deixa pasta; avisa abaixo de 10");
        {
            InputRig rig;
            Recorder rec (rig.engine);
            juce::StringArray errors;
            rec.onMessage = [&] (const juce::String& t, bool isError) { if (isError) errors.add (t); };
            const auto dir = root.getChildFile ("pouco");
            juce::String error;
            rec.freeSpace = [] (const juce::File&) { return (juce::int64) 1000000; };
            expect (! rec.startRecording (dir, inputMeta ("t"), 0, error));
            expect (error.isNotEmpty() && ! dir.exists());
            rec.freeSpace = [] (const juce::File&) { return (juce::int64) (5 * 60 * rate * 3); };
            expect (rec.startRecording (dir, inputMeta ("t"), 0, error), error);
            expectEquals (errors.size(), 1);
            rec.stop();
            pollUntilIdle (rec, rig);
        }

        beginTest (L"sinal baixo avisa; sinal bom não");
        for (const float level : { 0.02f, 0.3f })
        {
            InputRig rig;
            Recorder rec (rig.engine);
            juce::StringArray errors;
            rec.onMessage = [&] (const juce::String& t, bool isError) { if (isError) errors.add (t); };
            const auto dir = root.getChildFile ("nivel" + juce::String (level));
            juce::String error;
            expect (rec.startRecording (dir, inputMeta ("t"), 0, error), error);
            rig.run (50, level);
            rec.stop();
            pollUntilIdle (rec, rig);
            expectEquals (errors.size(), level < 0.1f ? 1 : 0, errors.joinIntoString ("|"));
        }

        root.deleteRecursively();
    }
};

static TakeRecoveryTests takeRecoveryTests;

} // namespace bb
