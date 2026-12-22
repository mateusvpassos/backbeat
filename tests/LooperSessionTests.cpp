// LooperSession com o AudioEngine num dispositivo falso e entrada sintética no slot de origem: primeiro loop
// (livre, sincronizado, compassos, contagem, esperar som), loop 2× armado na volta, overdub com desfazer/refazer,
// aparar tocando, faixa de origem apagada e salvar/reabrir o projeto.

#include "LegacySourceHelpers.h"
#include "engine/AudioEngine.h"
#include "looper/LayerFiles.h"
#include "looper/LooperSession.h"
#include "timeline/ProjectEditor.h"
#include "timeline/ProjectSession.h"
#include "TestHelpers.h"

#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace bb::testing
{

namespace
{
    using looper::LoopState;
    using looper::Pos;

    constexpr double rate = 48000.0;
    constexpr int block = 480;          // divide 1 s e 1 compasso a 120 BPM (96000)
    constexpr Pos bar = 96000;          // 120 BPM, 4/4

    float ramp (int pos) { return float ((pos % 1000) + 1) * 1.0e-4f; }

    struct SessionRig
    {
        SessionRig()
        {
            engine.audioDeviceAboutToStart (&device);
            addInputTrack();
            session = std::make_unique<looper::LooperSession> (engine, editor);
        }
        ~SessionRig()
        {
            session.reset();
            engine.audioDeviceStopped();
        }

        void addInputTrack()
        {
            editor.apply ("faixa", [this] (tl::Project& p)
            {
                trackId = tl::addTrack (p, tl::inputSource (0), "Guitarra");
                instrumentId = tl::findTrack (p, trackId)->instrumentId;
                return true;
            });
            engine.setInstrumentInput (0, { tl::SourceKind::input, 0, -1, -1 });
        }

        LooperEngine& looper() { return engine.getLooper(); }
        looper::LooperSession& s() { return *session; }
        looper::LoopInfo info (int i) { return session->loops()[(size_t) i]; }

        // Blocos com a entrada `input(posição global)` no canal 1; poll depois de cada bloco (como o timer).
        void run (int blocks, bool doPoll = true)
        {
            std::vector<float> in ((size_t) block);
            juce::AudioBuffer<float> out (2, block);
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < block; ++i)
                    in[(size_t) i] = input (rendered + i);
                const float* inputs[] = { in.data() };
                out.clear();
                engine.audioDeviceIOCallbackWithContext (inputs, 1, out.getArrayOfWritePointers(), 2, block, {});
                outL.insert (outL.end(), out.getReadPointer (0), out.getReadPointer (0) + block);
                rendered += block;
                if (doPoll)
                    session->poll();
            }
        }
        void runUntilClock (Pos c) { while (looper().clock() < c) run (1); }

        // Primeiro loop livre de `length` amostras gravado desde o relógio 0 (relógio = posição renderizada).
        int recordFirst (Pos length)
        {
            s().setSync (false);
            const int i = s().addLoop();
            s().setSource (i, instrumentId);
            s().press (i);
            runUntilClock (length);
            s().press (i);
            s().poll();
            return i;
        }

        FakeDevice device { rate, block };
        AudioEngine engine;
        tl::ProjectEditor editor;
        std::unique_ptr<looper::LooperSession> session;
        juce::String trackId, instrumentId;
        std::function<float (int)> input = ramp;
        std::vector<float> outL;
        int rendered = 0;
    };

    bool mixMatches (const juce::AudioBuffer<float>& mix, const std::function<float (int)>& want)
    {
        for (int k = 0; k < mix.getNumSamples(); ++k)
            if (mix.getSample (0, k) != want (k) || mix.getSample (1, k) != want (k))
                return false;
        return true;
    }
}

class LooperSessionTests final : public juce::UnitTest
{
public:
    LooperSessionTests() : juce::UnitTest ("LooperSession", "Backbeat") {}

    void runTest() override
    {
        beginTest (L"primeiro loop livre de 1 s fecha com 48000 amostras e passa a tocar");
        {
            SessionRig rig;
            rig.s().setSync (false);
            const int i = rig.s().addLoop();
            expectEquals (i, 0);
            rig.s().press (i);
            expect (rig.info (i).state == LoopState::empty, "sem instrumento de origem não grava");

            rig.s().setSource (i, rig.instrumentId);
            rig.s().press (i);
            expect (rig.info (i).state == LoopState::recording);
            rig.runUntilClock (48000);
            rig.s().press (i);
            rig.s().poll();
            expect (rig.info (i).state == LoopState::playing);
            expectEquals (rig.s().masterLength(), Pos (48000));
            expectEquals (rig.info (i).layers, 1);
            const auto mix = rig.s().mixOf (i);
            expectEquals (mix.getNumSamples(), 48000);
            expect (mixMatches (mix, ramp), "camada = entrada do relógio 0 a 48000");

            rig.run (10);
            expect (rig.s().playing() && rig.looper().isPlaying());
            const int last = rig.rendered - 1;
            expectWithinAbsoluteError (rig.outL.back(), mix.getSample (0, last % 48000) * 0.9f, 1.0e-6f);
        }

        beginTest (L"sincronizado a 120 BPM: arredonda para compassos inteiros");
        {
            SessionRig rig;
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.instrumentId);
            rig.s().press (i);
            rig.runUntilClock (bar * 13 / 10);   // 1,3 compasso -> 1
            rig.s().press (i);
            rig.s().poll();
            expect (rig.info (i).state == LoopState::playing);
            expectEquals (rig.s().masterLength(), bar);

            SessionRig up;
            const int j = up.s().addLoop();
            up.s().setSource (j, up.instrumentId);
            up.s().press (j);
            up.runUntilClock (bar * 16 / 10);    // 1,6 compasso -> 2: espera chegar ao fim
            up.s().press (j);
            up.s().poll();
            expect (up.info (j).state == LoopState::recording);
            expectEquals (up.s().masterLength(), 2 * bar);
            up.runUntilClock (2 * bar);
            expect (up.info (j).state == LoopState::playing);
            expect (mixMatches (up.s().mixOf (j), ramp));
        }

        beginTest (L"compassos = 1: o primeiro loop fecha sozinho em 1 compasso");
        {
            SessionRig rig;
            rig.s().setBars (1);
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.instrumentId);
            rig.s().press (i);
            rig.runUntilClock (bar - block);
            expect (rig.info (i).state == LoopState::recording);
            rig.runUntilClock (bar);
            expect (rig.info (i).state == LoopState::playing);
            expectEquals (rig.s().masterLength(), bar);
        }

        beginTest (L"contagem: 1 compasso de clique (metrônomo desligado) antes do primeiro loop");
        {
            SessionRig rig;
            rig.s().setCountIn (true);
            rig.s().setBars (1);
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.instrumentId);
            rig.s().press (i);
            expect (rig.info (i).state == LoopState::armed);
            expectEquals (rig.info (i).recordStart, bar);
            rig.runUntilClock (bar);
            expect (rig.info (i).state == LoopState::recording);
            expectEquals (rig.looper().anchor(), bar, L"o loop começa depois da contagem");

            float countInPeak = 0, afterPeak = 0;
            for (int k = 0; k < (int) bar; ++k)
                countInPeak = juce::jmax (countInPeak, std::abs (rig.outL[(size_t) k]));
            rig.runUntilClock (bar + 24000);
            for (int k = (int) bar; k < (int) bar + 24000; ++k)
                afterPeak = juce::jmax (afterPeak, std::abs (rig.outL[(size_t) k]));
            expect (countInPeak > 0.05f, "clique na contagem");
            expectEquals (afterPeak, 0.0f, L"sem clique depois da contagem");

            rig.runUntilClock (2 * bar);
            expect (rig.info (i).state == LoopState::playing);
            expectEquals (rig.s().masterLength(), bar);
            expect (mixMatches (rig.s().mixOf (i), [] (int k) { return ramp ((int) bar + k); }));
        }

        beginTest (L"segundo loop 2×: arma, começa na próxima volta e fecha com 2× o mestre, alinhado");
        {
            SessionRig rig;
            const int a = rig.recordFirst (48000);
            rig.run (30);
            const int b = rig.s().addLoop();
            rig.s().setSource (b, rig.instrumentId);
            rig.s().setMult (a, 2);
            expectEquals (rig.info (a).mult, 1, L"múltiplo só com o loop vazio");
            rig.s().setMult (b, 2);
            rig.s().press (b);
            expect (rig.info (b).state == LoopState::armed);
            expectEquals (rig.info (b).recordStart, Pos (96000), L"próxima volta do mestre");
            rig.runUntilClock (96000 + block);
            expect (rig.info (b).state == LoopState::recording);
            rig.runUntilClock (192000 - block);
            expect (rig.info (b).state == LoopState::recording);
            rig.runUntilClock (192000);
            expect (rig.info (b).state == LoopState::playing);
            const auto mix = rig.s().mixOf (b);
            expectEquals (mix.getNumSamples(), 96000);
            expect (mixMatches (mix, [] (int k) { return ramp (96000 + k); }), L"fase comum: mix[(t - âncora) mod 2L]");
            expectEquals (rig.s().masterLength(), Pos (48000));
        }

        beginTest (L"overdub adiciona camada; desfazer volta, refazer refaz; desfazer a única camada zera o mestre");
        {
            SessionRig rig;
            const int i = rig.recordFirst (48000);
            expectEquals (rig.looper().clock(), Pos (48000));
            rig.s().press (i);
            expect (rig.info (i).state == LoopState::overdub);
            rig.run (50);
            rig.s().press (i);
            rig.s().poll();
            expect (rig.info (i).state == LoopState::playing);
            expectEquals (rig.info (i).layers, 2);
            const int k = 10000;
            expectWithinAbsoluteError (rig.s().mixOf (i).getSample (0, k), ramp (k) + ramp (48000 + k), 1.0e-6f);

            expect (rig.s().undo());
            expectEquals (rig.info (i).layers, 1);
            expectEquals (rig.s().mixOf (i).getSample (0, k), ramp (k));
            expect (rig.s().redo());
            expectEquals (rig.info (i).layers, 2);
            expectWithinAbsoluteError (rig.s().mixOf (i).getSample (0, k), ramp (k) + ramp (48000 + k), 1.0e-6f);

            expect (rig.s().undo());
            expect (rig.s().undo());
            expectEquals (rig.info (i).layers, 0);
            expect (rig.info (i).state == LoopState::empty);
            expectEquals (rig.s().masterLength(), Pos (0));
            expect (! rig.s().playing());
            expect (! rig.s().redo(), "sem mestre não refaz");
        }

        beginTest (L"esperar som: a gravação começa 30 ms antes do pulso");
        {
            SessionRig rig;
            const int pulseAt = 30000;
            rig.input = [pulseAt] (int pos) { return pos >= pulseAt ? 0.5f : 0.0f; };
            rig.s().setSync (false);
            rig.s().setWaitForSound (true, -36.0f);
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.instrumentId);
            rig.run (10);
            const int pressedAt = rig.rendered;   // o relógio parado (0) começa a andar no próximo bloco
            rig.s().press (i);
            expect (rig.info (i).state == LoopState::armed && rig.info (i).waitingForSound);
            rig.run (40);
            expect (rig.info (i).state == LoopState::armed, "silêncio: continua esperando");
            rig.runUntilClock (pulseAt - pressedAt + block);
            expect (rig.info (i).state == LoopState::recording);
            const Pos want = pulseAt - pressedAt - 1440;
            expect (std::abs (rig.looper().anchor() - want) <= block, L"âncora = pulso - 30 ms (±1 bloco)");
            expectEquals (rig.info (i).recordStart, rig.looper().anchor());

            rig.runUntilClock (want + 48000);
            rig.s().press (i);
            rig.s().poll();
            expect (rig.info (i).state == LoopState::playing);
            const auto mix = rig.s().mixOf (i);
            const int pulse = (int) (pulseAt - pressedAt - rig.looper().anchor());
            expectEquals (mix.getSample (0, pulse - 1), 0.0f);
            expectEquals (mix.getSample (0, pulse), 0.5f);
        }

        beginTest (L"aparar tocando: muda o tamanho, ajusta a âncora e segue sem pular; desfazer volta");
        {
            SessionRig rig;
            const int i = rig.recordFirst (48000);
            rig.run (20);
            expect (rig.s().beginTrim());
            rig.s().setTrim (12000, 24000);
            expect (rig.s().applyTrim());
            expectEquals (rig.s().masterLength(), Pos (24000));
            expectEquals (rig.looper().anchor(), Pos (12000));
            const auto mix = rig.s().mixOf (i);
            expectEquals (mix.getNumSamples(), 24000);
            expect (mixMatches (mix, [] (int k) { return ramp (12000 + k); }));

            rig.run (20);
            const Pos t = rig.rendered - 1;
            expectWithinAbsoluteError (rig.outL.back(), mix.getSample (0, (int) looper::phase (t, 12000, 24000)) * 0.9f, 1.0e-6f);

            expect (rig.s().undo(), "desfazer aparar");
            expectEquals (rig.s().masterLength(), Pos (48000));
            expectEquals (rig.looper().anchor(), Pos (0));
            expectEquals (rig.info (i).layers, 1);
            expect (mixMatches (rig.s().mixOf (i), ramp));
        }

        beginTest (L"instrumento de origem apagado com loop armado: volta a vazio; o outro segue tocando");
        {
            SessionRig rig;
            const int a = rig.recordFirst (48000);
            rig.run (5);
            const int b = rig.s().addLoop();
            rig.s().setSource (b, rig.instrumentId);
            rig.s().press (b);
            expect (rig.info (b).state == LoopState::armed);
            const auto id = rig.instrumentId;
            rig.editor.apply ("apagar", [id] (tl::Project& p) { return tl::removeInstrument (p, id); });
            rig.run (1);
            expect (rig.info (b).state == LoopState::empty);
            expect (rig.info (a).state == LoopState::playing);
            expect (rig.s().playing());
            rig.s().press (b);
            expect (rig.info (b).state == LoopState::empty, "sem instrumento não grava");
        }

        beginTest (L"parar descarta o primeiro loop gravando");
        {
            SessionRig rig;
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.instrumentId);
            rig.s().press (i);
            rig.run (20);
            rig.s().togglePlay();
            expect (rig.info (i).state == LoopState::empty);
            expect (! rig.s().playing());
            expectEquals (rig.s().masterLength(), Pos (0));
        }

        beginTest (L"salvar e reabrir: JSON + WAVs restauram loops; camada sem uso é apagada");
        {
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("looper-teste", "");
            {
                SessionRig rig;
                tl::ProjectSession project (rig.editor);
                juce::String error;
                expect (project.create (dir, 48000, error), error);
                rig.addInputTrack();
                rig.s().store (project.audioDir());   // pasta das camadas
                project.beforeSave = [&] { rig.s().store (project.audioDir()); };
                project.setLooperAttached (true);

                const int a = rig.recordFirst (48000);
                rig.s().press (a);
                rig.run (50);
                rig.s().press (a);
                rig.s().poll();
                expectEquals (rig.info (a).layers, 2);
                expect (rig.s().undo());
                rig.s().setGain (a, 1.1f);
                const int b = rig.s().addLoop();
                rig.s().setSource (b, rig.instrumentId);
                rig.s().setMult (b, 2);
                rig.s().setGain (b, 0.5f);
                rig.s().setMute (b, true);
                rig.s().rename (b, "Baixo");
                expect (rig.s().flushWrites());

                const auto audio = project.audioDir();
                expect (audio.getChildFile (looper::layerFileName (rig.info (a).id, 2)).existsAsFile(), "camada gravada na hora");
                expect (project.saveNow (error), error);
                expect (rig.s().flushWrites());
                expect (audio.getChildFile (looper::layerFileName (rig.info (a).id, 1)).existsAsFile());
                expect (! audio.getChildFile (looper::layerFileName (rig.info (a).id, 2)).existsAsFile(), "camada desfeita apagada");
                savedMix = rig.s().mixOf (a);
                saved = rig.s().loops();
            }

            SessionRig rig;
            tl::ProjectEditor editor;
            tl::ProjectSession project (editor);
            juce::String error;
            expect (project.open (dir, error), error);
            rig.session.reset();
            looper::LooperSession s (rig.engine, editor);
            s.load (project.audioDir());
            const auto loops = s.loops();
            expectEquals ((int) loops.size(), 2);
            expectEquals (s.masterLength(), Pos (48000));
            expect (! s.sync());
            for (size_t k = 0; k < loops.size() && k < saved.size(); ++k)
            {
                expectEquals (loops[k].id, saved[k].id);
                expectEquals (loops[k].name, saved[k].name);
                expect (loops[k].colour == saved[k].colour);
                expectEquals (loops[k].sourceInstrumentId, saved[k].sourceInstrumentId);
                expectEquals (loops[k].mult, saved[k].mult);
                expectWithinAbsoluteError (loops[k].gain, saved[k].gain, 1.0e-6f);
                expect (loops[k].muted == saved[k].muted);
                expectEquals (loops[k].layers, saved[k].layers);
            }
            expect (loops[0].state == LoopState::playing && loops[1].state == LoopState::empty);
            expectEquals (loops[1].name, juce::String ("Baixo"));
            const auto mix = s.mixOf (0);
            expect (mix.getNumSamples() == savedMix.getNumSamples()
                    && mixMatches (mix, [this] (int k) { return savedMix.getSample (0, k); }), "mesmas amostras (float 32)");
            dir.deleteRecursively();
        }

        beginTest (L"salvar sem o looper ligado nunca apaga camadas");
        {
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("looper-teste", "");
            tl::ProjectEditor editor;
            tl::ProjectSession project (editor);
            juce::String error;
            expect (project.create (dir, 48000, error), error);
            const auto layer = project.audioDir().getChildFile ("looper/abc-1.wav");
            juce::AudioBuffer<float> one (2, 100);
            one.clear();
            expect (looper::writeLayerWav (layer, one, rate));
            expect (project.saveNow (error), error);
            expect (layer.existsAsFile(), L"sem dono do looper: fica");
            project.setLooperAttached (true);
            expect (project.saveNow (error), error);
            expect (! layer.existsAsFile(), L"com o looper ligado e sem uso: apagada");
            dir.deleteRecursively();
        }

        beginTest (L"falha ao gravar camada: avisa no poll e o próximo store tenta de novo");
        {
            const auto blocker = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("looper-bloqueio", ".txt");
            expect (blocker.replaceWithText ("x"));
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("looper-teste", "");
            SessionRig rig;
            juce::StringArray errors;
            rig.s().onError = [&errors] (const juce::String& m) { errors.add (m); };
            const int i = rig.recordFirst (48000);
            rig.s().store (blocker);   // "pasta" que é um arquivo: não dá para criar looper/
            expect (rig.s().flushWrites());
            rig.s().poll();
            expectEquals (errors.size(), 1);
            rig.s().store (dir);
            expect (rig.s().flushWrites());
            rig.s().poll();
            expectEquals (errors.size(), 1);
            expect (dir.getChildFile (looper::layerFileName (rig.info (i).id, 1)).existsAsFile(), "gravada na nova tentativa");
            blocker.deleteFile();
            dir.deleteRecursively();
        }

        beginTest (L"para a timeline: faixa por loop, 4 clipes a partir do cursor, um desfazer, vazio ignorado, limite de faixas");
        {
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("looper-teste", "");
            SessionRig rig;
            tl::ProjectSession project (rig.editor);
            juce::String error;
            expect (project.create (dir, 48000, error), error);
            rig.addInputTrack();
            rig.s().store (project.audioDir());
            const int a = rig.recordFirst (48000);
            const int b = rig.s().addLoop();
            rig.s().rename (b, "Segundo");
            rig.s().setSource (b, rig.instrumentId);
            rig.s().setMult (b, 2);
            rig.s().press (b);
            rig.runUntilClock (192000 + block);
            rig.s().poll();
            rig.s().addLoop();   // vazio
            rig.s().poll();
            const int tracksBefore = (int) rig.editor.project().tracks.size();
            const auto mixA = rig.s().mixOf (a);
            const auto lenB = rig.s().mixOf (b).getNumSamples();
            expect (lenB > 0);

            const Pos cursor = 12345;
            const auto n = rig.s().sendToTimeline ({}, cursor, 4, error);
            expectEquals (n, 2);
            expect (error.isEmpty(), error);
            const auto& tracks = rig.editor.project().tracks;
            expectEquals ((int) tracks.size(), tracksBefore + 2);
            const auto& ta = tracks[(size_t) tracksBefore];
            expectEquals (ta.name, rig.info (a).name);
            expect (ta.instrumentId.isEmpty());
            expectEquals ((int) ta.clips.size(), 4);
            for (int r = 0; r < 4; ++r)
            {
                expectEquals ((juce::int64) ta.clips[(size_t) r].start, (juce::int64) cursor + (juce::int64) r * 48000);
                expectEquals ((juce::int64) ta.clips[(size_t) r].length, (juce::int64) 48000);
            }
            expect (project.audioDir().getChildFile (ta.clips[0].file).existsAsFile(), "WAV da soma gravado");
            expect (ta.clips[0].file.contains ("-mix-"));
            juce::AudioBuffer<float> back;
            expect (looper::readLayerWav (project.audioDir().getChildFile (ta.clips[0].file), back));
            expectEquals (back.getNumSamples(), mixA.getNumSamples());
            expectEquals (back.getSample (0, 100), mixA.getSample (0, 100));
            const auto& tb = tracks[(size_t) tracksBefore + 1];
            expectEquals (tb.name, juce::String ("Segundo"));
            expectEquals ((juce::int64) tb.clips[3].start, (juce::int64) cursor + 3 * (juce::int64) lenB);

            expect (rig.editor.undo());
            expectEquals ((int) rig.editor.project().tracks.size(), tracksBefore);

            // segunda vez: outro nome de arquivo (-mix-2), o antigo continua
            expectEquals (rig.s().sendToTimeline ({ a }, 0, 4, error), 1);
            expect (rig.editor.project().tracks.back().clips[0].file.contains ("-mix-2"));

            // limite de faixas: nada muda
            rig.editor.apply ("encher", [] (tl::Project& p)
            {
                while (! tl::addTrack (p, tl::Source{}, "x").isEmpty()) {}
                return true;
            });
            const auto count = rig.editor.project().tracks.size();
            expectEquals (rig.s().sendToTimeline ({ a }, 0, 4, error), 0);
            expect (error.isNotEmpty());
            expectEquals ((int) rig.editor.project().tracks.size(), (int) count);
            dir.deleteRecursively();
        }

        beginTest (L"até 12 loops; nome padrão = primeiro \"Loop N\" livre");
        {
            SessionRig rig;
            for (int k = 0; k < 12; ++k)
                expectEquals (rig.s().addLoop(), k);
            expectEquals (rig.s().addLoop(), -1);
            rig.s().removeLoop (1);
            expectEquals (rig.s().addLoop(), 11);
            expectEquals (rig.info (11).name, juce::String ("Loop 2"));
            expectEquals (rig.info (0).name, juce::String ("Loop 1"));
        }

        beginTest (L"refazer depois de aparar não traz camada de antes do corte");
        {
            SessionRig rig;
            const int i = rig.recordFirst (48000);
            rig.s().press (i);
            rig.run (20);
            rig.s().press (i);
            rig.s().poll();
            expect (rig.s().undo());
            expect (rig.s().beginTrim());
            rig.s().setTrim (0, 24000);
            expect (rig.s().applyTrim());
            expect (! rig.s().redo(), L"o aparar limpa o refazer");
            expectEquals (rig.info (i).layers, 1);
            expectEquals (rig.s().mixOf (i).getNumSamples(), 24000);
        }

        beginTest (L"contagem cancelada: volta a vazio, para o relógio e não clica mais");
        {
            SessionRig rig;
            rig.s().setCountIn (true);
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.instrumentId);
            rig.s().press (i);
            rig.run (20);
            rig.s().press (i);
            expect (rig.info (i).state == LoopState::empty);
            expect (! rig.s().playing());
            expectEquals (rig.s().masterLength(), Pos (0));
            expectEquals (rig.looper().countInEnd(), Pos (-1));
            const int from = rig.rendered + 2 * block;   // depois da descida de 10 ms
            rig.run (250);
            float peak = 0;
            for (int k = from; k < rig.rendered; ++k)
                peak = juce::jmax (peak, std::abs (rig.outL[(size_t) k]));
            expectEquals (peak, 0.0f);
        }

        beginTest (L"camada ilegível ao abrir: continua listada, salva e protegida; mestre não zera");
        {
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("looper-teste", "");
            juce::String id;
            {
                SessionRig rig;
                tl::ProjectSession project (rig.editor);
                juce::String error;
                expect (project.create (dir, 48000, error), error);
                rig.addInputTrack();
                rig.s().store (project.audioDir());
                project.beforeSave = [&] { rig.s().store (project.audioDir()); };
                project.setLooperAttached (true);
                const int a = rig.recordFirst (48000);
                id = rig.info (a).id;
                expect (rig.s().flushWrites());
                expect (project.saveNow (error), error);
                expect (rig.s().flushWrites());
            }
            const auto layerFile = dir.getChildFile ("audio").getChildFile (looper::layerFileName (id, 1));
            expect (layerFile.existsAsFile());
            expect (layerFile.replaceWithText ("nao e um wav"));

            SessionRig rig;
            tl::ProjectEditor editor;
            tl::ProjectSession project (editor);
            juce::String error;
            expect (project.open (dir, error), error);
            rig.session.reset();
            looper::LooperSession s (rig.engine, editor);
            juce::StringArray errors;
            s.onError = [&errors] (const juce::String& m) { errors.add (m); };
            s.load (project.audioDir());
            expectEquals (errors.size(), 1);
            expectEquals (s.loops()[0].layers, 1);
            expectEquals (s.masterLength(), Pos (48000));
            project.beforeSave = [&] { s.store (project.audioDir()); };
            project.setLooperAttached (true);
            expect (project.saveNow (error), error);
            expect (s.flushWrites());
            expect (layerFile.existsAsFile(), "arquivo não é apagado como órfão");
            expectEquals ((int) editor.project().looper.loops[0].layers.size(), 1);
            expectEquals (editor.project().looper.masterLength, Pos (48000));
            dir.deleteRecursively();
        }

        beginTest (L"fim do take perdido (fila cheia): passada a margem, fecha completando com silêncio");
        {
            SessionRig rig;
            rig.s().setSync (false);
            rig.s().setBars (1);
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.instrumentId);
            rig.s().press (i);
            rig.run (199);
            rig.run (1, false);   // sem poll: o último pedaço sai da fila sem ninguém ver
            juce::AudioBuffer<float> scratch;
            LooperEngine::Chunk info;
            while (rig.looper().popRecorded (scratch, info)) {}
            rig.run (20);
            expect (rig.info (i).state == LoopState::playing, "fechou sozinho");
            const auto mix = rig.s().mixOf (i);
            expectEquals (mix.getNumSamples(), (int) bar);
            expectEquals (mix.getSample (0, (int) bar - 1), 0.0f, L"o pedaço perdido é silêncio");
            expect (mix.getSample (0, 100) != 0.0f);
        }

        beginTest (L"overdub aberto fecha sozinho depois de 8 voltas");
        {
            SessionRig rig;
            const int i = rig.recordFirst (48000);
            rig.s().press (i);
            expect (rig.info (i).state == LoopState::overdub);
            rig.run (830);
            expect (rig.info (i).state == LoopState::playing);
            expectEquals (rig.info (i).layers, 2);
        }

        beginTest (L"instrumento da faixa de origem trocado de lugar durante o take: onTracksChanged re-resolve o canal");
        {
            SessionRig rig;
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.instrumentId);
            rig.s().press (i);
            expectEquals (rig.looper().getRecordSource(), 0);
            rig.editor.apply ("faixa", [] (tl::Project& p)
            {
                tl::addTrack (p, tl::inputSource (1), "Outra");
                std::swap (p.tracks[0], p.tracks[1]);
                std::swap (p.instruments[0], p.instruments[1]);   // o canal segue o instrumento, não a faixa
                return true;
            });
            rig.engine.setInstrumentInput (1, { tl::SourceKind::input, 0, -1, -1 });
            rig.s().onTracksChanged();
            expectEquals (rig.looper().getRecordSource(), 1);
        }

        beginTest (L"camada gravada em outra taxa: avisa");
        {
            const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("looper-teste", "");
            SessionRig rig;
            tl::ProjectEditor editor;
            tl::ProjectSession project (editor);
            juce::String error;
            expect (project.create (dir, 48000, error), error);
            juce::AudioBuffer<float> one (2, 100);
            one.clear();
            expect (looper::writeLayerWav (dir.getChildFile ("audio/looper/abc-1.wav"), one, 44100.0));
            looper::LooperProject lp;
            looper::LoopData d;
            d.id = "abc";
            d.layers.push_back ("looper/abc-1.wav");
            lp.loops.push_back (d);
            lp.masterLength = 100;
            editor.setLooper (lp);
            rig.session.reset();
            looper::LooperSession s (rig.engine, editor);
            juce::StringArray errors;
            s.onError = [&errors] (const juce::String& m) { errors.add (m); };
            s.load (project.audioDir());
            expectEquals (errors.size(), 1);
            expectEquals (s.loops()[0].layers, 1);
            dir.deleteRecursively();
        }

        legacySourceTest();

        beginTest (L"JSON: caminhos de camada fora de audio/looper são recusados");
        {
            juce::Array<juce::var> layers { "../fora.wav", "C:/x.wav", "looper/../y.wav", "looper/sub/z.wav",
                                            "looper\\w.wav", "looper/ok-1.wav" };
            auto* loop = new juce::DynamicObject();
            loop->setProperty ("id", "ok");
            loop->setProperty ("camadas", layers);
            auto* root = new juce::DynamicObject();
            root->setProperty ("loops", juce::Array<juce::var> { juce::var (loop) });
            const auto p = looper::fromVar (juce::var (root));
            expectEquals ((int) p.loops.size(), 1);
            expectEquals ((int) p.loops[0].layers.size(), 1);
            expectEquals (p.loops[0].layers[0], juce::String ("looper/ok-1.wav"));
        }
    }

    // Fora do runTest: cada SessionRig carrega um AudioEngine inteiro, e o quadro de runTest já está perto do limite da pilha.
    void legacySourceTest()
    {
        beginTest (L"origem de loop antiga (id de faixa) vira o instrumento da faixa; instrumento novo é salvo como tal");
        {
            SessionRig rig;
            auto* loop = new juce::DynamicObject();
            loop->setProperty ("id", "velho");
            loop->setProperty ("faixa", rig.trackId);
            auto* loop2 = new juce::DynamicObject();
            loop2->setProperty ("id", "novo");
            loop2->setProperty ("instrumento", "abc");
            auto* root = new juce::DynamicObject();
            root->setProperty ("loops", juce::Array<juce::var> { juce::var (loop), juce::var (loop2) });
            const auto parsed = looper::fromVar (juce::var (root));
            expectEquals (parsed.loops[0].legacySourceTrackId, rig.trackId);
            expectEquals (parsed.loops[1].sourceInstrumentId, juce::String ("abc"));
            expect (looper::toVar (parsed).toString().isNotEmpty());
            const auto json = looper::toVar (parsed);   // dono do objeto abaixo
            const auto* written = json["loops"][0].getDynamicObject();
            expect (written != nullptr && ! written->hasProperty ("faixa"), "a chave antiga não é gravada de volta");

            rig.editor.setLooper (parsed);
            rig.session.reset();
            looper::LooperSession s (rig.engine, rig.editor);
            s.load (juce::File());
            expectEquals (s.loops()[0].sourceInstrumentId, rig.instrumentId);
            expectEquals (s.loops()[1].sourceInstrumentId, juce::String ("abc"));   // instrumento inexistente: guardado até sumir da lista
        }
    }

private:
    juce::AudioBuffer<float> savedMix;
    std::vector<looper::LoopInfo> saved;
};

static LooperSessionTests looperSessionTests;

} // namespace bb::testing
