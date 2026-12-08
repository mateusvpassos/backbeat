#pragma once

#include <juce_core/juce_core.h>

#include "timeline/Project.h"

#include <array>
#include <utility>
#include <vector>

namespace bb::play
{

constexpr int numPads = 8;

enum class PadMode { bateria, acordes, funcoes };
// Modo inicial dos pads: Bateria para instrumento de bateria (Bateria Backbeat, SSD5, com perfil), senão Acordes.
PadMode initialPadMode (const tl::Instrument&);
constexpr int minOctave = -3, maxOctave = 3;
constexpr int minTranspose = -11, maxTranspose = 11;

// Acorde do pad (0..7) da escala maior/menor no tom `key` (0..11): [baixo, fundamental, terça, quinta].
// Fundamental = 60 + tom + escala[grau]; terça e quinta diatônicas; baixo = fundamental - 12; pad 7 = grau I uma
// oitava acima.
std::array<int, 4> chordForPad (int pad, int key, bool minor);
juce::String chordName (int pad, int key, bool minor);          // "C", "Dm", "B°", ...
int chordVelocity (int velocity);                                // força máxima 105 nos acordes

// Teclado do PC (mapa do Overtone): A W S E D F T G Y H U J K O L P ; = semitons 0..16; -1 fora do mapa.
// Aceita maiúscula e Ç (a tecla do ; no teclado ABNT2).
int pcKeyToSemitone (juce::juce_wchar key);
constexpr int pcBaseNote = 48;

// Curva de força: 0 suave (exp 0,6), 1 normal (1), 2 firme (1,6), 3 fixa (100). Saída 1..127 para força > 0.
int applyVelocityCurve (int velocity, int curve);
constexpr int defaultVelocity = 100;

// Nota tocada: base + oitava × 12 + transpor, limitada a 0..127.
int playedNote (int base, int octave, int transpose);

// Faixa de teclas da tela (primeira, última): 25/37/49/61 teclas centradas no Dó 60 e deslocadas pela oitava
// (25 = Dó 48..72 na oitava 0); 88 = piano inteiro (21..108).
std::pair<int, int> keyboardRange (int numKeys, int octave);
constexpr std::array<int, 5> keyboardSizes { 25, 37, 49, 61, 88 };

juce::String noteName (int note);

// Pads do teclado MIDI (Master25: 8 pads no canal 10). A primeira batida de cada nota distinta liga essa nota ao
// próximo pad livre (0..7); nota já ligada devolve o pad dela; com os 8 ocupados a nota nova é ignorada (-1).
// learned = notas na ordem dos pads (tocar.padsMidi).
int padForMidiNote (std::vector<int>& learned, int note);
constexpr int padsMidiChannel = 10;
juce::String padsMidiToString (const std::vector<int>&);         // "36,38,42"
std::vector<int> padsMidiFromString (const juce::String&);       // ignora lixo, repetidas e o que passa de 8                                // "C4" (Dó central 60 = C4)

} // namespace bb::play
