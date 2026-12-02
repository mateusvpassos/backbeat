#pragma once

// Julgamento e placar do modo Praticar (porte fiel das regras do Game do Rubato, game.js). Puro: sem relógio
// nem áudio; quem chama passa o tempo da música em segundos (já com a calibração aplicada).

#include "practice/Chart.h"
#include "practice/TempoMap.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace bb::practice
{

enum class Grade { perfect, great, good, miss, wrong };

struct GameOptions
{
    Difficulty diff = Difficulty::easy;
    double speed = 1;
    bool wait = false, canFail = false, practice = false;
};

// errorMs = (toque - nota) / velocidade, em ms reais (negativo = cedo). noteIndex = índice em Chart::notes (-1 = errada).
// hold = pontos de nota longa segurada (grade = a da batida da nota, errorMs 0).
struct HitResult { Grade grade = Grade::miss; int noteIndex = -1; double errorMs = 0; int points = 0; bool hold = false; };

// Estrelas a partir da precisão (0..1): quantos limiares 40/55/70/85/95% foram atingidos; falhou = 0.
int starsFor (double accuracy, bool failed);

class Game
{
public:
    // tempo = mapa de tempo da música (converte "16 tempos do Rubato" em segundos); sem ele, 120 bpm.
    Game (const Chart&, const GameOptions&, const TempoMap* tempo = nullptr);

    // Nota pendente mais próxima na pista dentro de 130 ms x velocidade (x1,4 no Rubato); senão errada.
    // nullopt só se a partida já terminou.
    std::optional<HitResult> press (int lane, int velocity, double songSec);
    void release (int lane, double songSec);
    // Notas perdidas, pontos de notas longas, drenagem do Rubato, fim da partida.
    std::vector<HitResult> advance (double songSec);
    bool activateRubato (double songSec);   // medidor >= 0,5, fora do treino

    // Esperar nota: tempo da próxima nota pendente (o relógio deve parar ali até o acorde completar); -1 se não há.
    double waitPoint() const;

    int score() const { return (int) std::lround (scoreValue); }
    int combo() const { return comboCount; }
    int maxCombo() const { return bestCombo; }
    int multiplier() const;
    double energy() const { return std::max (0.0, energyValue); }
    double rubatoMeter() const { return meter; }
    bool rubatoActive (double songSec) const;
    bool failed() const { return didFail; }
    bool finished() const { return didFail || didEnd; }

    struct Summary
    {
        int score = 0, perfect = 0, great = 0, good = 0, miss = 0, wrong = 0, total = 0, maxCombo = 0, stars = 0;
        double accuracy = 0, meanErrorMs = 0;
        bool fullCombo = false, failed = false, practice = false;
        std::vector<double> errorsMs;
    };
    Summary summary() const;

private:
    enum class State { pending, hit, missed };
    struct Held { int note; double last; Grade grade; };

    double windowMs (int grade) const;   // 0 perfeito, 1 ótimo, 2 bom (x1,4 no Rubato)
    int firstPending() const;
    bool waiting (double songSec) const;
    HitResult registerHit (int idx, Grade, double errMs);
    void registerMiss (int idx);
    void registerWrong();
    void judged (int idx);
    double bpmAtSec (double sec) const;
    double drain (double from, double to) const;
    void checkFail();

    Chart chart;
    GameOptions opt;
    TempoMap tempoMap;
    std::vector<State> state;
    std::map<int, std::vector<int>> byLane;
    std::map<int, Held> held;
    std::map<int, int> phraseLeft;
    std::set<int> phraseFail;

    double scoreValue = 0, energyValue = 0.5, meter = 0, lastT = 0;
    bool haveLastT = false, active = false, didFail = false, didEnd = false;
    int comboCount = 0, bestCombo = 0, missIdx = 0;
    int nPerfect = 0, nGreat = 0, nGood = 0, nMiss = 0, nWrong = 0;
    std::vector<double> errors;
};

} // namespace bb::practice
