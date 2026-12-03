#include <juce_audio_basics/juce_audio_basics.h>

#include "practice/Chart.h"
#include "practice/Song.h"
#include "practice/TempoMap.h"

#include <cmath>
#include <set>
#include <vector>

#ifndef BACKBEAT_SONGS_DIR
 #error "BACKBEAT_SONGS_DIR deve apontar para assets/songs"
#endif

namespace bb::testing
{

using namespace bb::practice;

class PracticeChartTests final : public juce::UnitTest
{
public:
    PracticeChartTests() : juce::UnitTest ("PracticeChart", "Backbeat") {}

    void runTest() override
    {
        const auto songs = loadSongs();
        beginTest (L"músicas embutidas carregam");
        expectEquals ((int) songs.size(), 19);

        beginTest (L"compassos completos");
        for (const auto& s : songs)
        {
            double end = 0;
            for (const auto& x : s.parts[0].notes)
                end = std::max (end, x.b + x.d / 0.95);
            expectWithinAbsoluteError (s.lengthBeats, std::ceil (end / s.meter - 1e-6) * s.meter, 1e-6, s.id + ": fim fora do compasso");
            for (const auto& q : s.parts)
                for (const auto& x : q.notes)
                    expect (x.b < s.lengthBeats + 1e-6, s.id + " " + q.name + " passa do fim");
        }

        beginTest (L"charts: notas, extensões e pistas");
        const std::pair<int, int> ranges[] = { { 48, 72 }, { 36, 96 }, { 21, 108 } };
        const Difficulty diffs[] = { Difficulty::easy, Difficulty::medium, Difficulty::hard, Difficulty::expert };
        const std::set<int> easyLanes { 0, 1, 2, 7 }, mediumLanes { 0, 1, 2, 3, 5, 7 };
        for (const auto& s : songs)
            for (Mode mode : { Mode::keys, Mode::pads })
            {
                if (playableParts (s, mode).empty())
                    continue;
                for (Difficulty d : diffs)
                    for (auto range : ranges)
                    {
                        const auto ch = buildChart (s, mode, d, -1, range);
                        const auto tag = s.id + (mode == Mode::keys ? " keys " : " pads ") + juce::String ((int) d) + " " + juce::String (range.first);
                        expect (ch.notes.size() > 8, tag + ": poucas notas " + juce::String (ch.notes.size()));
                        std::set<std::pair<int, long long>> seen;
                        for (const auto& x : ch.notes)
                        {
                            expect (std::isfinite (x.t) && x.d >= 0, tag + ": tempo inválido");
                            if (mode == Mode::keys)
                                expect (x.lane >= range.first && x.lane <= range.second && x.lane == x.n, tag + ": nota fora do teclado");
                            else
                            {
                                expect (x.lane >= 0 && x.lane < 8 && laneForGmDrum (x.n) >= 0, tag + ": pista inválida");
                                if (d == Difficulty::easy) expect (easyLanes.count (x.lane) > 0, tag + ": pista fora do Fácil");
                                if (d == Difficulty::medium) expect (mediumLanes.count (x.lane) > 0, tag + ": pista fora do Médio");
                            }
                            expect (seen.insert ({ x.lane, std::llround (x.t * 10000.0) }).second, tag + ": duplicada");
                            expect (x.accent == (d == Difficulty::expert && mode == Mode::keys && x.v >= 105) || ! x.accent, tag + ": acento fora do Mestre");
                        }
                        if (mode == Mode::keys)
                            expect (ch.lowNote >= range.first - 1 && ch.highNote <= range.second + 1 && ch.lowNote < ch.highNote, tag + ": vista");
                        expect (ch.lengthSec > 1.5 && ! ch.beatLines.empty(), tag + ": comprimento");
                    }
            }

        beginTest (L"dificuldade: Fácil <= Médio <= Difícil");
        for (const auto& s : songs)
            for (Mode mode : { Mode::keys, Mode::pads })
            {
                if (playableParts (s, mode).empty())
                    continue;
                const auto n = [&] (Difficulty d) { return buildChart (s, mode, d, -1, { 36, 96 }).notes.size(); };
                expect (n (Difficulty::easy) <= n (Difficulty::medium) && n (Difficulty::medium) <= n (Difficulty::hard), s.id + ": escada");
            }

        beginTest (L"frases douradas, nível e partes");
        for (const auto& s : songs)
        {
            const int lvl = songLevel (s);
            expect (lvl >= 1 && lvl <= 5, s.id + ": nível " + juce::String (lvl));
            expect (defaultPart (s, s.kind == "pads" ? Mode::pads : Mode::keys) >= 0, s.id + ": parte padrão");
            const auto ch = buildChart (s, s.kind == "pads" ? Mode::pads : Mode::keys, Difficulty::hard, -1, { 36, 96 });
            for (int g : ch.goldPhrases)
                expect (g % 3 == 1, s.id + ": frase dourada fora do ciclo");
            for (const auto& x : ch.notes)
                expect (x.gold == (std::find (ch.goldPhrases.begin(), ch.goldPhrases.end(), x.phrase) != ch.goldPhrases.end()), s.id + ": gold");
            expect (! ch.goldPhrases.empty() || ch.notes.size() < 16, s.id + ": sem frase dourada");
        }
        expectEquals (laneForGmDrum (36), 0);
        expectEquals (laneForGmDrum (42), 2);
        expectEquals (laneForGmDrum (49), 7);
        expectEquals (laneForGmDrum (0), -1);

        beginTest (L"títulos acentuados sobrevivem ao JSON");
        const std::pair<const char*, const wchar_t*> titles[] = { { "frere", L"Frère Jacques" }, { "elise", L"Für Elise" }, { "canon", L"Cânone em Ré" },
                                                                    { "parabens", L"Parabéns pra Você" }, { "ode", L"Ode à Alegria" } };
        for (const auto& [id, title] : titles)
        {
            const auto* song = findSong (songs, id);
            expect (song != nullptr && song->title == juce::String (title), juce::String (id) + ": título");
        }

        beginTest (L"mão esquerda e banda");
        if (const auto* elise = findSong (songs, "elise"))
        {
            const auto hard = buildChart (*elise, Mode::keys, Difficulty::hard, -1, { 36, 96 });
            const auto small = buildChart (*elise, Mode::keys, Difficulty::hard, -1, { 48, 72 });
            expect (hard.notes.size() > small.notes.size(), "a mão esquerda entra com 37+ teclas");
            expect (small.acc.size() > hard.acc.size(), "o que o jogador cobre sai da banda");
        }
        else
            expect (false, "elise não encontrada");
        if (const auto* ode = findSong (songs, "ode"))
        {
            const auto ch = buildChart (*ode, Mode::keys, Difficulty::easy, -1, { 48, 72 });
            bool hasDrums = false, hasMelody = false;
            for (const auto& a : ch.acc)
                (ode->parts[(size_t) a.part].drums ? hasDrums : hasMelody) = true;
            expect (hasDrums && hasMelody, "banda traz bateria e baixo");
            for (size_t i = 1; i < ch.acc.size(); ++i)
                expect (ch.acc[i - 1].t <= ch.acc[i].t, "banda em ordem");
        }

        beginTest (L"paridade com o Rubato (valores do chart.js)");
        {
            struct Golden { const char* id; Mode mode; Difficulty diff; std::pair<int, int> range; size_t notes, acc; double length; std::vector<int> gold; int low, high, holds; };
            const Golden golden[] = {
                { "ode", Mode::keys, Difficulty::hard, { 36, 96 }, 94, 192, 37.055556, { 1 }, 36, 71, 39 },
                { "elise", Mode::keys, Difficulty::expert, { 36, 96 }, 104, 0, 23.608696, { 1 }, 36, 83, 2 },
                { "dembow", Mode::pads, Difficulty::medium, { 36, 96 }, 258, 148, 44.827660, { 1 }, 48, 72, 0 },
                { "montanha", Mode::keys, Difficulty::easy, { 48, 72 }, 121, 352, 64.769646, { 1, 4, 7 }, 48, 71, 9 },
                { "rock-de-garagem", Mode::pads, Difficulty::hard, { 21, 108 }, 222, 213, 33.452000, { 1, 4 }, 48, 72, 0 },
                { "canon", Mode::keys, Difficulty::expert, { 48, 72 }, 67, 34, 55.184211, { 1 }, 48, 71, 67 },
                { "greensleeves", Mode::keys, Difficulty::medium, { 21, 108 }, 74, 90, 59.1, { 1, 4, 7 }, 60, 83, 30 } };
            for (const auto& g : golden)
            {
                const auto* s = findSong (songs, g.id);
                if (s == nullptr) { expect (false, juce::String (g.id) + " não encontrada"); continue; }
                const auto ch = buildChart (*s, g.mode, g.diff, -1, g.range);
                const juce::String tag (g.id);
                expectEquals ((int) ch.notes.size(), (int) g.notes, tag + ": notas");
                expectEquals ((int) ch.acc.size(), (int) g.acc, tag + ": banda");
                expectWithinAbsoluteError (ch.lengthSec, g.length, 1e-5, tag + ": duração");
                expect (ch.goldPhrases == g.gold, tag + ": frases douradas");
                if (g.mode == Mode::keys)
                    expect (ch.lowNote == g.low && ch.highNote == g.high, tag + ": vista");
                expectEquals ((int) std::count_if (ch.notes.begin(), ch.notes.end(), [] (const ChartNote& n) { return n.hold; }), g.holds, tag + ": notas longas");
            }
        }

        beginTest (L"mapa de tempo");
        {
            const TempoMap m ({ { 0, 60 }, { 4, 120 } });
            expectWithinAbsoluteError (m.toSeconds (4), 4.0, 1e-12);
            expectWithinAbsoluteError (m.toSeconds (6), 5.0, 1e-12);
            expectWithinAbsoluteError (m.toBeats (5), 6.0, 1e-12);
            expectEquals (m.bpmAt (3.9), 60.0);
            expectEquals (m.bpmAt (4.0), 120.0);
            const TempoMap empty ({});
            expectWithinAbsoluteError (empty.toSeconds (2), 1.0, 1e-12);
            const TempoMap late ({ { 2, 90 } });
            expectWithinAbsoluteError (late.toSeconds (3), 3 * 60.0 / 90, 1e-12);
            const TempoMap unsorted ({ { 8, 240 }, { 0, 60 }, { 4, 120 } });
            for (double b = 0; b < 20; b += 0.37)
                expectWithinAbsoluteError (unsorted.toBeats (unsorted.toSeconds (b)), b, 1e-9, "ida e volta");
            if (const auto* montanha = findSong (songs, "montanha"))
            {
                const TempoMap mm (montanha->tempo);
                for (double b = 0; b < montanha->lengthBeats; b += 0.5)
                    expectWithinAbsoluteError (mm.toBeats (mm.toSeconds (b)), b, 1e-9, "Rei da Montanha");
            }
        }

        beginTest (L"JSON ida e volta");
        for (const auto& s : songs)
        {
            const auto back = songFromJson (juce::JSON::parse (juce::JSON::toString (songToJson (s))));
            expect (back.has_value(), s.id + ": não leu");
            if (! back)
                continue;
            expect (back->id == s.id && back->meter == s.meter && back->player == s.player && back->parts.size() == s.parts.size()
                        && back->tempo.size() == s.tempo.size() && back->lengthBeats == s.lengthBeats && back->builtin == s.builtin, s.id + ": cabeçalho");
            for (size_t i = 0; i < s.parts.size(); ++i)
                expect (back->parts[i].notes.size() == s.parts[i].notes.size() && back->parts[i].drums == s.parts[i].drums
                            && back->parts[i].autoPart == s.parts[i].autoPart && back->parts[i].name == s.parts[i].name, s.id + ": parte");
        }
        expect (! songFromJson (juce::var()).has_value());
        expect (! songFromJson (juce::JSON::parse ("{\"id\":\"x\"}")).has_value(), "sem partes");

        beginTest (L"MIDI sintético");
        {
            const auto data = writeMidi (480);
            juce::MemoryInputStream in (data.data(), data.size(), false);
            juce::String err;
            const auto s = songFromMidiStream (in, "Escala_teste.mid", err);
            expect (s.has_value(), "não importou: " + err);
            if (s)
            {
                expectEquals (s->meter, 3);
                expectEquals (s->title, juce::String ("Escala teste"));
                expectEquals (s->id, juce::String ("midi:Escala_teste.mid"));
                expect (! s->builtin && s->kind == "midi");
                expectEquals ((int) s->parts.size(), 2);
                expectEquals ((int) s->tempo.size(), 1);
                expectWithinAbsoluteError (s->tempo[0].bpm, 120.0, 1e-6);
                expect (! s->parts[0].drums && s->parts[0].preset == "grand" && s->parts[0].notes.size() == 10);
                expect (s->parts[0].name == "Piano (canal 1)", s->parts[0].name);
                expect (s->parts[1].drums && s->parts[1].preset.isEmpty() && s->parts[1].name == "Piano (canal 10)", s->parts[1].name);
                expectEquals (s->player, 0);
                expect (! playableParts (*s, Mode::pads).empty() && ! playableParts (*s, Mode::keys).empty());
                const auto ch = buildChart (*s, Mode::keys, Difficulty::hard, -1, { 48, 72 });
                expectEquals ((int) ch.notes.size(), 10);
                expectWithinAbsoluteError (ch.notes[1].t, 0.5, 1e-9);
                expectEquals ((int) ch.acc.size(), 1);   // a bateria vai para a banda
            }
        }

        beginTest (L"MIDI: arquivo, SMPTE e lixo");
        {
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("bb-practice", ".mid");
            const auto data = writeMidi (480);
            expect (file.replaceWithData (data.data(), data.size()));
            juce::String err;
            const auto s = songFromMidi (file, err);
            expect (s.has_value() && s->parts.size() == 2, err);
            file.deleteFile();

            const auto smpte = writeMidi ((int) 0xE728);   // -25 fps, 40 ticks
            juce::MemoryInputStream in1 (smpte.data(), smpte.size(), false);
            expect (! songFromMidiStream (in1, "x.mid", err).has_value() && err.containsIgnoreCase ("SMPTE"), err);

            const std::vector<unsigned char> junk { 'n', 'a', 'o', 'e', 'M', 'I', 'D', 'I' };
            juce::MemoryInputStream in2 (junk.data(), junk.size(), false);
            expect (! songFromMidiStream (in2, "x.mid", err).has_value() && err.isNotEmpty());
            expect (! songFromMidi (juce::File ("C:/nao/existe.mid"), err).has_value());
        }

        beginTest (L"MIDI malformado: andamento, compasso e limites");
        {
            auto build = [] (int tempoMicros, int num, double lastTick, int extraNotes)
            {
                juce::MidiMessageSequence seq;
                seq.addEvent (juce::MidiMessage::tempoMetaEvent (tempoMicros), 0);
                seq.addEvent (juce::MidiMessage::timeSignatureMetaEvent (num, 4), 0);
                seq.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
                seq.addEvent (juce::MidiMessage::noteOff (1, 60), 480);
                for (int i = 0; i < extraNotes; ++i)
                {
                    seq.addEvent (juce::MidiMessage::noteOn (1, 62, (juce::uint8) 100), 10.0 + i);
                    seq.addEvent (juce::MidiMessage::noteOff (1, 62), 10.5 + i);
                }
                if (lastTick > 0)
                {
                    seq.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), lastTick);
                    seq.addEvent (juce::MidiMessage::noteOff (1, 64), lastTick + 480);
                }
                seq.updateMatchedPairs();
                juce::MidiFile mf;
                mf.setTicksPerQuarterNote (480);
                mf.addTrack (seq);
                juce::MemoryOutputStream out;
                mf.writeTo (out);
                return juce::MemoryBlock (out.getData(), out.getDataSize());
            };
            auto import = [] (const juce::MemoryBlock& d, juce::String& err)
            {
                juce::MemoryInputStream in (d.getData(), d.getSize(), false);
                return songFromMidiStream (in, "x.mid", err);
            };
            juce::String err;
            {
                const auto s = import (build (0, 0, 0, 0), err);   // andamento 0 e compasso 0
                expect (s.has_value(), "tempo 0 não pode derrubar: " + err);
                if (s)
                {
                    expect (s->meter >= 1 && s->meter <= 16, "compasso preso em 1..16");
                    for (const auto& t : s->tempo)
                        expect (std::isfinite (t.bpm) && t.bpm >= 20.0 && t.bpm <= 400.0, "bpm preso em 20..400");
                    const auto ch = buildChart (*s, Mode::keys, Difficulty::easy, -1, { 48, 72 });
                    expect (std::isfinite (ch.lengthSec) && ch.lengthSec < 3600.0);
                }
            }
            {
                const auto s = import (build (1, 16, 0, 0), err);   // 60000000 bpm
                expect (s.has_value() && s->tempo[0].bpm == 400.0, "bpm limitado a 400");
            }
            {
                const auto s = import (build (500000, 4, 480.0 * 200000, 0), err);   // 200 mil tempos
                expect (! s.has_value() && err.isNotEmpty(), "música longa demais é recusada");
            }
            {
                const auto s = import (build (500000, 4, 480.0 * 8000, 0), err);   // 8000 tempos a 120 bpm = ~67 min
                expect (s.has_value(), err);
            }
            {
                const auto s = import (build (500000, 4, 480.0 * 20000, 0), err);   // 20000 tempos = 2,8 h
                expect (! s.has_value() && err.isNotEmpty(), "mais de 2 h é recusado");
            }
            {
                juce::MidiMessageSequence seq;
                for (int i = 0; i < (int) maxTempoEvents + 5; ++i)
                    seq.addEvent (juce::MidiMessage::tempoMetaEvent (500000), (double) i);
                seq.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
                seq.addEvent (juce::MidiMessage::noteOff (1, 60), 480);
                juce::MidiFile mf;
                mf.setTicksPerQuarterNote (480);
                mf.addTrack (seq);
                juce::MemoryOutputStream out;
                mf.writeTo (out);
                juce::MemoryBlock d (out.getData(), out.getDataSize());
                const auto s = import (d, err);
                expect (! s.has_value() && err.isNotEmpty(), "eventos de andamento demais é recusado");
            }
            {
                const auto s = import (build (500000, 4, 0, (int) maxSongNotes + 10), err);
                expect (! s.has_value() && err.isNotEmpty(), "notas demais é recusado");
            }
        }
    }

private:
    static const Song* findSong (const std::vector<Song>& songs, const juce::String& id)
    {
        for (const auto& s : songs)
            if (s.id == id)
                return &s;
        return nullptr;
    }

    std::vector<Song> loadSongs()
    {
        std::vector<Song> out;
        const juce::File dir (BACKBEAT_SONGS_DIR);
        const auto index = juce::JSON::parse (dir.getChildFile ("index.json"));
        if (auto* arr = index.getArray())
            for (const auto& e : *arr)
            {
                auto s = songFromJson (juce::JSON::parse (dir.getChildFile (e["file"].toString())));
                if (s)
                    out.push_back (std::move (*s));
                else
                    expect (false, "não leu " + e["file"].toString());
            }
        return out;
    }

    // Espelha writeMidi() do test-charts.js: 3/4, 120 bpm, piano com running status + canal 10.
    static std::vector<unsigned char> writeMidi (int division)
    {
        std::vector<unsigned char> ev;
        auto vlq = [&] (unsigned v)
        {
            std::vector<unsigned char> b { (unsigned char) (v & 0x7f) };
            while ((v >>= 7) != 0)
                b.insert (b.begin(), (unsigned char) ((v & 0x7f) | 0x80));
            ev.insert (ev.end(), b.begin(), b.end());
        };
        auto put = [&] (std::initializer_list<int> bytes) { for (int b : bytes) ev.push_back ((unsigned char) b); };

        vlq (0); put ({ 0xff, 0x03, 5, 'P', 'i', 'a', 'n', 'o' });
        vlq (0); put ({ 0xff, 0x51, 3, 0x07, 0xa1, 0x20 });
        vlq (0); put ({ 0xff, 0x58, 4, 3, 2, 24, 8 });
        vlq (0); put ({ 0xc0, 0 });
        const int notes[] = { 60, 62, 64, 65, 67, 69, 71, 72, 74, 76 };
        for (int i = 0; i < 10; ++i)
        {
            vlq (0); put ({ 0x90, notes[i], 100 });
            vlq (480); put ({ notes[i], 0 });   // running status, note-on vel 0 = off
        }
        vlq (0); put ({ 0x99, 36, 110 });
        vlq (240); put ({ 0x89, 36, 0 });
        vlq (0); put ({ 0xff, 0x2f, 0 });

        std::vector<unsigned char> out { 'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, (unsigned char) (division >> 8), (unsigned char) (division & 0xff) };
        out.insert (out.end(), { 'M', 'T', 'r', 'k', 0, 0, (unsigned char) (ev.size() >> 8), (unsigned char) (ev.size() & 0xff) });
        out.insert (out.end(), ev.begin(), ev.end());
        return out;
    }
};

static PracticeChartTests practiceChartTests;

} // namespace bb::testing
