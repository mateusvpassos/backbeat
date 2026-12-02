#pragma once

// Textos e atalhos puros da tela Looper (sem componentes; testado em tests/ShellModelTests.cpp).

#include <juce_core/juce_core.h>

#include "looper/LooperMath.h"

namespace bb::looper
{
enum class LoopState;
}

namespace bb::lm
{

// "1,23 s" (vírgula decimal, 2 casas).
juce::String formatSeconds (double seconds);
// "Sem loop" (mestre 0) ou "2 compassos · 4,00 s" (compassos só quando o tamanho é um número inteiro deles).
juce::String loopSizeText (looper::Pos master, double sampleRate, double bpm, int beatsPerBar);
// "Livre", "1 compasso", "2 compassos"...
juce::String barsText (int bars);
// "", "1 camada", "2 camadas".
juce::String layersText (int layers);
// Texto de estado do cartão: "Gravando · 1,23 s", "Overdub · 0,80 s", "Esperando som… toque", "Contagem… 3",
// "Armado" ou "" (vazio/tocando). countBeats = tempos que faltam da contagem (> 0 só no 1º loop).
juce::String loopStateCaption (looper::LoopState, bool waitingForSound, bool countingIn, double elapsedSeconds, int countBeats);
// Tamanho do aparar: "1 compasso · 2,00 s".
juce::String trimText (looper::Pos length, double sampleRate);

// Teclas 1..9 -> loop 0..8; -1 para as outras (ignora teclas com o bit 0x10000 do JUCE).
int loopIndexForKey (int keyCode);

// Armado, gravando ou em overdub (o loop ocupa a gravação).
bool isBusy (looper::LoopState);

// Rótulos 1×/2×/4×/8×.
juce::String multText (int mult);

} // namespace bb::lm
