// Testes da fase 2: modelo da timeline (projeto, faixas, clipes, JSON, desfazer).

#include <juce_core/juce_core.h>

#include "LegacySourceHelpers.h"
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

        beginTest ("instrumentos: adicionar, remover e limite");
        {
            Project p;
            expect (p.instruments.empty() && p.tracks.empty(), "projeto novo vazio");
            InstrumentInput midi;
            midi.kind = InputKind::midi;
            midi.midiInput = "edrum-id";
            const auto a = addInstrument (p, midi, L"Bateria");
            expect (a.isNotEmpty());
            const auto* inst = findInstrument (p, a);
            expect (inst != nullptr && inst->name == L"Bateria" && inst->input == midi && ! inst->monitor);
            expect (findInstrument (p, "nao-existe") == nullptr && findInstrument (p, {}) == nullptr);
            InstrumentInput app;
            app.kind = InputKind::app;
            app.appExe = "Chrome.exe";
            const auto b = addInstrument (p, app, {});
            expect (findInstrument (p, b)->name == "chrome" && findInstrument (p, b)->input.appExe == "chrome.exe");

            for (int i = 2; i < maxInstruments; ++i)
                expect (addInstrument (p, midi, "x").isNotEmpty());
            expectEquals ((int) p.instruments.size(), 16);
            expect (addInstrument (p, midi, "x").isEmpty(), "limite de 16");

            Track t1, t2, t3;
            t1.id = "t1"; t1.instrumentId = a; t1.armed = true;
            t2.id = "t2"; t2.instrumentId = a;
            t3.id = "t3"; t3.instrumentId = b; t3.armed = true;
            p.tracks = { t1, t2, t3 };
            expect (removeInstrument (p, a));
            expect (! removeInstrument (p, a));
            expectEquals ((int) p.instruments.size(), 15);
            expect (findTrack (p, "t1")->instrumentId.isEmpty() && ! findTrack (p, "t1")->armed);
            expect (findTrack (p, "t2")->instrumentId.isEmpty());
            expect (findTrack (p, "t3")->instrumentId == b && findTrack (p, "t3")->armed);
        }

        beginTest ("addTrack por instrumento e setTrackInstrument");
        {
            Project p;
            InstrumentInput midi;
            midi.kind = InputKind::midi;
            const auto a = addInstrument (p, midi, "A");
            const auto b = addInstrument (p, midi, "B");
            const auto t = addTrack (p, a, "Faixa A");
            expect (t.isNotEmpty() && findTrack (p, t)->instrumentId == a);
            expect (addTrack (p, juce::String ("nao-existe"), "x").isEmpty(), "instrumento inexistente: projeto intacto");
            expectEquals ((int) p.tracks.size(), 1);
            const auto free = addTrack (p, juce::String(), "Importado");
            expect (free.isNotEmpty() && findTrack (p, free)->instrumentId.isEmpty());

            findTrack (p, t)->armed = true;
            expect (setTrackInstrument (p, t, b) && findTrack (p, t)->instrumentId == b && findTrack (p, t)->armed);
            expect (! setTrackInstrument (p, t, b), "nada mudou");
            expect (! setTrackInstrument (p, t, "nao-existe") && ! setTrackInstrument (p, "nao-existe", b));
            expect (setTrackInstrument (p, t, {}) && findTrack (p, t)->instrumentId.isEmpty() && ! findTrack (p, t)->armed,
                    "sem instrumento: desarma");
            const auto none = addInstrument (p, InstrumentInput{}, "Nada");
            findTrack (p, t)->armed = true;
            expect (setTrackInstrument (p, t, none) && ! findTrack (p, t)->armed, "entrada nenhuma: desarma");

            for (int i = 2; i < maxTracks; ++i)
                expect (addTrack (p, a, "x").isNotEmpty());
            expect (addTrack (p, a, "x").isEmpty(), "limite de 16 faixas");
            expectEquals ((int) p.instruments.size(), 3, "faixas não criam instrumentos");
        }

        beginTest ("JSON v4 ida e volta: 3 instrumentos e faixas apontando");
        {
            Project p;
            p.bpm = 93.5; p.beatsPerBar = 3; p.loopStart = 10; p.loopEnd = 99; p.loopOn = true;
            InstrumentInput midi;
            midi.kind = InputKind::midi; midi.midiInput = "kb-id"; midi.midiInputName = "Master25";
            InstrumentInput audio;
            audio.kind = InputKind::audio; audio.left = 0; audio.right = 1;
            InstrumentInput app;
            app.kind = InputKind::app; app.appExe = "chrome.exe";
            const auto im = addInstrument (p, midi, L"Teclado");
            const auto ia = addInstrument (p, audio, L"Guitarra");
            const auto ip = addInstrument (p, app, {});
            auto* m = findInstrument (p, im);
            m->plugin = { "builtin:sons", "U09OUw==" };
            m->effects = { { "C:/fx/Reverb.vst3", "UkVW", false }, { "C:/fx/Delay.vst3", "REVM", true } };
            m->profile = "Nexus"; m->gainDb = -3.0f; m->monitor = true;
            findInstrument (p, ia)->effects = { { "C:/fx/Amp.vst3", {}, false } };

            const auto t1 = addTrack (p, Source{}, L"Teclas");
            const auto t2 = addTrack (p, Source{}, L"Guitarra");
            const auto t3 = addTrack (p, Source{}, L"Importado");
            findTrack (p, t1)->instrumentId = im;
            findTrack (p, t2)->instrumentId = ia;
            auto* tr = findTrack (p, t1);
            tr->gainDb = -4.5f; tr->mute = true; tr->solo = true; tr->armed = true;
            auto clip = c (L"take1.wav", 1000, 200);
            clip.offset = 50; clip.fileLength = 400;
            placeClip (p, t1, clip);

            const auto v = toVar (p);
            expectEquals ((int) v.getProperty ("versao", 0), 4);
            expect (v.getProperty ("instrumentos", {}).isArray());
            Project q;
            juce::String err;
            expect (fromVar (juce::JSON::parse (juce::JSON::toString (v)), q, err), err);
            expectEquals (q.bpm, p.bpm);
            expectEquals (q.beatsPerBar, p.beatsPerBar);
            expectEquals ((int) q.loopStart, 10); expectEquals ((int) q.loopEnd, 99); expect (q.loopOn);
            expectEquals ((int) q.instruments.size(), 3);
            if (q.instruments.size() == 3)
            {
                const auto& a = q.instruments[0];
                expect (a.id == im && a.name == L"Teclado" && a.input == midi && a.input.midiInputName == "Master25");
                expect (a.plugin == m->plugin && a.effects.size() == 2 && a.profile == "Nexus" && a.monitor);
                if (a.effects.size() == 2)
                    expect (a.effects[0] == m->effects[0] && a.effects[1] == m->effects[1] && a.effects[1].bypass);
                expectEquals (a.gainDb, -3.0f);
                expect (q.instruments[1].id == ia && q.instruments[1].input == audio && q.instruments[1].effects.size() == 1);
                expect (q.instruments[2].id == ip && q.instruments[2].input == app && q.instruments[2].name == "chrome");
            }
            expectEquals ((int) q.tracks.size(), 3);
            if (q.tracks.size() == 3)
            {
                const auto& a = q.tracks[0];
                expect (a.id == t1 && a.name == L"Teclas" && a.instrumentId == im);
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
                expect (q.tracks[1].instrumentId == ia);
                expect (q.tracks[2].instrumentId.isEmpty());
            }

            auto bad = juce::JSON::parse (juce::JSON::toString (v));
            bad.getProperty ("faixas", {})[1].getDynamicObject()->setProperty ("instrumento", "sumiu");
            expect (fromVar (bad, q, err), err);
            expect (q.tracks[1].instrumentId.isEmpty() && ! q.tracks[1].armed, "id desconhecido -> sem origem");

            bad.getDynamicObject()->setProperty ("versao", 5);
            expect (! fromVar (bad, q, err));
            expect (err.isNotEmpty());
        }

        beginTest ("JSON v3: EDRUM->SSD5, Entrada 1 e Chrome viram 3 instrumentos");
        {
            const auto text = juce::String (
                "{\"versao\":3,\"taxa\":48000,\"bpm\":120,\"compasso\":4,\"loop\":{},\"faixas\":["
                "{\"id\":\"a\",\"nome\":\"Bateria\",\"origem\":{\"tipo\":\"instrumento\",\"midi\":\"edrum-id\",\"midiNome\":\"EDRUM\"},"
                "\"ganhoDb\":-3,\"mudo\":false,\"solo\":false,\"armada\":true,\"ouvir\":true,"
                "\"instrumento\":{\"plugin\":\"C:/x/SSDSampler5.vst3\",\"estado\":\"QUJD\",\"perfil\":\"Nexus\"},\"clipes\":[]},"
                "{\"id\":\"b\",\"nome\":\"Guitarra\",\"origem\":{\"tipo\":\"entrada\",\"esq\":0,\"dir\":-1},"
                "\"ganhoDb\":-1.5,\"ouvir\":false,\"clipes\":[]},"
                "{\"id\":\"c\",\"nome\":\"Chrome\",\"origem\":{\"tipo\":\"programa\",\"exe\":\"chrome.exe\"},"
                "\"ganhoDb\":2,\"ouvir\":true,\"solo\":true,\"clipes\":[]}]}");
            Project p;
            juce::String err;
            expect (fromVar (juce::JSON::parse (text), p, err), err);
            expectEquals ((int) p.instruments.size(), 3);
            expectEquals ((int) p.tracks.size(), 3);
            if (p.instruments.size() == 3 && p.tracks.size() == 3)
            {
                const auto& d = p.instruments[0];
                expect (d.name == "Bateria" && d.input.kind == InputKind::midi && d.input.midiInput == "edrum-id"
                        && d.input.midiInputName == "EDRUM");
                expect (d.plugin.path == "C:/x/SSDSampler5.vst3" && d.plugin.stateBase64 == "QUJD" && d.profile == "Nexus");
                expect (d.monitor && d.effects.empty());
                expectEquals (d.gainDb, -3.0f);
                const auto& g = p.instruments[1];
                expect (g.name == "Guitarra" && g.input.kind == InputKind::audio && g.input.left == 0 && g.input.right == -1);
                expect (! g.monitor && g.plugin.path.isEmpty());
                expectEquals (g.gainDb, -1.5f);
                const auto& w = p.instruments[2];
                expect (w.name == "Chrome" && w.input.kind == InputKind::app && w.input.appExe == "chrome.exe" && w.monitor);
                expectEquals (w.gainDb, 2.0f);

                for (size_t i = 0; i < 3; ++i)
                {
                    expect (p.tracks[i].instrumentId == p.instruments[i].id);
                    expectEquals (p.tracks[i].gainDb, p.instruments[i].gainDb, "faixa mantem o volume; instrumento copia");
                }
                expect (p.tracks[0].armed && p.tracks[2].solo);
                expect (trackSource (p, p.tracks[0]) == instrumentSource ("edrum-id") && trackMonitor (p, p.tracks[0]));
                expect (trackPluginPath (p, p.tracks[0]) == "C:/x/SSDSampler5.vst3");
                expectEquals (trackInstrumentIndex (p, p.tracks[0]), 0);
                expectEquals (trackInstrumentIndex (p, 2), 2);
                expectEquals (trackInstrumentIndex (p, 3), -1, "faixa que nao existe");
            }
        }

        beginTest ("JSON v3: faixas de mesma origem compartilham o instrumento");
        {
            const auto track = [] (const char* id, const char* plugin, bool monitor, int gain)
            {
                return juce::String ("{\"id\":\"") + id + "\",\"nome\":\"" + id + "\",\"origem\":{\"tipo\":\"instrumento\","
                       "\"midi\":\"kb\"},\"ganhoDb\":" + juce::String (gain) + ",\"ouvir\":" + (monitor ? "true" : "false")
                       + ",\"instrumento\":{\"plugin\":\"" + plugin + "\",\"estado\":\"\",\"perfil\":\"\"},\"clipes\":[]}";
            };
            const auto text = juce::String ("{\"versao\":3,\"faixas\":[") + track ("a", "builtin:sons", false, -2) + ","
                              + track ("b", "builtin:sons", true, -5) + "," + track ("c", "builtin:bateria", false, 0)
                              + ",{\"id\":\"d\",\"origem\":{\"tipo\":\"entrada\",\"esq\":1},\"clipes\":[]}"
                              + ",{\"id\":\"e\",\"origem\":{\"tipo\":\"entrada\",\"esq\":1},\"clipes\":[]}"
                              + ",{\"id\":\"f\",\"origem\":{\"tipo\":\"nenhuma\"},\"ganhoDb\":-4,\"armada\":true,\"clipes\":[]}]}";
            Project p;
            juce::String err;
            expect (fromVar (juce::JSON::parse (text), p, err), err);
            expectEquals ((int) p.instruments.size(), 3, "a+b, c, d+e");
            expectEquals ((int) p.tracks.size(), 6);
            if (p.tracks.size() == 6 && p.instruments.size() == 3)
            {
                expect (p.tracks[0].instrumentId == p.tracks[1].instrumentId);
                expect (p.tracks[2].instrumentId != p.tracks[0].instrumentId);
                expect (p.tracks[3].instrumentId == p.tracks[4].instrumentId);
                expect (p.tracks[5].instrumentId.isEmpty() && ! p.tracks[5].armed);
                expect (p.instruments[0].monitor, "ouvir de qualquer faixa vale para o instrumento");
                expectEquals (p.instruments[0].gainDb, -2.0f, "volume da primeira faixa");
                expectEquals (p.tracks[0].gainDb, -2.0f);
                expectEquals (p.tracks[1].gainDb, -5.0f, "cada faixa mantem o seu volume");
                expectEquals (p.tracks[5].gainDb, -4.0f, "faixa sem origem mantem o volume");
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
                expectEquals ((int) p.instruments.size(), 1);
                if (p.tracks.size() == 1 && p.instruments.size() == 1)
                {
                    const auto& a = p.instruments[0];
                    expect (trackSource (p, p.tracks[0]) == instrumentSource ("edrum-id") && a.input.midiInputName == "EDRUM");
                    expect (a.plugin.path == "C:/x/SSD5.vst3" && a.plugin.stateBase64 == "QUJD" && a.profile == "Nexus");
                    expect (a.monitor, "continua soando como antes");
                }

                Project q;   // legado vazio: instrumento sem plugin, sem erro
                expect (fromVar (juce::JSON::parse (text (version)), q, err), err);
                expectEquals ((int) q.tracks.size(), 1);
                if (q.tracks.size() == 1)
                {
                    expect (trackSource (q, q.tracks[0]) == instrumentSource());
                    expect (trackPluginPath (q, q.tracks[0]).isEmpty());
                }
            }
        }

        beginTest ("JSON v2: entrada com canal invalido");
        {
            const auto text = juce::String ("{\"versao\":2,\"faixas\":["
                                            "{\"id\":\"a\",\"origem\":{\"tipo\":\"entrada\",\"esq\":-2,\"dir\":1}},"
                                            "{\"id\":\"b\",\"origem\":{\"tipo\":\"entrada\",\"esq\":0,\"dir\":-7}}]}");
            Project q;
            juce::String err;
            expect (fromVar (juce::JSON::parse (text), q, err), err);
            expectEquals ((int) q.tracks.size(), 2);
            if (q.tracks.size() == 2)
            {
                expect (trackSource (q, q.tracks[0]) == Source{}, "esq < 0 -> sem origem");
                expect (trackSource (q, q.tracks[1]) == inputSource (0, -1), "dir < -1 -> mono");
            }
        }

        beginTest ("JSON v1 migra as 5 origens antigas");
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
            expectEquals ((int) p.instruments.size(), 4);
            if (p.tracks.size() == 5)
            {
                expect (trackSource (p, p.tracks[0]) == instrumentSource() && trackMonitor (p, p.tracks[0]));
                expect (trackSource (p, p.tracks[1]) == appSource ("chrome.exe") && trackMonitor (p, p.tracks[1]));
                expect (trackSource (p, p.tracks[2]) == inputSource (0) && ! trackMonitor (p, p.tracks[2]));
                expect (trackSource (p, p.tracks[3]) == inputSource (1));
                expect (trackSource (p, p.tracks[4]) == Source{});
                expectEquals (p.tracks[1].gainDb, -3.0f);
                expectEquals (trackInstrument (p, p.tracks[1])->gainDb, -3.0f);
                expectEquals (p.tracks[3].gainDb, 2.0f);
            }

            Project q;
            expect (fromVar (juce::JSON::parse (juce::JSON::toString (toVar (p))), q, err), err);
            expectEquals ((int) q.tracks.size(), 5);
            if (q.tracks.size() == 5)
                for (size_t i = 0; i < 5; ++i)
                {
                    expect (trackSource (q, q.tracks[i]) == trackSource (p, p.tracks[i]));
                    expect (q.tracks[i].name == p.tracks[i].name);
                    expectEquals (q.tracks[i].gainDb, p.tracks[i].gainDb);
                    expectEquals (trackInstrumentIndex (q, q.tracks[i]), trackInstrumentIndex (p, p.tracks[i]));
                    expectEquals ((int) q.tracks[i].clips.size(), 1);
                    expect (q.tracks[i].clips[0].file == p.tracks[i].clips[0].file);
                }
        }

        beginTest ("isDrumInstrument e instrumentDefaultName");
        {
            Instrument i;
            i.input.kind = InputKind::midi;
            expect (! isDrumInstrument (i));
            i.plugin.path = "builtin:bateria";
            expect (isDrumInstrument (i));
            i.plugin.path = "builtin:sons";
            expect (! isDrumInstrument (i));
            i.plugin.path = "C:/VST3/SSDSampler5.vst3";
            expect (isDrumInstrument (i));
            i.plugin.path = "C:/VST3/Pianoteq.vst3";
            expect (! isDrumInstrument (i));
            i.profile = "Nexus";
            expect (isDrumInstrument (i), "perfil de mapeamento = bateria");
            expect (usesProfile (i));
            i.plugin.path = "builtin:sons";
            expect (! isDrumInstrument (i), "Sons Backbeat com perfil antigo continua melódico");
            expect (! usesProfile (i));
            i.plugin.path = "C:/VST3/Pianoteq.vst3";

            InstrumentInput in;
            in.kind = InputKind::midi;
            expectEquals (instrumentDefaultName (in), juce::String ("Teclado"));
            expectEquals (instrumentDefaultName (in, { "builtin:sons" }), juce::String ("Sons"));
            expectEquals (instrumentDefaultName (in, { "builtin:bateria" }), juce::String ("Bateria"));
            expectEquals (instrumentDefaultName (in, { "C:\\VST3\\SSDSampler5.vst3" }), juce::String ("SSDSampler5"));
            in.kind = InputKind::audio; in.left = 0;
            expect (instrumentDefaultName (in) == L"Entrada 1");
            in.right = 1;
            expect (instrumentDefaultName (in) == L"Entrada 1+2");
            in.kind = InputKind::app; in.appExe = "chrome.exe";
            expectEquals (instrumentDefaultName (in), juce::String ("chrome"));
            expectEquals (instrumentDefaultName ({}), juce::String ("Instrumento"));
        }

        beginTest ("adaptador provisorio: origem por faixa via instrumento");
        {
            Project p;
            const auto app = addTrack (p, appSource ("Chrome.exe"), "x");
            const auto in = addTrack (p, inputSource (0), "y");
            expectEquals ((int) p.instruments.size(), 2);
            expect (! trackMonitor (p, *findTrack (p, app)), "ouvir desligado em toda faixa nova");
            expect (trackSource (p, *findTrack (p, app)).appExe == "chrome.exe");
            expect (findInstrument (p, findTrack (p, in)->instrumentId)->name == "y");
            expect (setTrackMonitor (p, in, true) && trackMonitor (p, *findTrack (p, in)));
            expect (! setTrackMonitor (p, in, true));

            findTrack (p, in)->armed = true;
            expect (setTrackSource (p, in, Source{}));
            expect (! findTrack (p, in)->armed && findTrack (p, in)->instrumentId.isEmpty());
            expectEquals ((int) p.instruments.size(), 2, "instrumento sem faixa fica (a tela Instrumentos o gerencia)");
            expect (! setTrackMonitor (p, in, true), "sem instrumento");
            expect (setTrackSource (p, in, appSource ("spotify.exe")));
            expect (trackSource (p, *findTrack (p, in)) == appSource ("spotify.exe") && ! trackMonitor (p, *findTrack (p, in)));

            const auto ins = addTrack (p, instrumentSource ("edrum-id", "EDRUM"), "z");
            auto* inst = findInstrument (p, findTrack (p, ins)->instrumentId);
            inst->plugin.path = "builtin:bateria";
            inst->monitor = true;
            const auto keepId = inst->id;
            expect (setTrackSource (p, ins, instrumentSource ("kb-id")));
            expect (findTrack (p, ins)->instrumentId == keepId && findInstrument (p, keepId)->plugin.path == "builtin:bateria",
                    "so a faixa usa: muda a entrada e o plugin fica");
            expect (! findInstrument (p, keepId)->monitor);
            expect (setTrackSource (p, ins, inputSource (2)));
            expect (findInstrument (p, keepId)->plugin.path.isEmpty(), "entrada de audio nao tem plugin");

            findTrack (p, app)->instrumentId = keepId;   // compartilhado
            expect (setTrackSource (p, ins, appSource ("a.exe")));
            expect (findTrack (p, ins)->instrumentId != keepId && findTrack (p, app)->instrumentId == keepId);
            expect (! setTrackSource (p, "nao-existe", Source{}));

            {   // compartilhado: o novo instrumento leva a cadeia e o volume (plugin e perfil só se MIDI)
                Project s;
                const auto x = addTrack (s, instrumentSource ("kb"), "x");
                const auto y = addTrack (s, Source{}, "y");
                const auto z = addTrack (s, Source{}, "z");
                auto* shared = findInstrument (s, findTrack (s, x)->instrumentId);
                shared->plugin = { "builtin:sons", "U09OUw==" };
                shared->effects = { { "C:/fx/Rev.vst3", "UkVW", true } };
                shared->profile = "Nexus";
                shared->gainDb = -4.0f;
                const auto sharedId = shared->id;
                findTrack (s, y)->instrumentId = sharedId;
                findTrack (s, z)->instrumentId = sharedId;
                expect (setTrackSource (s, y, instrumentSource ("outro")));
                const auto* ny = trackInstrument (s, *findTrack (s, y));
                expect (ny != nullptr && ny->id != sharedId);
                expect (ny->plugin.path == "builtin:sons" && ny->plugin.stateBase64 == "U09OUw==" && ny->profile == "Nexus");
                expect (ny->effects.size() == 1 && ny->effects[0].bypass);
                expectEquals (ny->gainDb, -4.0f);
                expect (ny->input.midiInput == "outro" && ! ny->monitor);
                expect (setTrackSource (s, z, inputSource (0)));
                const auto* nz = trackInstrument (s, *findTrack (s, z));
                expect (nz != nullptr && nz->id != sharedId && nz->plugin.path.isEmpty() && nz->profile.isEmpty());
                expect (nz->effects.size() == 1);
                expectEquals (nz->gainDb, -4.0f);
                expect (findInstrument (s, sharedId)->plugin.path == "builtin:sons", "o antigo continua com a faixa x");
            }

            expect (sourceDefaultName (inputSource (0, 1)) == L"Entrada 1+2");
            expect (sourceDefaultName (appSource ("spotify.exe")) == L"spotify");
            expect (sourceDefaultName (instrumentSource()) == L"Instrumento");
            expect (sourceDefaultName (Source{}) == L"Faixa");
            expect (sourceColour (SourceKind::instrument) == 0xffff8a3c);
            expect (instrumentSource ("a", "X") == instrumentSource ("a", "Y") && ! (instrumentSource ("a") == instrumentSource ("b")));
            expect (inputSource (0, 1).isStereo() && ! inputSource (0).isStereo() && instrumentSource().isStereo());
            expect (! Source{}.canRecord() && instrumentSource().canRecord());
            for (const auto& s : { instrumentSource ("m", "M"), inputSource (1, 2), appSource ("x.exe"), Source{} })
                expect (sourceOf (inputOf (s)) == s);

            Project full;
            for (int i = 0; i < maxTracks; ++i)
                expect (addTrack (full, inputSource (0), "x").isNotEmpty());
            expectEquals ((int) full.instruments.size(), 16);
            removeTrack (full, full.tracks[0].id);
            expect (addTrack (full, inputSource (1), "y").isEmpty(), "instrumento sem faixa continua no projeto: limite de 16");
            expectEquals ((int) full.instruments.size(), 16);
            expect (addTrack (full, Source{}, "livre").isNotEmpty(), "faixa sem origem nao usa instrumento");

            Project busy;   // addTrack que falha nao muda o projeto
            for (int i = 0; i < maxTracks; ++i)
                addTrack (busy, Source{}, "x");
            addInstrument (busy, inputOf (inputSource (0)), "solto");
            expect (addTrack (busy, inputSource (1), "y").isEmpty());
            expectEquals ((int) busy.instruments.size(), 1);
        }

        beginTest ("ProjectEditor: estado, perfil e entrada MIDI do instrumento fora do desfazer");
        {
            Project p;
            InstrumentInput midi;
            midi.kind = InputKind::midi; midi.midiInput = "old";
            const auto id = addInstrument (p, midi, "Bateria");
            findInstrument (p, id)->plugin.path = "C:/x/SSD5.vst3";
            findInstrument (p, id)->effects = { { "C:/fx/A.vst3" } };
            ProjectEditor ed;
            ed.reset (p);
            expect (ed.apply ("renomear", [&] (Project& pr) { findInstrument (pr, id)->name = "B"; return true; }));
            expect (ed.setPluginState (id, -1, "U1RB"));
            expect (! ed.setPluginState (id, -1, "U1RB"));
            expect (ed.setPluginState (id, 0, "RUZY"));
            expect (! ed.setPluginState (id, 1, "x") && ! ed.setPluginState ("nao", -1, "x"));
            expect (ed.setInstrumentProfile (id, "Nexus"));
            expect (ed.renameInstrumentProfile ("Nexus", "Nexus 2"));
            expect (ed.setMidiInputId (id, "new"));
            expect (ed.setEffectBypass (id, 0, true) && ! ed.setEffectBypass (id, 0, true));
            expect (! ed.setEffectBypass (id, 3, true) && ! ed.setEffectBypass ("nao", 0, true));
            expect (ed.undo());
            const auto* i = findInstrument (ed.project(), id);
            expect (i->name == "Bateria");
            expect (i->plugin.stateBase64 == "U1RB" && i->effects[0].stateBase64 == "RUZY" && i->profile == "Nexus 2");
            expect (i->effects[0].bypass, "bypass fica fora do desfazer");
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
