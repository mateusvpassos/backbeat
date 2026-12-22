// Clipes de notas: modelo, quantizar, projeto, tocar pelo motor e virar áudio.
#include "TestHelpers.h"
#include "engine/AudioEngine.h"
#include "rec/DiskWriter.h"
#include "rec/TakeFiles.h"
#include "timeline/EffectRender.h"
#include "timeline/MidiClip.h"
#include "timeline/ProjectJson.h"
#include "timeline/ProjectSession.h"

namespace bb
{

using namespace tl;

class MidiClipTests final : public juce::UnitTest
{
public:
    MidiClipTests() : juce::UnitTest ("Clipes de notas", "Backbeat") {}

    static MidiNote note (SamplePos start, SamplePos length, int n = 60, int velocity = 127)
    {
        return { start, length, (std::uint8_t) n, (std::uint8_t) velocity, 0 };
    }

    static Project withClip (std::vector<MidiNote> notes, SamplePos start, SamplePos length, std::vector<MidiControl> controls = {})
    {
        Project p;
        InstrumentInput in;
        in.kind = InputKind::midi;
        const auto id = addInstrument (p, in, "Synth");
        const auto track = addTrack (p, id, "A");
        placeClip (p, track, makeMidiClip (makeNotes ({ std::move (notes), std::move (controls) }), start, length));
        return p;
    }

    struct Rig
    {
        AudioEngine engine;
        testing::FakeDevice device { 48000.0, 256 };
        testing::GateSynth* synth = nullptr;

        explicit Rig (const Project& p, int latency = 0)
        {
            engine.setOutputLimiterOn (false);
            engine.audioDeviceAboutToStart (&device);
            auto s = std::make_unique<testing::GateSynth> (latency);
            synth = s.get();
            engine.setInstrumentPlugin (0, std::move (s));
            LiveSource src;
            src.kind = SourceKind::instrument;
            engine.setInstrumentInput (0, src);
            engine.setInstrumentMidiInput (0, 1);
            for (int i = 0; i < (int) p.tracks.size(); ++i)
                engine.setTrackRecordSource (i, 0);
            engine.setMidiPlan (makeMidiPlan (p));
        }
        ~Rig() { engine.audioDeviceStopped(); }

        std::vector<float> run (int samples, std::vector<float>* right = nullptr)
        {
            std::vector<float> out;
            while ((int) out.size() < samples)
            {
                float l[256] {}, r[256] {};
                float* outs[] { l, r };
                engine.audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 256, {});
                out.insert (out.end(), l, l + 256);
                if (right != nullptr)
                    right->insert (right->end(), r, r + 256);
            }
            return out;
        }
    };

    void expectGate (const std::vector<float>& out, int from, int to, float value, const juce::String& what)
    {
        for (int i = from; i < to; ++i)
            if (std::abs (out[(size_t) i] - value) > 1.0e-4f)
            {
                expect (false, what + ": amostra " + juce::String (i) + " = " + juce::String (out[(size_t) i]) + ", esperado " + juce::String (value));
                return;
            }
        expect (true);
    }

    void runTest() override
    {
        beginTest ("Take vira notas: fim que falta, nota repetida e controles");
        {
            const auto ev = [] (double t, int a, int b, int c) { TakeEvent e; e.timeSec = t; e.size = 3; e.data[0] = (std::uint8_t) a; e.data[1] = (std::uint8_t) b; e.data[2] = (std::uint8_t) c; return e; };
            const auto m = notesFromEvents ({ ev (0.0, 0x99, 36, 100), ev (0.5, 0x99, 36, 90), ev (0.6, 0x99, 36, 0), ev (0.7, 0xB9, 4, 50), ev (1.0, 0x99, 38, 80) }, 1000);
            expect (m.notes.size() == 3 && m.controls.size() == 1);
            expect (m.notes[0].length == 500 && m.notes[1].length == 100 && m.notes[2].length == 100 && m.notes[0].channel == 9);
        }

        beginTest ("Projeto: notas e controles vao e voltam na versao 5; sem notas segue na 4");
        {
            auto p = withClip ({ note (10, 20, 61, 99) }, 1000, 5000, { { 5, { 0xB0, 4, 77 }, 3 }, { 6, { 0xD0, 12, 0 }, 2 } });
            p.tracks[0].recordNotes = true;
            const auto v = toVar (p);
            expectEquals ((int) v["versao"], 5);
            Project q;
            juce::String error;
            expect (fromVar (juce::JSON::parse (juce::JSON::toString (v)), q, error), error);
            const auto& c = q.tracks[0].clips[0];
            expect (c.isMidi() && c.notes->notes == p.tracks[0].clips[0].notes->notes && c.notes->controls == p.tracks[0].clips[0].notes->controls);
            expect (c.fileLength == midiClipMaxLength && q.tracks[0].recordNotes);
            q.tracks[0].clips.clear();
            expectEquals ((int) toVar (q)["versao"], 4);
        }

        beginTest ("Quantizar pela grade da timeline, com forca e sem sair do clipe");
        {
            // 120 BPM a 48 kHz: 1/16 = 6000. O clipe começa em 1000: a nota 5500 está em 6500.
            auto p = withClip ({ note (5500, 100), note (11800, 100), note (40, 100) }, 1000, 48000);
            const auto id = p.tracks[0].clips[0].id;
            expect (quantizeClip (p, id, 4.0, 1.0f));
            const auto& n = p.tracks[0].clips[0].notes->notes;
            expect (n[0].start == 0 && n[1].start == 5000 && n[2].start == 11000);
            expect (! quantizeClip (p, id, 4.0, 1.0f));
            auto h = withClip ({ note (6200, 100), note (12200, 100) }, 0, 48000);
            expect (quantizeClip (h, h.tracks[0].clips[0].id, 4.0, 0.5f, { 0 }));
            expect (h.tracks[0].clips[0].notes->notes[0].start == 6100 && h.tracks[0].clips[0].notes->notes[1].start == 12200);
        }

        beginTest ("Aparar, dividir e desfazer dividem as notas certas; controle de antes entra no comeco");
        {
            auto p = withClip ({ note (0, 100), note (900, 400), note (2000, 100) }, 0, 3000, { { 10, { 0xB0, 4, 30 }, 3 }, { 20, { 0xB0, 4, 60 }, 3 } });
            expect (splitClip (p, p.tracks[0].clips[0].id, 1000));
            expect (p.tracks[0].clips[0].notes == p.tracks[0].clips[1].notes);
            auto right = p.tracks[0];
            right.clips.erase (right.clips.begin());
            right.clips[0].start = 5000;
            const auto s = trackSequence (right, 3);
            expect (s.size() == 3 && s[0].pos == 5000 && s[0].data[2] == 60 && s[1].pos == 6000 && s[1].isNoteOn() && s[1].track == 3);
            auto left = p.tracks[0];
            left.clips.pop_back();
            const auto l = trackSequence (left, 0);
            expect (l.back().pos == 1000 && l.back().isNoteOff());   // a nota longa acaba no corte
        }

        beginTest (".mid de outro programa: segue o andamento do projeto");
        {
            const auto file = juce::File::createTempFile (".mid");
            TakeEvent on, off;
            on.size = off.size = 3;
            on.timeSec = 1.0;    // a 60 BPM = tempo 2
            off.timeSec = 1.5;
            on.data[0] = 0x90; on.data[1] = 64; on.data[2] = 100;
            off.data[0] = 0x80; off.data[1] = 64;
            expect (takefiles::writeMidiFile (file, { on, off }, 60.0, "x"));
            MidiNotes m;
            expect (readMidiAsNotes (file, 120.0, 48000, m));
            expect (m.notes.size() == 1 && m.notes[0].start == 24000 && m.notes[0].length == 12000);
            file.deleteFile();
        }

        beginTest ("Tocar: nota no lugar exato sem 'ouvir', com latencia, volume e pan");
        {
            for (const int latency : { 0, 300 })
            {
                Rig rig (withClip ({ note (1000, 700, 60, 127) }, 500, 5000), latency);
                rig.engine.setInstrumentGain (0, 0.5f);
                rig.engine.setTrackGain (0, 0.5f);
                rig.engine.setTrackPan (0, -1.0f);
                expect (rig.engine.requestPlayFrom (0));
                std::vector<float> right;
                const auto out = rig.run (4096, &right);
                expectGate (out, 0, 1500, 0.0f, "antes");
                expectGate (out, 1500, 2200, 0.25f, "nota");
                expectGate (out, 2200, 4096, 0.0f, "depois");
                expectGate (right, 0, 4096, 0.0f, "lado direito");
            }
        }

        beginTest ("Comecar no meio, parar e mudar solta a nota");
        {
            Rig rig (withClip ({ note (100, 40000) }, 0, 48000, { { 0, { 0xB0, 4, 90 }, 3 }, { 50, { 0xB0, 64, 127 }, 3 } }));
            expect (rig.engine.requestPlayFrom (80));
            auto out = rig.run (1024);
            expectGate (out, 20, 1024, 1.0f, "soando");
            expect (rig.synth->controllers[4] == 90 && rig.synth->controllers[64] == 127);
            rig.engine.setTrackMute (0, true);
            expectGate (rig.run (512), 0, 512, 0.0f, "mudo");
            rig.engine.requestStop();
            rig.run (512);
            expect (rig.synth->controllers[64] == 0);
            rig.engine.setTrackMute (0, false);
            expect (rig.engine.requestPlayFrom (0));
            rig.run (1024);
            expect (rig.synth->held[60] > 0.0f);
            rig.engine.requestStop();
            expectGate (rig.run (512), 0, 512, 0.0f, "parado");
        }

        beginTest ("Loop: volta exata, sem nota presa, tambem com latencia");
        {
            for (const int latency : { 0, 300 })
            {
                Rig rig (withClip ({ note (100, 200), note (900, 5000) }, 0, 10000), latency);
                rig.engine.setLoop (0, 1000, true);
                expect (rig.engine.requestPlayFrom (0));
                const auto out = rig.run (5120);
                // Primeira volta com latência: o plugin não tem como soar antes de 300 amostras.
                for (int k = latency > 0 ? 1 : 0; k < 5; ++k)
                {
                    const int o = 1000 * k;
                    expectGate (out, o, o + 100, 0.0f, "inicio");
                    expectGate (out, o + 100, o + 300, 1.0f, "nota 1");
                    expectGate (out, o + 300, o + 900, 0.0f, "meio");
                    expectGate (out, o + 900, o + 1000, 1.0f, "nota 2 cortada na volta");
                }
            }
        }

        beginTest ("Editar tocando: o plano novo vale na hora e nada fica preso");
        {
            Rig rig (withClip ({ note (0, 40000, 60) }, 0, 48000));
            expect (rig.engine.requestPlayFrom (0));
            rig.run (1024);
            rig.engine.setMidiPlan (makeMidiPlan (withClip ({ note (2048, 1000, 62) }, 0, 48000)));
            const auto out = rig.run (3072);
            expectGate (out, 0, 1024, 0.0f, "nota velha solta");
            expectGate (out, 1024, 2024, 1.0f, "nota nova");
            for (int i = 0; i < 50; ++i)   // trocar muitas vezes sem o áudio rodar não vaza nem trava
                rig.engine.setMidiPlan (makeMidiPlan (withClip ({ note (0, 10) }, 0, 100)));
            rig.engine.setMidiPlan (nullptr);
            rig.run (512);
            expect (rig.synth->held[62] == 0.0f);
        }

        beginTest ("Teclado sem 'ouvir' continua mudo com clipe no canal; nota da tela toca");
        {
            Rig rig (withClip ({ note (100000, 10) }, 0, 200000));
            MidiEvent e;
            e.data[0] = 0x90; e.data[1] = 50; e.data[2] = 127;
            e.size = 3;
            e.device = 1;
            rig.engine.pushMidi (e);
            expectGate (rig.run (512), 0, 512, 0.0f, "teclado");
            rig.engine.pushTargetedNote (0, 70, 127, true);
            expectGate (rig.run (512), 256, 512, 1.0f, "tela");
        }

        beginTest ("Gravar no mesmo instrumento: audio sem o clipe; gravando notas o clipe toca e nao vai para o .mid");
        {
            const auto file = juce::File::createTempFile (".wav");
            for (const bool notes : { false, true })
            {
                auto p = withClip ({ note (0, 4000) }, 0, 5000);
                addTrack (p, p.instruments[0].id, "B");
                Rig rig (p);
                rig.engine.setTrackRecordsNotes (1, notes);
                juce::String error;
                {
                    auto writer = DiskWriter::createWav (file, 48000.0, 2, 24, 2.0, error);
                    RecordTargets targets;
                    targets.trackWriters[1] = writer.get();
                    expect (rig.engine.requestRecord (targets));
                    MidiEvent e;
                    e.data[0] = 0x90; e.data[1] = 50; e.data[2] = 127;
                    e.size = 3;
                    e.device = 1;
                    rig.engine.pushMidi (e);
                    rig.run (1024);
                    expect ((rig.synth->held[60] > 0.0f) == notes);
                    expect (rig.synth->held[50] > 0.0f);
                    rig.engine.requestStop();
                    rig.run (256);
                }
                int recorded = 0;
                TimedMidi t;
                while (rig.engine.popRecordedMidi (t))
                {
                    ++recorded;
                    expectEquals ((int) t.data[1], 50);
                }
                expectEquals (recorded, 1);
            }
            file.deleteFile();
        }

        beginTest ("Gravar como notas: o take vira clipe de notas; sem nota fica o audio; e exportar troca notas por audio");
        {
            const auto root = juce::File::createTempFile ("bb-notas");
            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            expect (session.create (root, 48000, error), error);
            juce::String a, b;
            editor.apply ("x", [&] (Project& p)
            {
                InstrumentInput in;
                in.kind = InputKind::midi;
                const auto id = addInstrument (p, in, "S");
                a = addTrack (p, id, "A");
                b = addTrack (p, id, "B");
                findTrack (p, a)->recordNotes = findTrack (p, b)->recordNotes = true;
                return true;
            });
            const auto dir = session.nextTakeDir();
            dir.createDirectory();
            for (const auto* n : { "a.wav", "b.wav" })
                testing::writeConstantWav (dir.getChildFile (n), 2, 48000, 0.1f, 0.1f, 48000);
            TakeEvent on, off;
            on.size = off.size = 3;
            on.timeSec = 0.25;
            off.timeSec = 0.5;
            on.data[0] = 0x90; on.data[1] = 40; on.data[2] = 99;
            off.data[0] = 0x80; off.data[1] = 40;
            expect (takefiles::writeMidiFile (dir.getChildFile ("a.mid"), { on, off }, 120.0, "a"));
            Recorder::Take take;
            take.folder = dir;
            take.timelineStart = 4800;
            take.files.emplace_back (a, dir.getChildFile ("a.wav"));
            take.files.emplace_back (b, dir.getChildFile ("b.wav"));
            session.addRecordedTake (take);
            const auto& p = editor.project();
            const auto& notes = findTrack (p, a)->clips;
            expect (notes.size() == 1 && notes[0].isMidi() && notes[0].start == 4800 && notes[0].length == 48000);
            if (! notes.empty() && notes[0].isMidi())
                expect (notes[0].notes->notes.size() == 1 && std::abs (notes[0].notes->notes[0].start - 12000) < 60);
            expect (findTrack (p, b)->clips.size() == 1 && ! findTrack (p, b)->clips[0].isMidi());

            auto copy = *findTrack (p, a);
            replaceNotesWithAudio (copy, "C:/x.wav", 4800, 50000);
            expect (copy.clips.size() == 1 && ! copy.clips[0].isMidi() && copy.clips[0].length == 50000 && ! hasMidiClips (copy));
            root.deleteRecursively();
        }

        beginTest ("Virar audio: igual ao que toca, com latencia descontada e ganhos");
        {
            const auto p = withClip ({ note (1000, 700) }, 500, 3000);
            EffectChain chain;
            chain.push_back (std::make_unique<testing::GateSynth> (300));
            chain.push_back (std::make_unique<testing::GainDelayEffect> (0.5f, 700));
            EffectRenderJob j;
            j.dest = juce::File::createTempFile (".wav");
            j.notes = trackSequence (p.tracks[0], 0);
            j.timelineStart = 500;
            j.length = 3000;
            j.gainR = 0.5f;
            const auto r = renderEffects (j, chain);
            expect (r.ok && r.length == 3000, r.error);
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (j.dest), true));
            expect (reader != nullptr);
            if (reader != nullptr)
            {
                juce::AudioBuffer<float> b (2, 3000);
                reader->read (&b, 0, 3000, 0, true, true);
                expect (b.getSample (0, 999) == 0.0f && b.getSample (0, 1000) == 0.5f && b.getSample (0, 1699) == 0.5f && b.getSample (0, 1700) == 0.0f);
                expect (b.getSample (1, 1200) == 0.25f);
            }
            reader.reset();
            j.dest.deleteFile();
        }
    }
};

static MidiClipTests midiClipTests;

} // namespace bb
