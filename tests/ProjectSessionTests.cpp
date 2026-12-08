// Testes da fase 2: projeto da timeline no disco (criar, abrir, take vira clipe, importar take antigo).

#include <juce_core/juce_core.h>

#include "LegacySourceHelpers.h"
#include "TestHelpers.h"
#include "timeline/ProjectEditor.h"
#include "timeline/ProjectSession.h"

namespace bb
{

namespace
{
    using namespace tl;

    constexpr int sr = 48000;

    const Track* trackByOrigin (const Project& p, const Source& o)
    {
        for (const auto& t : p.tracks)
            if (trackSource (p, t) == o)
                return &t;
        return nullptr;
    }

    // Projeto novo começa sem faixas: os testes que gravam na bateria criam a faixa antes.
    juce::String addDrums (ProjectEditor& editor)
    {
        juce::String id;
        editor.apply ("bateria", [&id] (Project& p)
        {
            id = addTrack (p, instrumentSource(), "Bateria");
            findTrack (p, id)->armed = true;
            return true;
        });
        return id;
    }
}

class ProjectSessionTests final : public juce::UnitTest
{
public:
    ProjectSessionTests() : juce::UnitTest ("Projeto (sessao)", "timeline") {}

    void runTest() override
    {
        const auto root = juce::File::createTempFile ("bb-sessao");
        root.createDirectory();

        beginTest ("create: projeto.json, audio/ e nenhuma faixa");
        {
            ProjectEditor editor;
            ProjectSession session (editor);
            const auto folder = root.getChildFile ("Ensaio");
            juce::String error;
            expect (session.create (folder, sr, error), error);
            expect (folder.getChildFile ("projeto.json").existsAsFile());
            expect (folder.getChildFile ("audio").isDirectory());
            expect (session.audioDir() == folder.getChildFile ("audio"));
            expect (session.name() == "Ensaio");
            const auto& p = editor.project();
            expectEquals (p.sampleRate, sr);
            expectEquals ((int) p.tracks.size(), 0);
            expectEquals ((int) p.instruments.size(), 0);
            expect (! editor.canUndo());

            juce::String error2;
            expect (! session.create (folder, sr, error2), "pasta com projeto.json: recusa");
        }

        beginTest (L"nextTakeDir: take-1 até ser criada, depois take-2");
        {
            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            session.create (root.getChildFile ("Takes"), sr, error);
            const auto a = session.nextTakeDir();
            const auto b = session.nextTakeDir();
            expect (a.getFileName() == "take-1");
            expect (b == a);
            a.createDirectory();
            expect (session.nextTakeDir().getFileName() == "take-2");
            expect (session.nextTakeDir().getParentDirectory() == session.audioDir());
        }

        beginTest ("addRecordedTake: cada arquivo vai para a faixa do seu id");
        {
            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            session.create (root.getChildFile ("Gravar"), sr, error);
            juce::String drumsId, in1Id;
            const int before = (int) editor.project().tracks.size();
            editor.apply ("faixas", [&] (Project& p)
            {
                drumsId = addTrack (p, instrumentSource(), "Bateria");
                in1Id = addTrack (p, inputSource (0), "Entrada 1");
                return true;
            });

            const auto dir = session.nextTakeDir();
            dir.createDirectory();
            testing::writeConstantWav (dir.getChildFile ("bateria.wav"), 2, 1000, 0.1f, 0.1f, sr);
            testing::writeConstantWav (dir.getChildFile ("entrada-1.wav"), 2, 1200, 0.2f, 0.2f, sr);

            Recorder::Take take;
            take.folder = dir;
            take.timelineStart = 4800;
            take.files.emplace_back (drumsId, dir.getChildFile ("bateria.wav"));
            take.files.emplace_back (in1Id, dir.getChildFile ("entrada-1.wav"));
            session.addRecordedTake (take);

            const auto& p = editor.project();
            expectEquals ((int) p.tracks.size(), before + 2, L"nenhuma faixa nova");
            const auto* drums = findTrack (p, drumsId);
            const auto* in1 = findTrack (p, in1Id);
            expect (drums != nullptr && in1 != nullptr);
            if (drums != nullptr && in1 != nullptr)
            {
                expectEquals ((int) drums->clips.size(), 1);
                expectEquals ((int) in1->clips.size(), 1);
                if (drums->clips.size() == 1 && in1->clips.size() == 1)
                {
                    const auto& d = drums->clips[0];
                    expectEquals ((int) d.start, 4800);
                    expectEquals ((int) d.length, 1000);
                    expectEquals ((int) d.fileLength, 1000);
                    expect (d.file == "take-1/bateria.wav", d.file);
                    const auto& e = in1->clips[0];
                    expectEquals ((int) e.start, 4800);
                    expectEquals ((int) e.fileLength, 1200);
                    expect (e.file == "take-1/entrada-1.wav", e.file);
                }
            }
            expect (editor.canUndo(), "vira um passo de desfazer");

            Recorder::Take empty;
            empty.folder = dir;
            session.addRecordedTake (empty);
            expectEquals ((int) editor.project().tracks.size(), before + 2, "take sem arquivos: nada muda");
        }

        beginTest (L"addRecordedTake: faixa apagada vira faixa nova sem origem; um Ctrl+Z desfaz tudo");
        {
            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            session.create (root.getChildFile ("Apagada"), sr, error);
            const auto drumsId = addDrums (editor);
            const int before = (int) editor.project().tracks.size();

            const auto dir = session.nextTakeDir();
            dir.createDirectory();
            testing::writeConstantWav (dir.getChildFile ("bateria.wav"), 2, 800, 0.1f, 0.1f, sr);
            testing::writeConstantWav (dir.getChildFile ("entrada-1.wav"), 2, 600, 0.1f, 0.1f, sr);
            Recorder::Take take;
            take.folder = dir;
            take.timelineStart = 2400;
            take.files.emplace_back (drumsId, dir.getChildFile ("bateria.wav"));
            take.files.emplace_back ("id-apagado", dir.getChildFile ("entrada-1.wav"));
            expectEquals (session.addRecordedTake (take), 0);

            const auto& p = editor.project();
            expectEquals ((int) p.tracks.size(), before + 1);
            if ((int) p.tracks.size() == before + 1)
            {
                const auto& t = p.tracks.back();
                expect (t.instrumentId.isEmpty(), "origem Nenhuma");
                expect (t.name == "entrada-1", t.name);
                expectEquals ((int) t.clips.size(), 1);
                if (t.clips.size() == 1)
                {
                    expectEquals ((int) t.clips[0].start, 2400);
                    expectEquals ((int) t.clips[0].length, 600);
                }
            }
            expectEquals ((int) findTrack (p, drumsId)->clips.size(), 1);

            expect (editor.undo());
            expectEquals ((int) editor.project().tracks.size(), before);
            expect (findTrack (editor.project(), drumsId)->clips.empty(), "um passo desfaz os dois clipes");
        }

        beginTest ("importOldTakeFolder: copia para audio/take-N e cria clipes em 0");
        {
            const auto old = root.getChildFile ("2026-11-20 10-00-00");
            old.createDirectory();
            testing::writeConstantWav (old.getChildFile ("bateria.wav"), 2, 900, 0.1f, 0.1f, sr);
            testing::writeConstantWav (old.getChildFile ("chrome.wav"), 2, 700, 0.1f, 0.1f, sr);
            old.getChildFile ("sessao.json").replaceWithText ("{}");

            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            session.create (root.getChildFile ("Importar"), sr, error);
            expect (session.importOldTakeFolder (old, error), error);

            const auto copied = session.audioDir().getChildFile ("take-1");
            expect (copied.getChildFile ("bateria.wav").existsAsFile());
            expect (copied.getChildFile ("chrome.wav").existsAsFile());
            expect (copied.getChildFile ("sessao.json").existsAsFile());
            expect (old.getChildFile ("bateria.wav").existsAsFile(), "original fica");

            const auto& p = editor.project();
            const auto* drums = trackByOrigin (p, instrumentSource());
            const auto* chrome = trackByOrigin (p, appSource ("chrome.exe"));
            expect (drums != nullptr && chrome != nullptr);
            if (drums != nullptr && chrome != nullptr && drums->clips.size() == 1 && chrome->clips.size() == 1)
            {
                expectEquals ((int) drums->clips[0].start, 0);
                expectEquals ((int) drums->clips[0].length, 900);
                expect (drums->clips[0].file == "take-1/bateria.wav");
                expectEquals ((int) chrome->clips[0].start, 0);
                expectEquals ((int) chrome->clips[0].length, 700);
            }
            else
            {
                expect (false, L"clipes não criados");
            }

            const auto noWav = root.getChildFile ("vazia");
            noWav.createDirectory();
            juce::String error2;
            expect (! session.importOldTakeFolder (noWav, error2));
            expect (error2.isNotEmpty());

            const auto otherRate = root.getChildFile ("44k");
            otherRate.createDirectory();
            testing::writeConstantWav (otherRate.getChildFile ("bateria.wav"), 2, 900, 0.1f, 0.1f, 44100);
            juce::String error3;
            expect (! session.importOldTakeFolder (otherRate, error3), "taxa diferente: recusa");

            // Importar de novo uma pasta com a mesma origem reaproveita os instrumentos (sem duplicar).
            editor.apply ("desarmar", [] (Project& q) { for (auto& t : q.tracks) t.armed = false; return true; });
            session.importOldTakeFolder (old, error);
            expectEquals ((int) editor.project().instruments.size(), 2, "um instrumento por origem");
            expectEquals ((int) editor.project().tracks.size(), 4);
        }

        beginTest (L"copyOldTake (sem modelo) + placeCopiedTake, e o limite de 16 faixas é avisado");
        {
            const auto old = root.getChildFile ("antigo-2");
            old.createDirectory();
            testing::writeConstantWav (old.getChildFile ("bateria.wav"), 2, 600, 0.1f, 0.1f, sr);
            testing::writeConstantWav (old.getChildFile ("entrada-2.wav"), 2, 400, 0.1f, 0.1f, sr);

            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            session.create (root.getChildFile ("Copiar"), sr, error);

            const auto dest = session.nextTakeDir();
            ProjectSession::TakeFiles copied;
            expect (ProjectSession::copyOldTake (old, dest, sr, copied, error), error);
            expectEquals ((int) copied.size(), 2);
            expect (dest.getChildFile ("entrada-2.wav").existsAsFile());
            expect (! editor.canUndo(), "copiar não mexe no modelo");
            expect (session.placeCopiedTake (copied, error), error);
            const auto* in2 = trackByOrigin (editor.project(), inputSource (1));
            expect (in2 != nullptr && in2->clips.size() == 1);

            // Cancelar no meio: a pasta de destino some e os originais ficam intactos.
            {
                const auto sizeBefore = old.getChildFile ("bateria.wav").getSize();
                const auto cancelDest = root.getChildFile ("cancelado");
                ProjectSession::TakeFiles partial;
                juce::String cancelError;
                int calls = 0;
                expect (! ProjectSession::copyOldTake (old, cancelDest, sr, partial, cancelError,
                                                       [&calls] (float) { return ++calls < 2; }),
                        "progress false: cancela");
                expect (calls >= 2);
                expect (! cancelDest.exists(), "destino parcial apagado");
                expect (partial.empty());
                expect (cancelError.isNotEmpty());
                expectEquals (old.getChildFile ("bateria.wav").getSize(), sizeBefore, "original intacto");
                expect (old.getChildFile ("entrada-2.wav").existsAsFile());

                float last = 0.0f;
                ProjectSession::TakeFiles full;
                const auto progressDest = root.getChildFile ("progresso");
                expect (ProjectSession::copyOldTake (old, progressDest, sr, full, cancelError,
                                                     [&last] (float p) { last = p; return true; }));
                expectWithinAbsoluteError (last, 1.0f, 1.0e-6f, "progresso chega a 1");
                expectEquals (progressDest.getChildFile ("bateria.wav").getSize(), sizeBefore, "copia completa");
            }

            juce::String rateError;
            ProjectSession::TakeFiles none;
            expect (! ProjectSession::copyOldTake (old, session.nextTakeDir(), 44100, none, rateError));
            expect (rateError.isNotEmpty());

            // Enche até 16 faixas; arquivo de uma faixa que não existe fica fora e é contado.
            editor.apply ("encher", [] (Project& p)
            {
                while (addTrack (p, Source(), "x").isNotEmpty()) {}
                return true;
            });
            const auto dir = session.nextTakeDir();
            dir.createDirectory();
            testing::writeConstantWav (dir.getChildFile ("entrada-1.wav"), 2, 300, 0.1f, 0.1f, sr);
            Recorder::Take take;
            take.folder = dir;
            take.files.emplace_back ("faixa-que-nao-existe", dir.getChildFile ("entrada-1.wav"));
            expectEquals (session.addRecordedTake (take), 1);
            expectEquals ((int) editor.project().tracks.size(), maxTracks);

            ProjectSession::TakeFiles again;
            const auto dest3 = session.nextTakeDir();
            testing::writeConstantWav (old.getChildFile ("chrome.wav"), 2, 300, 0.1f, 0.1f, sr);
            juce::String limitError;
            expect (ProjectSession::copyOldTake (old, dest3, sr, again, limitError), limitError);
            expect (! session.placeCopiedTake (again, limitError), "chrome sem faixa: recusa com aviso");
            expect (limitError.contains ("16"), limitError);
        }

        beginTest ("open v2 com LegacyDrumSettings: bateria vira instrumento");
        {
            const auto folder = root.getChildFile ("AbrirV2");
            folder.createDirectory();
            folder.getChildFile ("projeto.json").replaceWithText (
                "{\"versao\":2,\"taxa\":48000,\"bpm\":120,\"compasso\":4,\"loop\":{},\"faixas\":[{\"id\":\"a\","
                "\"nome\":\"Bateria\",\"origem\":{\"tipo\":\"bateria\"},\"clipes\":[]}]}");
            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            expect (session.open (folder, error, { "edrum-id", "EDRUM", "C:/x/SSD5.vst3", "QUJD", "Nexus" }), error);
            const auto& p = editor.project();
            expectEquals ((int) p.tracks.size(), 1);
            if (p.tracks.size() == 1)
            {
                expect (trackSource (p, p.tracks[0]) == instrumentSource ("edrum-id"));
                const auto* inst = trackInstrument (p, p.tracks[0]);
                expect (inst != nullptr && inst->plugin.path == "C:/x/SSD5.vst3" && inst->profile == "Nexus");
                expect (trackMonitor (p, p.tracks[0]));
            }
        }

        beginTest ("take antigo bateria.wav vira clipe em faixa instrumento com MIDI");
        {
            const auto old = root.getChildFile ("take-antigo-midi");
            old.createDirectory();
            testing::writeConstantWav (old.getChildFile ("bateria.wav"), 2, 800, 0.1f, 0.1f, sr);
            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            session.create (root.getChildFile ("ImportarMidi"), sr, error);
            addDrums (editor);
            editor.apply ("midi", [] (Project& p) { return setTrackSource (p, p.tracks[0].id, instrumentSource ("edrum-id", "EDRUM")); });
            expect (session.importOldTakeFolder (old, error), error);
            const auto& p = editor.project();
            expectEquals ((int) p.tracks.size(), 1);
            if (p.tracks.size() == 1)
                expectEquals ((int) p.tracks[0].clips.size(), 1);
        }

        beginTest ("open devolve o mesmo modelo salvo");
        {
            const auto folder = root.getChildFile ("Abrir");
            Project saved;
            {
                ProjectEditor editor;
                ProjectSession session (editor);
                juce::String error;
                session.create (folder, sr, error);
                addDrums (editor);
                const auto dir = session.nextTakeDir();
                dir.createDirectory();
                testing::writeConstantWav (dir.getChildFile ("bateria.wav"), 2, 500, 0.1f, 0.1f, sr);
                Recorder::Take take;
                take.folder = dir;
                take.timelineStart = 100;
                take.files.emplace_back (editor.project().tracks[0].id, dir.getChildFile ("bateria.wav"));   // Bateria criada acima
                session.addRecordedTake (take);
                saved = editor.project();
                expect (session.saveNow (error), error);
            }

            ProjectEditor editor;
            ProjectSession session (editor);
            juce::String error;
            expect (session.open (folder, error), error);
            expect (session.folder() == folder);
            const auto& p = editor.project();
            expectEquals (p.sampleRate, saved.sampleRate);
            expectEquals ((int) p.tracks.size(), (int) saved.tracks.size());
            if (p.tracks.size() == 1 && saved.tracks.size() == 1)
            {
                expect (p.tracks[0].id == saved.tracks[0].id);
                expect (p.tracks[0].armed == saved.tracks[0].armed);
                expect (p.tracks[0].instrumentId.isNotEmpty() && p.tracks[0].instrumentId == saved.tracks[0].instrumentId);
                expectEquals ((int) p.instruments.size(), 1);
                expect (folder.getChildFile ("projeto.json").loadFileAsString().contains ("\"versao\": 4"));
                expectEquals ((int) p.tracks[0].clips.size(), 1);
                if (p.tracks[0].clips.size() == 1)
                {
                    const auto& a = p.tracks[0].clips[0];
                    const auto& b = saved.tracks[0].clips[0];
                    expect (a.id == b.id && a.file == b.file);
                    expectEquals ((int) a.start, (int) b.start);
                    expectEquals ((int) a.length, (int) b.length);
                    expectEquals ((int) a.fileLength, (int) b.fileLength);
                    expect (! a.missing);
                }
            }

            juce::String error2;
            expect (! session.open (root.getChildFile ("nao-existe"), error2));
            expect (error2.isNotEmpty());
        }

        root.deleteRecursively();
    }
};

static ProjectSessionTests projectSessionTests;

} // namespace bb
