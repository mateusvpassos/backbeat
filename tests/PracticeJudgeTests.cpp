#include <juce_core/juce_core.h>

#include "practice/Judge.h"

#include <cmath>

namespace bb::testing
{

using namespace bb::practice;

class PracticeJudgeTests final : public juce::UnitTest
{
public:
    PracticeJudgeTests() : juce::UnitTest ("PracticeJudge", "Backbeat") {}

    static ChartNote note (double t, int lane = 0, double d = 0, int phrase = 0, bool gold = false, bool accent = false)
    {
        ChartNote n;
        n.t = t;
        n.d = d;
        n.lane = lane;
        n.n = lane;
        n.v = 100;
        n.hold = d > 0;
        n.phrase = phrase;
        n.gold = gold;
        n.accent = accent;
        return n;
    }

    static Chart chartOf (std::vector<ChartNote> notes, double length = 100)
    {
        Chart c;
        c.notes = std::move (notes);
        c.lengthSec = length;
        return c;
    }

    // n notas na pista 0, uma por segundo a partir de 1 s
    static Chart line (int n)
    {
        std::vector<ChartNote> v;
        for (int i = 0; i < n; ++i)
            v.push_back (note (1.0 + i));
        return chartOf (v);
    }

    void runTest() override
    {
        beginTest (L"janelas de julgamento");
        {
            auto grade = [&] (double errMs, double speed = 1.0)
            {
                GameOptions o;
                o.speed = speed;
                Game g (line (1), o);
                return g.press (0, 100, 1.0 + errMs / 1000.0 * speed)->grade;
            };
            expect (grade (39) == Grade::perfect);
            expect (grade (-39) == Grade::perfect);
            expect (grade (79) == Grade::great);
            expect (grade (129) == Grade::good);
            expect (grade (131) == Grade::wrong);
            // erro = tempo da música / velocidade: a 50% o erro real é o dobro do da música (regra do Rubato)
            expect (grade (35, 0.5) == Grade::perfect);
            expect (grade (70, 0.5) == Grade::great);
            expect (grade (129, 0.5) == Grade::good);
            expect (grade (131, 0.5) == Grade::wrong);

            GameOptions o;
            o.speed = 0.5;
            Game g (line (1), o);
            const auto r = g.press (0, 100, 1.035);
            expectWithinAbsoluteError (r->errorMs, 70.0, 1e-6);
            expect (r->grade == Grade::great && r->points == 70);
        }

        beginTest (L"nota mais próxima, errada e pista sem nota");
        {
            Game g (chartOf ({ note (1.0), note (1.1) }), {});
            const auto r = g.press (0, 100, 1.09);
            expect (r->noteIndex == 1 && r->grade == Grade::perfect);
            expect (g.press (3, 100, 1.0)->grade == Grade::wrong);
            expect (g.press (0, 100, 1.0)->noteIndex == 0);
            expect (g.press (0, 100, 1.0)->grade == Grade::wrong, "sem pendente");
            expectEquals (g.summary().wrong, 2);
        }

        beginTest (L"multiplicador e pontos");
        {
            Game g (line (40), {});
            for (int i = 0; i < 9; ++i)
                g.press (0, 100, 1.0 + i);
            expectEquals (g.combo(), 9);
            expectEquals (g.multiplier(), 1);
            g.press (0, 100, 10.0);
            expectEquals (g.multiplier(), 2);
            expectEquals (g.score(), 9 * 100 + 200);
            for (int i = 10; i < 30; ++i)
                g.press (0, 100, 1.0 + i);
            expectEquals (g.multiplier(), 4);
            for (int i = 30; i < 40; ++i)
                g.press (0, 100, 1.0 + i);
            expectEquals (g.multiplier(), 4, "teto");
            expectEquals (g.maxCombo(), 40);
            const auto miss = g.advance (500);
            expect (miss.empty());
        }

        beginTest (L"nota perdida zera o combo e custa energia");
        {
            Game g (line (3), {});
            g.press (0, 100, 1.0);
            expectEquals (g.combo(), 1);
            const auto out = g.advance (2.2);   // nota de 2,0 passou da janela de 130 ms
            expectEquals ((int) out.size(), 1);
            expect (out[0].grade == Grade::miss && out[0].noteIndex == 1);
            expectEquals (g.combo(), 0);
            expectWithinAbsoluteError (g.energy(), 0.5 + 0.03 - 0.07, 1e-9);
            expect (g.advance (2.3).empty(), "não perde duas vezes");
        }

        beginTest (L"nota longa segurada soma 60 por segundo x mult");
        {
            Game g (chartOf ({ note (1.0, 0, 1.0) }), {});
            g.press (0, 100, 1.0);
            expectEquals (g.score(), 100);
            const auto out = g.advance (2.0);
            expectEquals (g.score(), 100 + 60);
            expect (! out.empty() && out[0].hold && out[0].points == 60);
            g.advance (3.0);
            expectEquals (g.score(), 160, "depois do fim não soma");

            Game h (chartOf ({ note (1.0, 0, 1.0) }), {});
            h.press (0, 100, 1.0);
            h.advance (1.5);
            h.release (0, 1.5);
            h.advance (2.5);
            expectEquals (h.score(), 100 + 30, "soltou na metade");
        }

        beginTest (L"frase dourada enche o medidor; Rubato");
        {
            std::vector<ChartNote> v;
            for (int i = 0; i < 4; ++i) v.push_back (note (1.0 + i, 0, 0, 1, true));
            for (int i = 0; i < 4; ++i) v.push_back (note (10.0 + i, 0, 0, 4, true));
            for (int i = 0; i < 4; ++i) v.push_back (note (20.0 + i, 0, 0, 7, false));
            const TempoMap tm ({ { 0, 120 } });
            Game g (chartOf (v), {}, &tm);
            for (int i = 0; i < 3; ++i) g.press (0, 100, 1.0 + i);
            expectWithinAbsoluteError (g.rubatoMeter(), 0.0, 1e-9);
            g.press (0, 100, 4.0);
            expectWithinAbsoluteError (g.rubatoMeter(), 0.25, 1e-9);
            expect (! g.activateRubato (5.0), "precisa de 0,5");
            for (int i = 0; i < 4; ++i) g.press (0, 100, 10.0 + i);
            expectWithinAbsoluteError (g.rubatoMeter(), 0.5, 1e-9);
            for (int i = 0; i < 4; ++i) g.press (0, 100, 20.0 + i);   // frase comum: nada
            expectWithinAbsoluteError (g.rubatoMeter(), 0.5, 1e-9);

            g.advance (30.0);
            expect (g.activateRubato (30.0));
            expect (! g.activateRubato (30.0), "já ativo");
            expectEquals (g.multiplier(), 4);   // combo 12: 2 x 2 do Rubato
        }

        beginTest (L"Rubato: 16 tempos, janelas 1,4x, 2x pontos");
        {
            std::vector<ChartNote> v;
            for (int i = 0; i < 8; ++i) v.push_back (note (1.0 + i, 0, 0, i < 4 ? 1 : 4, true));
            v.push_back (note (30.0));
            v.push_back (note (50.0));
            const TempoMap tm ({ { 0, 120 } });
            Game g (chartOf (v), {}, &tm);
            for (int i = 0; i < 8; ++i) g.press (0, 100, 1.0 + i);
            expectWithinAbsoluteError (g.rubatoMeter(), 0.5, 1e-9);
            g.advance (10.0);
            expect (g.activateRubato (10.0));
            expect (g.rubatoActive (10.0));
            // medidor 0,5 a 120 bpm = 8 tempos = 4 s
            expect (g.rubatoActive (13.9));
            expect (! g.rubatoActive (14.1));
            g.advance (12.0);
            expectWithinAbsoluteError (g.rubatoMeter(), 0.5 - 2.0 * 2.0 / 16.0, 1e-9);
            g.advance (14.5);
            expectWithinAbsoluteError (g.rubatoMeter(), 0.0, 1e-9);
            expect (! g.rubatoActive (14.5));

            // janela 1,4x: 50 ms é Ótimo normal, Perfeito no Rubato (limite 56 ms)
            std::vector<ChartNote> w;
            for (int i = 0; i < 8; ++i) w.push_back (note (1.0 + i, 0, 0, i < 4 ? 1 : 4, true));
            w.push_back (note (30.0));
            Game b (chartOf (w), {}, &tm);
            for (int i = 0; i < 8; ++i) b.press (0, 100, 1.0 + i);
            expect (b.activateRubato (9.0));
            const int before = b.score();
            const auto r = b.press (0, 100, 30.050);
            expect (r->grade == Grade::perfect, "50 ms é Perfeito no Rubato");
            expectEquals (r->points, 200);   // combo 9: mult 1 x 2
            expectEquals (b.score() - before, 200);
            Game c (chartOf ({ note (1.0) }), {});
            expect (c.press (0, 100, 1.150)->grade == Grade::wrong, "150 ms fora da janela normal");
        }

        beginTest (L"Rubato não existe em treino");
        {
            std::vector<ChartNote> v;
            for (int i = 0; i < 8; ++i) v.push_back (note (1.0 + i, 0, 0, i < 4 ? 1 : 4, true));
            GameOptions o;
            o.practice = true;
            Game g (chartOf (v), o);
            for (int i = 0; i < 8; ++i) g.press (0, 100, 1.0 + i);
            expectWithinAbsoluteError (g.rubatoMeter(), 0.0, 1e-9);
            expect (! g.activateRubato (10.0));
        }

        beginTest (L"frase com erro não enche o medidor");
        {
            std::vector<ChartNote> v;
            for (int i = 0; i < 4; ++i) v.push_back (note (1.0 + i, 0, 0, 1, true));
            Game g (chartOf (v), {});
            g.press (0, 100, 1.0);
            g.press (0, 100, 2.0);
            g.advance (3.5);   // terceira perdida
            g.press (0, 100, 4.0);
            expectWithinAbsoluteError (g.rubatoMeter(), 0.0, 1e-9);
        }

        beginTest (L"energia por dificuldade e falha");
        {
            auto make = [&] (Difficulty d, bool canFail)
            {
                GameOptions o;
                o.diff = d;
                o.canFail = canFail;
                return Game (line (20), o);
            };
            auto easy = make (Difficulty::easy, false);
            easy.press (0, 100, 1.0);
            expectWithinAbsoluteError (easy.energy(), 0.53, 1e-9);
            easy.press (0, 100, 2.07);   // Ótimo (70 ms): +0,02
            expectWithinAbsoluteError (easy.energy(), 0.55, 1e-9);
            easy.press (5, 100, 3.0);
            expectWithinAbsoluteError (easy.energy(), 0.55, 1e-9);
            expectEquals (easy.combo(), 2, "errada não zera no Fácil");

            for (auto d : { Difficulty::hard, Difficulty::expert })
            {
                auto g = make (d, false);
                g.press (0, 100, 1.0);
                g.press (5, 100, 3.0);
                expectWithinAbsoluteError (g.energy(), 0.5 + 0.03 - 0.03, 1e-9);
                expectEquals (g.combo(), 0);
            }

            auto f = make (Difficulty::easy, true);
            expect (f.advance (1.5).size() == 1);   // 1 perdida: 0,43
            for (int t = 3; t <= 8; ++t)
                f.advance (t + 0.2);
            expect (f.failed() && f.finished());
            expect (f.summary().failed && f.summary().stars == 0);
            expect (! f.press (0, 100, 9.0).has_value());

            auto nf = make (Difficulty::easy, false);
            for (int t = 2; t <= 20; ++t)
                nf.advance (t + 0.2);
            expect (! nf.failed());
            expectWithinAbsoluteError (nf.energy(), 0.0, 1e-9);

            GameOptions pr;
            pr.canFail = true;
            pr.practice = true;
            Game p (line (20), pr);
            for (int t = 2; t <= 20; ++t)
                p.advance (t + 0.2);
            expect (! p.failed(), "treino não falha");
        }

        beginTest (L"Mestre: acentuada com força baixa vira Bom");
        {
            GameOptions o;
            o.diff = Difficulty::expert;
            Game g (chartOf ({ note (1.0, 0, 0, 0, false, true), note (2.0, 0, 0, 0, false, true) }), o);
            const auto soft = g.press (0, 80, 1.0);
            expect (soft->grade == Grade::good && soft->points == 40);
            const auto firm = g.press (0, 90, 2.0);
            expect (firm->grade == Grade::perfect);
        }

        beginTest (L"esperar nota");
        {
            GameOptions o;
            o.wait = true;
            Game g (chartOf ({ note (1.0, 0), note (1.0, 2), note (1.0, 4), note (3.0, 0) }), o);
            expectWithinAbsoluteError (g.waitPoint(), 1.0, 1e-9);
            expect (g.advance (5.0).empty(), "não perde nota esperando");
            g.press (2, 100, 1.0);
            expectWithinAbsoluteError (g.waitPoint(), 1.0, 1e-9);
            expect (g.press (7, 100, 1.0)->grade == Grade::wrong);
            expectEquals (g.combo(), 1, "errada não pune ao esperar");
            expectWithinAbsoluteError (g.energy(), 0.53, 1e-9);
            expect (g.press (4, 100, 1.0)->grade == Grade::perfect);
            expectWithinAbsoluteError (g.waitPoint(), 1.0, 1e-9);
            const auto last = g.press (0, 100, 1.0);
            expect (last->grade == Grade::perfect && last->errorMs == 0);
            expectWithinAbsoluteError (g.waitPoint(), 3.0, 1e-9);
            g.press (0, 100, 3.0);
            expect (g.waitPoint() < 0);

            Game off (line (2), {});
            expect (off.waitPoint() < 0);
        }

        beginTest (L"precisão e estrelas");
        {
            expectEquals (starsFor (0.39, false), 0);
            expectEquals (starsFor (0.40, false), 1);
            expectEquals (starsFor (0.55, false), 2);
            expectEquals (starsFor (0.70, false), 3);
            expectEquals (starsFor (0.85, false), 4);
            expectEquals (starsFor (0.95, false), 5);
            expectEquals (starsFor (1.0, true), 0);

            Game g (line (4), {});
            g.press (0, 100, 1.0);    // 100
            g.press (0, 100, 2.07);   // 70
            g.press (0, 100, 3.12);   // 40
            g.advance (4.5);          // perdida
            const auto s = g.summary();
            expectEquals (s.perfect, 1);
            expectEquals (s.great, 1);
            expectEquals (s.good, 1);
            expectEquals (s.miss, 1);
            expectEquals (s.total, 4);
            expectWithinAbsoluteError (s.accuracy, 210.0 / 400.0, 1e-9);
            expectEquals (s.stars, 1);
            expect (! s.fullCombo && ! s.failed && ! s.practice);
            expectEquals ((int) s.errorsMs.size(), 3);
            expectWithinAbsoluteError (s.meanErrorMs, (0 + 70 + 120) / 3.0, 1e-6);
            expectEquals (s.maxCombo, 3);

            Game fc (line (2), {});
            fc.press (0, 100, 1.0);
            fc.press (0, 100, 2.0);
            expect (fc.summary().fullCombo && fc.summary().stars == 5);
        }

        beginTest (L"fim da partida");
        {
            Game g (chartOf ({ note (1.0) }, 5.0), {});
            g.advance (3.0);
            expect (! g.finished());
            g.advance (5.0);
            expect (g.finished() && ! g.failed());
        }
    }
};

static PracticeJudgeTests practiceJudgeTests;

} // namespace bb::testing
