#pragma once

// Monta as notas que caem a partir de uma música (porte fiel do buildChart do Rubato, chart.js).

#include "practice/Song.h"

#include <array>
#include <utility>
#include <vector>

namespace bb::practice
{

enum class Mode { keys, pads };
enum class Difficulty { easy, medium, hard, expert };

// t/d em segundos. Teclado: lane = nota MIDI (já ajustada à extensão). Pads: lane = índice 0..7 da pista
// (ordem de padLaneNotes: bumbo, caixa, chimbal, aberto, palmas, tom, cowbell, prato).
// Na banda (Chart::acc): bateria = lane da pista, n = nota GM da pista, d = 0; melodia = lane = n, d = duração.
// `part` = parte de origem na música (só preenchido na banda; dá o preset e se é bateria).
struct ChartNote
{
    double t = 0, d = 0;
    int lane = 0, n = 0, v = 0;
    bool hold = false, accent = false, gold = false;
    int phrase = 0;
    int part = -1;
};

struct Chart
{
    std::vector<ChartNote> notes;
    std::vector<ChartNote> acc;          // banda: o que a parte do jogador não cobre, em ordem de tempo
    int lowNote = 48, highNote = 72;     // teclado visível (oitavas completas dentro da extensão; só no modo teclado)
    std::vector<double> beatLines;       // segundos de cada tempo, do 0 até o fim do último compasso
    std::vector<int> goldPhrases;        // índices (de 4 compassos) das frases douradas
    double lengthSec = 0;                // fim da última nota/banda + 1,5 s
};

// partIndex < 0 = parte padrão (defaultPart). range = extensão do teclado do jogador {baixa, alta}.
Chart buildChart (const Song&, Mode, Difficulty, int partIndex, std::pair<int, int> range);

std::vector<int> playableParts (const Song&, Mode);
int defaultPart (const Song&, Mode);   // -1 = nenhuma

// ceil(notas por segundo do Difícil / 1,3), 1..5 (modo teclado; pads se não houver parte de teclado)
int songLevel (const Song&);

extern const std::array<int, 8> padLaneNotes;   // 36,38,42,46,39,45,56,49
int laneForGmDrum (int note);                   // GM_DRUMS do chart.js -> índice da pista; -1 = ignorado
std::vector<int> padLanesFor (Difficulty);      // pistas de pads da dificuldade (DIFFS[].pads), em ordem

} // namespace bb::practice
