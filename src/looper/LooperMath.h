#pragma once

// Matemática pura do looper (posições em amostras). `nextBoundary` e `phase` servem à thread de áudio
// (noexcept, sem alocação); as funções de buffer rodam na thread de mensagens e podem alocar.

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstdint>
#include <vector>

namespace bb::looper
{

using Pos = std::int64_t;

// Próxima volta a partir de `after`: anchor + ceil((after - anchor) / length) * length; after <= anchor → anchor.
Pos nextBoundary (Pos after, Pos anchor, Pos length) noexcept;
// Posição dentro da volta, sempre em [0, length).
Pos phase (Pos t, Pos anchor, Pos length) noexcept;

// Tamanho do primeiro loop ao fechar. Sincronizado: múltiplo de compasso (arredondado, mín. 1); livre: mín. 0,25 s.
Pos closeFirstLength (Pos recorded, bool sync, double bpm, int beatsPerBar, double sampleRate);
// Tamanho do loop ao aparar. Sincronizado: múltiplo de tempo (mín. 1); livre: mín. 0,1 s. O teto (loop mestre) é do chamador.
// Nas duas: BPM <= 0 cai no tamanho livre; taxa <= 0 devolve o tamanho pedido (mín. 1 amostra).
Pos snapTrimLength (Pos len, bool sync, double bpm, double sampleRate);

// Soma `take` circularmente em `layer` (tamanho = loop), começando em `startOffset` (mod tamanho). Take mono vale
// para todos os canais. Com `fade`: rampa de min(256, n/4) amostras em cada ponta do take.
void wrapLayer (juce::AudioBuffer<float>& layer, const juce::AudioBuffer<float>& take, Pos startOffset, bool fade);
// Recorte circular de `length` amostras a partir de `start`.
juce::AudioBuffer<float> rotateCrop (const juce::AudioBuffer<float>& src, Pos start, Pos length);
// Zera `out` e soma as camadas (menos canais que `out` → repete o último; limita ao menor tamanho).
void remix (juce::AudioBuffer<float>& out, const std::vector<const juce::AudioBuffer<float>*>& layers);

// Índice da primeira amostra com |x| >= limiar em qualquer canal; -1 se nenhuma.
int firstAbove (const float* const* ch, int numCh, int n, float thresholdLinear) noexcept;
float dbToLinear (float db) noexcept;

} // namespace bb::looper
