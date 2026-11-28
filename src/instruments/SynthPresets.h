#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace bb::inst
{

// Oscilador de um som: onda, ganho, razão sobre a frequência da nota e desafinação em cents.
struct Osc
{
    enum Wave { sine, tri, square, saw } wave;
    float gain, ratio = 1, detuneCents = 0;
};

// Receita de um som do Overtone (renderer/audio.js, PRESETS). filterQ é a ressonância do biquad do
// WebAudio (em dB para o passa-baixa). filterEnvA/D = 0 usam os padrões do Overtone (0,004 e 0,3 s).
struct Preset
{
    juce::String id, name, category;
    std::vector<Osc> osc;
    float fmRatio = 0, fmIndex = 0, fmDecay = 0;
    float filterHz, filterQ, filterEnv = 0, filterEnvA = 0, filterEnvD = 0;
    float a, d, s, r;
    float vib = 0;
    juce::String sample; /* "" = sintetizado */
    float sampleGain = 0, sampleAttack = 0, sampleRelease = 0, sampleLpf = 0;
    int sampleShift = 0;
    bool sampleLoop = false;
};

const std::vector<Preset>& presets();            // 27, na ordem/categorias do Overtone
const Preset* findPreset (const juce::String& id);

// Som sintetizado que toca no lugar de um gravado sem amostras (baixo elétrico → "bass", outros → "piano");
// sintetizado (ou fora da tabela) devolve ele mesmo. Não aloca depois da primeira chamada.
const Preset& synthFallback (const Preset&);

} // namespace bb::inst
