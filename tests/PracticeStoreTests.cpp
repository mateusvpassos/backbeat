// Biblioteca e recordes do Praticar: músicas embutidas e importadas, recordes (só sem treino e sem falha, só quando
// bate o placar, estrelas guardam o melhor), escrita atômica e ajustes pratica.*.

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include "practice/PracticeStore.h"

namespace bb::testing
{

using namespace bb::practice;

class PracticeStoreTests final : public juce::UnitTest
{
public:
    PracticeStoreTests() : juce::UnitTest ("PracticeStore", "Backbeat") {}

    void runTest() override
    {
        const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("bb-practice-store-test");
        root.deleteRecursively();
        const auto data = root.getChildFile ("dados");
        const auto builtin = root.getChildFile ("songs");
        builtin.createDirectory();

        // duas músicas embutidas (index.json define a ordem)
        for (const char* id : { "zeta", "alfa" })
        {
            Song s;
            s.id = id;
            s.title = id;
            s.kind = "keys";
            s.tempo = { { 0, 120 } };
            Part p;
            p.name = "Piano";
            p.preset = "grand";
            for (int i = 0; i < 12; ++i)
                p.notes.push_back ({ (double) i, 1.0, 60 + i, 90 });
            s.parts.push_back (p);
            s.lengthBeats = 12;
            builtin.getChildFile (juce::String (id) + ".json").replaceWithText (juce::JSON::toString (songToJson (s)));
        }
        builtin.getChildFile ("index.json").replaceWithText (
            R"([{"id":"zeta","file":"zeta.json"},{"id":"alfa","file":"alfa.json"}])");

        PracticeStore store (data, builtin);
        store.moveToTrash = [] (const juce::File& f) { return f.deleteFile(); };

        beginTest (L"músicas embutidas na ordem do index");
        expectEquals ((int) store.songs().size(), 2);
        expectEquals (store.songs()[0].id, juce::String ("zeta"));
        expect (store.find ("alfa") != nullptr && store.find ("nada") == nullptr);

        beginTest (L"importar copia o arquivo; apagar usa a Lixeira");
        {
            const auto midi = root.getChildFile ("Escala.mid");
            writeMidi (midi);
            juce::String error;
            const auto id = store.importMidi (midi, error);
            expect (id.has_value(), error);
            if (id.has_value())
            {
                expectEquals (*id, juce::String ("midi:Escala.mid"));
                expect (store.importedFolder().getChildFile ("Escala.mid").existsAsFile());
                expect (midi.existsAsFile());   // a origem fica
                expectEquals ((int) store.songs().size(), 3);

                juce::String again;
                const auto second = store.importMidi (midi, again);   // mesmo arquivo: cópia com outro nome
                expect (second.has_value() && *second != *id);
                if (second.has_value())
                    expect (store.deleteImported (*second, again), again);

                // outra instância enxerga as importadas
                PracticeStore other (data, builtin);
                expectEquals ((int) other.songs().size(), 3);

                Game::Summary played;
                played.score = 300;
                played.stars = 3;
                const auto midiKey = recordKey (*store.find (*id), Mode::keys, Difficulty::easy, 0);
                store.submit (midiKey, played);
                expect (store.record (midiKey) != nullptr);

                juce::String err;
                expect (! store.deleteImported ("zeta", err));   // embutida não apaga
                expect (store.deleteImported (*id, err), err);
                expect (store.record (midiKey) == nullptr);   // o recorde vai junto
                PracticeStore afterDelete (data, builtin);
                expect (afterDelete.record (midiKey) == nullptr);
                expect (! store.importedFolder().getChildFile ("Escala.mid").existsAsFile());
                expectEquals ((int) store.songs().size(), 2);
            }

            const auto bad = root.getChildFile ("ruim.mid");
            bad.replaceWithText ("nao e midi");
            juce::String error2;
            expect (! store.importMidi (bad, error2).has_value() && error2.isNotEmpty());
            expect (store.importedFolder().findChildFiles (juce::File::findFiles, false, "*.mid").isEmpty());
        }

        beginTest (L"recordes: treino e falha não gravam");
        {
            const auto key = recordKey (*store.find ("alfa"), Mode::keys, Difficulty::easy, 0);
            expectEquals (key, juce::String ("alfa|keys|easy"));

            auto summary = [] (int score, int stars, bool practice = false, bool failed = false)
            {
                Game::Summary s;
                s.score = score;
                s.stars = stars;
                s.practice = practice;
                s.failed = failed;
                s.maxCombo = 7;
                s.accuracy = 0.8;
                return s;
            };

            expect (! store.submit (key, summary (5000, 4, true)).changed);
            expect (! store.submit (key, summary (5000, 4, false, true)).changed);
            expect (store.record (key) == nullptr);

            const auto first = store.submit (key, summary (1000, 2));
            expect (first.changed && first.newRecord);
            expectEquals (store.record (key)->score, 1000);
            expect (store.recordsFile().existsAsFile());

            beginTest (L"recordes: só grava quando bate o placar; estrelas guardam o melhor");
            expect (! store.submit (key, summary (900, 2)).changed);
            expectEquals (store.record (key)->score, 1000);

            const auto stars = store.submit (key, summary (900, 4));   // menos pontos, mais estrelas
            expect (stars.changed && ! stars.newRecord);
            expectEquals (store.record (key)->score, 1000);
            expectEquals (store.record (key)->stars, 4);

            const auto better = store.submit (key, summary (2000, 3));   // mais pontos, menos estrelas: guarda as 4
            expect (better.newRecord);
            expectEquals (store.record (key)->score, 2000);
            expectEquals (store.record (key)->stars, 4);
            expectEquals (store.bestStars (*store.find ("alfa"), Mode::keys, 0), 4);
            expectEquals (store.bestStars (*store.find ("alfa"), Mode::pads, 0), 0);

            beginTest (L"recordes persistem (escrita atômica, sem temporário sobrando)");
            PracticeStore other (data, builtin);
            expect (other.record (key) != nullptr, "reler recordes");
            if (other.record (key) != nullptr)
            {
                expectEquals (other.record (key)->score, 2000);
                expectEquals (other.record (key)->stars, 4);
                expectEquals (other.record (key)->combo, 7);
            }
            const auto leftovers = store.recordsFile().getParentDirectory().findChildFiles (juce::File::findFiles, false, "*");
            expect (leftovers.size() == 1, juce::String (leftovers.size()) + " arquivos: " + (leftovers.isEmpty() ? juce::String() : leftovers[0].getFileName()));

            beginTest (L"recordes: primeiro placar zero não é recorde; placar igual não substitui");
            {
                const auto zeroKey = recordKey (*store.find ("alfa"), Mode::pads, Difficulty::medium, 0);
                const auto z = store.submit (zeroKey, summary (0, 1));
                expect (z.changed && ! z.newRecord);
                expect (store.record (zeroKey) != nullptr);

                const auto tieKey = recordKey (*store.find ("alfa"), Mode::pads, Difficulty::hard, 0);
                store.submit (tieKey, summary (500, 2));
                const auto stamp = store.record (tieKey)->date;
                auto tie = summary (500, 2);
                tie.maxCombo = 99;
                expect (! store.submit (tieKey, tie).changed);
                expectEquals (store.record (tieKey)->combo, 7);
                expectEquals (store.record (tieKey)->date, stamp);
            }

            beginTest (L"melhores estrelas = o maior entre as dificuldades");
            {
                const auto& alfa = *store.find ("alfa");
                store.submit (recordKey (alfa, Mode::pads, Difficulty::easy, 0), summary (100, 2));
                store.submit (recordKey (alfa, Mode::pads, Difficulty::expert, 0), summary (100, 5));
                expectEquals (store.bestStars (alfa, Mode::pads, 0), 5);
            }

            beginTest (L"recordes.json corrompido: reler não quebra e começa vazio");
            {
                store.recordsFile().replaceWithText ("{ isto nao e json");
                PracticeStore broken (data, builtin);
                expectEquals ((int) broken.songs().size(), 2);
                expect (broken.record (key) == nullptr);
                const auto again = broken.submit (key, summary (10, 1));   // volta a gravar normalmente
                expect (again.changed);
                PracticeStore reread (data, builtin);
                expect (reread.record (key) != nullptr);
            }

            beginTest (L"importadas guardam recorde por parte");
            Song midi;
            midi.id = "midi:x.mid";
            midi.kind = "midi";
            expectEquals (recordKey (midi, Mode::pads, Difficulty::expert, 2), juce::String ("midi:x.mid#2|pads|expert"));
        }

        beginTest (L"ajustes pratica.*: padrões e ida e volta");
        {
            Settings settings (root.getChildFile ("ajustes"));
            auto p = loadPrefs (settings);
            expect (p.range == std::make_pair (48, 72));
            expect (! p.bandOn);
            expectWithinAbsoluteError (p.bandVolume, 0.7, 1e-9);
            expectEquals (p.kit, juce::String ("acustico"));
            expect (p.mode == Mode::keys && p.diff == Difficulty::easy);
            expectEquals (p.speed, 1.0);

            p.range = { 36, 96 };
            p.bandOn = true;
            p.bandVolume = 0.4;
            p.kit = "808";
            p.mode = Mode::pads;
            p.diff = Difficulty::expert;
            p.speed = 0.75;
            p.loopBars = 4;
            p.wait = true;
            p.songId = "alfa";
            p.parts["alfa|keys"] = 1;
            savePrefs (settings, p);
            settings.save();

            Settings reread (root.getChildFile ("ajustes"));
            reread.load();
            const auto q = loadPrefs (reread);
            expect (q.range == std::make_pair (36, 96));
            expect (q.bandOn && q.wait);
            expectWithinAbsoluteError (q.bandVolume, 0.4, 1e-9);
            expectEquals (q.kit, juce::String ("808"));
            expect (q.mode == Mode::pads && q.diff == Difficulty::expert);
            expectEquals (q.speed, 0.75);
            expectEquals (q.loopBars, 4);
            expectEquals (q.songId, juce::String ("alfa"));
            expectEquals (q.parts.at ("alfa|keys"), 1);

            settings.set ("pratica", "velocidade", 0.6);   // fora dos valores permitidos
            settings.set ("pratica", "repetir", 3);
            settings.set ("pratica", "extensaoBaixa", 80);
            settings.set ("pratica", "extensaoAlta", 60);   // invertida: volta ao padrão
            const auto r = loadPrefs (settings);
            expectEquals (r.speed, 1.0);
            expectEquals (r.loopBars, 0);
            expect (r.range == std::make_pair (48, 72));
        }

        root.deleteRecursively();
    }

private:
    static void writeMidi (const juce::File& file)
    {
        juce::MidiMessageSequence seq;
        for (int i = 0; i < 12; ++i)
        {
            seq.addEvent (juce::MidiMessage::noteOn (1, 60 + i, (juce::uint8) 100), i * 480.0);
            seq.addEvent (juce::MidiMessage::noteOff (1, 60 + i), i * 480.0 + 400.0);
        }
        seq.updateMatchedPairs();
        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (480);
        mf.addTrack (seq);
        juce::FileOutputStream out (file);
        mf.writeTo (out);
    }
};

static PracticeStoreTests practiceStoreTests;

} // namespace bb::testing
