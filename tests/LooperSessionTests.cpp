// LooperSession com o AudioEngine num dispositivo falso e entrada sintética no slot de origem: primeiro loop
// (livre, sincronizado, compassos, contagem, esperar som), loop 2× armado na volta, overdub com desfazer/refazer,
// aparar tocando, faixa de origem apagada e salvar/reabrir o projeto.

#include "engine/AudioEngine.h"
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
                return true;
            });
            engine.setTrackSource (0, { tl::SourceKind::input, 0, -1, -1 });
        }

        LooperEngine& looper() { return engine.getLooper(); }
        looper::LooperSession& s() { return *session; }
        looper::LoopInfo info (int i) { return session->loops()[(size_t) i]; }

        // Blocos com a entrada `input(posição global)` no canal 1; poll depois de cada bloco (como o timer).
        void run (int blocks)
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
                session->poll();
            }
        }
        void runUntilClock (Pos c) { while (looper().clock() < c) run (1); }

        // Primeiro loop livre de `length` amostras gravado desde o relógio 0 (relógio = posição renderizada).
        int recordFirst (Pos length)
        {
            s().setSync (false);
            const int i = s().addLoop();
            s().setSource (i, trackId);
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
        juce::String trackId;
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
            expect (rig.info (i).state == LoopState::empty, "sem faixa de origem não grava");

            rig.s().setSource (i, rig.trackId);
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
            rig.s().setSource (i, rig.trackId);
            rig.s().press (i);
            rig.runUntilClock (bar * 13 / 10);   // 1,3 compasso -> 1
            rig.s().press (i);
            rig.s().poll();
            expect (rig.info (i).state == LoopState::playing);
            expectEquals (rig.s().masterLength(), bar);

            SessionRig up;
            const int j = up.s().addLoop();
            up.s().setSource (j, up.trackId);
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
            rig.s().setSource (i, rig.trackId);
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
            rig.s().setSource (i, rig.trackId);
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
            rig.s().setSource (b, rig.trackId);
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
            rig.s().setSource (i, rig.trackId);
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

        beginTest (L"faixa de origem apagada com loop armado: volta a vazio; o outro segue tocando");
        {
            SessionRig rig;
            const int a = rig.recordFirst (48000);
            rig.run (5);
            const int b = rig.s().addLoop();
            rig.s().setSource (b, rig.trackId);
            rig.s().press (b);
            expect (rig.info (b).state == LoopState::armed);
            const auto id = rig.trackId;
            rig.editor.apply ("apagar", [id] (tl::Project& p) { return tl::removeTrack (p, id); });
            rig.run (1);
            expect (rig.info (b).state == LoopState::empty);
            expect (rig.info (a).state == LoopState::playing);
            expect (rig.s().playing());
            rig.s().press (b);
            expect (rig.info (b).state == LoopState::empty, "sem faixa não grava");
        }

        beginTest (L"parar descarta o primeiro loop gravando");
        {
            SessionRig rig;
            const int i = rig.s().addLoop();
            rig.s().setSource (i, rig.trackId);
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

                const int a = rig.recordFirst (48000);
                rig.s().press (a);
                rig.run (50);
                rig.s().press (a);
                rig.s().poll();
                expectEquals (rig.info (a).layers, 2);
                expect (rig.s().undo());
                rig.s().setGain (a, 1.1f);
                const int b = rig.s().addLoop();
                rig.s().setSource (b, rig.trackId);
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
                expectEquals (loops[k].sourceTrackId, saved[k].sourceTrackId);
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
    }

private:
    juce::AudioBuffer<float> savedMix;
    std::vector<looper::LoopInfo> saved;
};

static LooperSessionTests looperSessionTests;

} // namespace bb::testing
