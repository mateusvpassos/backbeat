// Testes da fase 2: modelo da timeline (projeto, faixas, clipes, JSON, desfazer).

#include <juce_core/juce_core.h>

#include "timeline/Project.h"
#include "timeline/ProjectEditor.h"
#include "timeline/ProjectJson.h"

namespace bb
{

namespace
{
    using namespace tl;

    constexpr int sr = 48000;

    Clip c (const juce::String& file, SamplePos start, SamplePos len)
    {
        Clip clip;
        clip.id = newId();
        clip.file = file;
        clip.start = start;
        clip.length = len;
        clip.fileLength = len;
        return clip;
    }
}

class TimelineModelTests final : public juce::UnitTest
{
public:
    TimelineModelTests() : juce::UnitTest ("Timeline", "timeline") {}

    void runTest() override
    {
        beginTest ("placeClip numa faixa vazia");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "Bateria");
            expect (placeClip (p, t, c ("a.wav", 0, 300)));
            expectEquals ((int) findTrack (p, t)->clips.size(), 1);
        }

        beginTest ("placeClip no meio de outro divide em tres");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            placeClip (p, t, c ("a.wav", 0, 300));
            placeClip (p, t, c ("b.wav", 100, 100));
            const auto& v = findTrack (p, t)->clips;
            expectEquals ((int) v.size(), 3);
            if (v.size() == 3)
            {
                expectEquals ((int) v[0].start, 0);   expectEquals ((int) v[0].length, 100); expectEquals ((int) v[0].offset, 0);
                expectEquals ((int) v[1].start, 100); expectEquals ((int) v[1].length, 100); expect (v[1].file == "b.wav");
                expectEquals ((int) v[2].start, 200); expectEquals ((int) v[2].length, 100); expectEquals ((int) v[2].offset, 200);
                expect (v[0].id != v[2].id);
            }
        }

        beginTest ("placeClip corta o fim do antigo");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            placeClip (p, t, c ("a.wav", 0, 300));
            placeClip (p, t, c ("b.wav", 250, 150));
            const auto& v = findTrack (p, t)->clips;
            expectEquals ((int) v.size(), 2);
            expectEquals ((int) v[0].length, 250);
            expectEquals ((int) v[1].start, 250);
        }

        beginTest ("placeClip que cobre o antigo apaga");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            placeClip (p, t, c ("a.wav", 100, 100));
            placeClip (p, t, c ("b.wav", 50, 300));
            const auto& v = findTrack (p, t)->clips;
            expectEquals ((int) v.size(), 1);
            expect (v[0].file == "b.wav");
        }

        beginTest ("placeClip mantem ordenado");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            placeClip (p, t, c ("a.wav", 500, 100));
            placeClip (p, t, c ("b.wav", 0, 100));
            placeClip (p, t, c ("c.wav", 200, 100));
            const auto& v = findTrack (p, t)->clips;
            expectEquals ((int) v.size(), 3);
            expect (v[0].start < v[1].start && v[1].start < v[2].start);
        }

        beginTest ("moveClip");
        {
            Project p;
            const auto t1 = addTrack (p, instrumentSource(), "B");
            const auto t2 = addTrack (p, appSource ("chrome.exe"), "C");
            auto clip = c ("a.wav", 0, 100);
            placeClip (p, t1, clip);
            expect (! moveClip (p, clip.id, t2, -1));
            expectEquals ((int) findTrack (p, t1)->clips.size(), 1);
            expect (moveClip (p, clip.id, t2, 1000));
            expect (findTrack (p, t1)->clips.empty());
            expectEquals ((int) findTrack (p, t2)->clips.size(), 1);
            expectEquals ((int) findTrack (p, t2)->clips[0].start, 1000);
        }

        beginTest ("trimClipStart");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            auto clip = c ("a.wav", 0, 300);
            placeClip (p, t, clip);
            expect (trimClipStart (p, clip.id, 50));
            auto* k = findClip (p, clip.id);
            expect (k != nullptr);
            if (k != nullptr)
            {
                expectEquals ((int) k->start, 50); expectEquals ((int) k->offset, 50); expectEquals ((int) k->length, 250);
                trimClipStart (p, clip.id, -500);
                k = findClip (p, clip.id);
                expectEquals ((int) k->start, 0); expectEquals ((int) k->offset, 0); expectEquals ((int) k->length, 300);
            }
        }

        beginTest ("trimClipEnd");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            auto clip = c ("a.wav", 0, 300);
            placeClip (p, t, clip);
            expect (trimClipEnd (p, clip.id, 200));
            expectEquals ((int) findClip (p, clip.id)->length, 200);
            expect (trimClipEnd (p, clip.id, 9999));
            expectEquals ((int) findClip (p, clip.id)->length, 300);
            expect (trimClipEnd (p, clip.id, -5));
            expectEquals ((int) findClip (p, clip.id)->length, 1);
        }

        beginTest ("splitClip");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            auto clip = c ("a.wav", 0, 300);
            placeClip (p, t, clip);
            expect (! splitClip (p, clip.id, 0));
            expect (! splitClip (p, clip.id, 300));
            expect (splitClip (p, clip.id, 120));
            const auto& v = findTrack (p, t)->clips;
            expectEquals ((int) v.size(), 2);
            if (v.size() == 2)
            {
                expectEquals ((int) v[0].length, 120);
                expectEquals ((int) v[1].start, 120); expectEquals ((int) v[1].offset, 120); expectEquals ((int) v[1].length, 180);
            }
        }

        beginTest ("snapToBeat");
        expectEquals ((int) snapToBeat (30000, 120.0, sr), 24000);
        expectEquals ((int) snapToBeat (37000, 120.0, sr), 48000);

        beginTest ("limite de faixas");
        {
            Project p;
            for (int i = 0; i < maxTracks; ++i)
                expect (addTrack (p, Source(), "x").isNotEmpty());
            expect (addTrack (p, Source(), "x").isEmpty());
        }

        beginTest ("JSON ida e volta");
        {
            Project p;
            p.bpm = 93.5; p.beatsPerBar = 3; p.loopStart = 10; p.loopEnd = 99; p.loopOn = true;
            const auto t = addTrack (p, inputSource (1), L"Guitarra");
            auto* tr = findTrack (p, t);
            tr->gainDb = -4.5f; tr->mute = true; tr->solo = true; tr->armed = true;
            auto clip = c (L"take1.wav", 1000, 200);
            clip.offset = 50; clip.fileLength = 400;
            placeClip (p, t, clip);

            Project q;
            juce::String err;
            expect (fromVar (juce::JSON::parse (juce::JSON::toString (toVar (p))), q, err), err);
            expectEquals (q.sampleRate, p.sampleRate);
            expectEquals (q.bpm, p.bpm);
            expectEquals (q.beatsPerBar, p.beatsPerBar);
            expectEquals ((int) q.loopStart, 10); expectEquals ((int) q.loopEnd, 99); expect (q.loopOn);
            expectEquals ((int) q.tracks.size(), 1);
            if (q.tracks.size() == 1)
            {
                const auto& a = q.tracks[0];
                expect (a.id == t && a.name == L"Guitarra" && a.source == inputSource (1));
                expectEquals (a.gainDb, -4.5f);
                expect (a.mute && a.solo && a.armed);
                expectEquals ((int) a.clips.size(), 1);
                if (a.clips.size() == 1)
                {
                    const auto& k = a.clips[0];
                    expect (k.id == clip.id && k.file == clip.file);
                    expectEquals ((int) k.start, 1000); expectEquals ((int) k.offset, 50);
                    expectEquals ((int) k.length, 200); expectEquals ((int) k.fileLength, 400);
                }
            }

            auto v = toVar (p);
            v.getDynamicObject()->setProperty ("versao", 4);
            expect (! fromVar (v, q, err));
            expect (err.isNotEmpty());
        }

        beginTest ("origem generica: monitor padrao, setTrackSource e nomes");
        {
            Project p;
            const auto app = addTrack (p, appSource ("Chrome.exe"), "x");
            const auto in = addTrack (p, inputSource (0), "y");
            expect (! findTrack (p, app)->monitor, "ouvir desligado em toda faixa nova");
            expect (findTrack (p, app)->source.appExe == "chrome.exe");
            expect (! findTrack (p, in)->monitor);

            findTrack (p, in)->armed = true;
            expect (setTrackSource (p, in, Source{}));
            expect (! findTrack (p, in)->armed);
            expect (setTrackSource (p, in, appSource ("spotify.exe")));
            expect (! findTrack (p, in)->monitor);
            const auto ins = addTrack (p, instrumentSource ("edrum-id", "EDRUM"), "z");
            expect (! findTrack (p, ins)->monitor);
            expect (! setTrackSource (p, "nao-existe", Source{}));

            expect (sourceDefaultName (inputSource (0, 1)) == L"Entrada 1+2");
            expect (sourceDefaultName (inputSource (2)) == L"Entrada 3");
            expect (sourceDefaultName (appSource ("spotify.exe")) == L"spotify");
            expect (sourceDefaultName (instrumentSource()) == L"Instrumento");
            expectEquals (instrumentDefaultName ("C:/x/SSD5.vst3"), juce::String ("SSD5"));
            expectEquals (instrumentDefaultName ({}), juce::String ("Instrumento"));
            expect (sourceColour (SourceKind::instrument) == 0xffff8a3c);
            expect (instrumentSource ("a", "X") == instrumentSource ("a", "Y") && ! (instrumentSource ("a") == instrumentSource ("b")));
            expect (sourceDefaultName (Source{}) == L"Faixa");
            expect (inputSource (0, 1).isStereo() && ! inputSource (0).isStereo() && instrumentSource().isStereo());
            expect (! Source{}.canRecord() && instrumentSource().canRecord());
            expect (instrumentSource().canMonitor() && inputSource (0).canMonitor() && appSource ("a.exe").canMonitor());
        }

        beginTest ("JSON v3: faixa de instrumento ida e volta");
        {
            Project p;
            const auto id = addTrack (p, instrumentSource ("edrum-id", "EDRUM"), "Bateria");
            findTrack (p, id)->instrument = { "C:/x/SSD5.vst3", "QUJD", "Nexus" };
            const auto v = toVar (p);
            expectEquals ((int) v.getProperty ("versao", 0), 3);
            Project q;
            juce::String err;
            expect (fromVar (juce::JSON::parse (juce::JSON::toString (v)), q, err), err);
            expectEquals ((int) q.tracks.size(), 1);
            if (q.tracks.size() == 1)
            {
                const auto& a = q.tracks[0];
                expect (a.source == instrumentSource ("edrum-id"));
                expect (a.source.midiInputName == "EDRUM");
                expect (a.instrument.pluginPath == "C:/x/SSD5.vst3" && a.instrument.stateBase64 == "QUJD"
                        && a.instrument.profile == "Nexus");
                expect (! a.monitor);
            }
        }

        beginTest ("JSON v2/v1: bateria vira instrumento com LegacyDrumSettings");
        {
            const auto text = [] (int version)
            {
                return juce::String ("{\"versao\":") + juce::String (version)
                     + ",\"taxa\":48000,\"bpm\":120,\"compasso\":4,\"loop\":{},\"faixas\":[{\"id\":\"a\",\"nome\":\"Bateria\","
                       "\"origem\":" + (version == 1 ? "\"bateria\"" : "{\"tipo\":\"bateria\"}")
                     + ",\"ganhoDb\":0,\"ouvir\":false,\"clipes\":[]}]}";
            };
            const LegacyDrumSettings legacy { "edrum-id", "EDRUM", "C:/x/SSD5.vst3", "QUJD", "Nexus" };
            for (int version : { 2, 1 })
            {
                Project p;
                juce::String err;
                expect (fromVar (juce::JSON::parse (text (version)), p, err, legacy), err);
                expectEquals ((int) p.tracks.size(), 1);
                if (p.tracks.size() == 1)
                {
                    const auto& a = p.tracks[0];
                    expect (a.source == instrumentSource ("edrum-id") && a.source.midiInputName == "EDRUM");
                    expect (a.instrument.pluginPath == "C:/x/SSD5.vst3" && a.instrument.stateBase64 == "QUJD"
                            && a.instrument.profile == "Nexus");
                    expect (a.monitor, "continua soando como antes");
                }

                Project q;   // legado vazio: instrumento sem plugin, sem erro
                expect (fromVar (juce::JSON::parse (text (version)), q, err), err);
                expectEquals ((int) q.tracks.size(), 1);
                if (q.tracks.size() == 1)
                {
                    expect (q.tracks[0].source == instrumentSource());
                    expect (q.tracks[0].instrument.pluginPath.isEmpty());
                }
            }
        }

        beginTest ("JSON v2: origem estereo, ouvir, ganho e versao");
        {
            Project p;
            const auto t = addTrack (p, inputSource (2, 3), "Teclado");
            auto* tr = findTrack (p, t);
            tr->monitor = true; tr->gainDb = -6.0f; tr->solo = true;

            const auto v = toVar (p);
            expectEquals ((int) v.getProperty ("versao", 0), 3);
            Project q;
            juce::String err;
            expect (fromVar (juce::JSON::parse (juce::JSON::toString (v)), q, err), err);
            expectEquals ((int) q.tracks.size(), 1);
            if (q.tracks.size() == 1)
            {
                const auto& a = q.tracks[0];
                expect (a.source == inputSource (2, 3));
                expect (a.monitor && a.solo);
                expectEquals (a.gainDb, -6.0f);
            }
        }

        beginTest ("JSON v2: entrada com canal invalido");
        {
            Project p;
            addTrack (p, inputSource (0, 1), "A");
            addTrack (p, inputSource (0, 1), "B");
            auto v = juce::JSON::parse (juce::JSON::toString (toVar (p)));
            auto* tracks = v.getProperty ("faixas", {}).getArray();
            expect (tracks != nullptr && tracks->size() == 2);
            if (tracks != nullptr && tracks->size() == 2)
            {
                (*tracks)[0].getProperty ("origem", {}).getDynamicObject()->setProperty ("esq", -2);
                (*tracks)[1].getProperty ("origem", {}).getDynamicObject()->setProperty ("dir", -7);
            }
            Project q;
            juce::String err;
            expect (fromVar (v, q, err), err);
            expectEquals ((int) q.tracks.size(), 2);
            if (q.tracks.size() == 2)
            {
                expect (q.tracks[0].source == Source{}, "esq < 0 -> sem origem");
                expect (q.tracks[1].source == inputSource (0, -1), "dir < -1 -> mono");
            }
        }

        beginTest ("JSON v1 migra as 5 origens antigas para v2");

        {
            const auto track = [] (const char* id, const char* nm, const char* origin, double gain)
            {
                return juce::String ("{\"id\":\"") + id + "\",\"nome\":\"" + nm + "\",\"origem\":\"" + origin
                       + "\",\"ganhoDb\":" + juce::String (gain)
                       + ",\"mudo\":false,\"solo\":false,\"armada\":false,\"clipes\":[{\"id\":\"c" + id
                       + "\",\"arquivo\":\"take-1/" + id + ".wav\",\"inicio\":10,\"deslocamento\":0,\"duracao\":100,"
                         "\"duracaoArquivo\":100}]}";
            };
            const auto text = juce::String ("{\"versao\":1,\"taxa\":48000,\"bpm\":120,\"compasso\":4,"
                                            "\"loop\":{\"inicio\":0,\"fim\":0,\"ligado\":false},\"faixas\":[")
                              + track ("a", "Bateria", "bateria", 0) + "," + track ("b", "Chrome", "chrome", -3)
                              + "," + track ("c", "Entrada 1", "entrada1", -1.5) + ","
                              + track ("d", "Entrada 2", "entrada2", 2) + "," + track ("e", "Importado", "importado", 0)
                              + "]}";

            Project p;
            juce::String err;
            expect (fromVar (juce::JSON::parse (text), p, err), err);
            expectEquals ((int) p.tracks.size(), 5);
            if (p.tracks.size() == 5)
            {
                expect (p.tracks[0].source == instrumentSource());
                expect (p.tracks[0].monitor && p.tracks[1].source == appSource ("chrome.exe") && p.tracks[1].monitor);
                expect (p.tracks[2].source == inputSource (0) && ! p.tracks[2].monitor);
                expect (p.tracks[3].source == inputSource (1));
                expect (p.tracks[4].source == Source{});
            }

            Project q;
            expect (fromVar (juce::JSON::parse (juce::JSON::toString (toVar (p))), q, err), err);
            expectEquals ((int) toVar (p).getProperty ("versao", 0), 3);
            expectEquals ((int) q.tracks.size(), 5);
            if (q.tracks.size() == 5)
                for (size_t i = 0; i < 5; ++i)
                {
                    expect (q.tracks[i].source == p.tracks[i].source);
                    expect (q.tracks[i].name == p.tracks[i].name);
                    expectEquals (q.tracks[i].gainDb, p.tracks[i].gainDb);
                    expectEquals ((int) q.tracks[i].clips.size(), 1);
                    expect (q.tracks[i].clips[0].file == p.tracks[i].clips[0].file);
                }
        }

        beginTest ("loadProject marca arquivo ausente");
        {
            const auto dir = juce::File::createTempFile ("bbproj");
            dir.createDirectory();
            dir.getChildFile ("audio").createDirectory();
            dir.getChildFile ("audio/existe.wav").create();

            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            placeClip (p, t, c ("existe.wav", 0, 100));
            placeClip (p, t, c ("sumiu.wav", 200, 100));
            juce::String err;
            const auto json = dir.getChildFile ("project.json");
            expect (saveProject (p, json, err), err);
            expect (! dir.getChildFile ("project.json.tmp").exists());

            Project q;
            expect (loadProject (json, q, err), err);
            expectEquals ((int) q.tracks[0].clips.size(), 2);
            expect (! q.tracks[0].clips[0].missing);
            expect (q.tracks[0].clips[1].missing);
            dir.deleteRecursively();
        }

        beginTest ("ProjectEditor desfazer e refazer");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            auto clip = c ("a.wav", 0, 100);
            placeClip (p, t, clip);

            ProjectEditor ed;
            ed.reset (p);
            expect (! ed.canUndo());
            expect (! ed.apply ("nada", [] (Project&) { return false; }));
            expect (! ed.canUndo());

            expect (ed.apply ("apagar", [&] (Project& pr) { return deleteClip (pr, clip.id); }));
            expect (ed.project().tracks[0].clips.empty());
            expect (ed.canUndo() && ! ed.canRedo());
            expect (ed.undo());
            expectEquals ((int) ed.project().tracks[0].clips.size(), 1);
            expect (ed.canRedo());
            expect (ed.redo());
            expect (ed.project().tracks[0].clips.empty());
        }

        beginTest ("ProjectEditor setMeta muda tempo sem entrar no desfazer");
        {
            Project p;
            const auto t = addTrack (p, instrumentSource(), "B");
            auto clip = c ("a.wav", 0, 100);
            placeClip (p, t, clip);

            ProjectEditor ed;
            ed.reset (p);
            expect (ed.setMeta (90.0, 3));
            expectEquals (ed.project().bpm, 90.0);
            expectEquals (ed.project().beatsPerBar, 3);
            expect (! ed.canUndo());
            expect (! ed.setMeta (90.0, 3), "sem mudanca");

            expect (ed.apply ("apagar", [&] (Project& pr) { return deleteClip (pr, clip.id); }));
            expect (ed.setMeta (140.0, 4));
            expect (ed.undo());
            expectEquals ((int) ed.project().tracks[0].clips.size(), 1);
            expectEquals (ed.project().bpm, 140.0);   // desfazer a edicao nao volta o tempo
            expectEquals (ed.project().beatsPerBar, 4);
        }

        beginTest ("loadProject usa o .tmp quando falta o projeto.json");
        {
            const auto dir = juce::File::createTempFile ("bbproj");
            dir.createDirectory();
            Project p;
            p.bpm = 77.0;
            juce::String err;
            const auto json = dir.getChildFile ("projeto.json");
            expect (saveProject (p, json, err), err);
            expect (saveProject (p, json, err), err);   // substitui um projeto.json existente
            expect (! dir.getChildFile ("projeto.json.tmp").exists());
            expect (json.moveFileTo (dir.getChildFile ("projeto.json.tmp")));

            Project q;
            expect (loadProject (json, q, err), err);
            expectEquals (q.bpm, 77.0);
            dir.deleteRecursively();
        }
    }
};

static TimelineModelTests timelineModelTests;

} // namespace bb
