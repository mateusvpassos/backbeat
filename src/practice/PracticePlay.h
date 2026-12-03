#pragma once

// Peças puras da etapa Jogo do Praticar (testadas): banda a partir do chart, nota do jogador -> pista, calibração
// e assistente de extensão (porte do app.js do Rubato).

#include "engine/PracticeEngine.h"
#include "practice/Chart.h"

#include <optional>
#include <utility>
#include <vector>

namespace bb::practice
{

// Banda pronta para PracticeEngine::load: um instrumento por parte da música que aparece em Chart::acc.
struct BandSetup
{
    std::vector<BandEvent> events;      // ordenados por tempo; no mesmo instante, note-off antes de note-on
    std::vector<juce::String> presets;  // som de cada parte da banda
    std::vector<bool> drums;            // parte de bateria (Bateria Backbeat no kit)
};

// Melodia: liga em t e solta em t + d (no máximo até a próxima vez que a mesma nota liga na parte; mín. 50 ms).
// Bateria: liga em t e solta 50 ms depois (ou antes da próxima batida da mesma peça).
BandSetup bandFor (const Song&, const Chart&);

bool isBlackKey (int note);

// Nota que chegou na faixa do jogador -> pista do chart (-1 = nenhuma). Teclado: a própria nota (o chart já foi
// encaixado na extensão). Pads (padLane do Rubato): no canal dos pads (1..16), nota GM (laneForGmDrum); em outro
// canal, com `keysAsPads`, teclas brancas a partir da mais grave da extensão (keyToPadLane); senão nada.
int playerLane (Mode, int note, int channel, int padChannel, int rangeLow, bool keysAsPads);

// keyToPad do Rubato: índice da tecla branca contando de `rangeLow` (abaixo dela = 0), módulo 8; preta = -1.
int keyToPadLane (int note, int rangeLow);

// pcBase do Rubato: o primeiro Dó a partir da tecla mais grave visível, mais a oitava do PC (Z/X).
int pcKeysBase (int lowNote, int octave);

// Calibração (finishCalib do Rubato): cada toque casa com o clique mais próximo (sem os `leadIn` primeiros) se
// estiver a menos de 300 ms; mediana dos desvios (ms) e metade do intervalo interquartil. ok = 6 toques ou mais.
struct Calibration
{
    bool ok = false;
    int medianMs = 0, spreadMs = 0, taps = 0;
};
Calibration calibrate (const std::vector<double>& clickSec, const std::vector<double>& tapSec, int leadIn = 4);

// Ajuste a gravar a partir do atraso medido: a latência de saída já entra no julgamento, então sai daqui;
// limitado a -150..250 ms.
int offsetFromMeasured (int measuredMs, double outputLatencySec);

// Assistente de extensão: a mais grave e a mais aguda (em qualquer ordem); nullopt com menos de uma oitava.
std::optional<std::pair<int, int>> rangeFromNotes (int first, int second);

} // namespace bb::practice
