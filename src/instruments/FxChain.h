#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <vector>

namespace bb::inst
{

// Efeitos do Sons Backbeat (como o Overtone): envio de reverb (reverb × 0,9) e delay de colcheia pontuada
// (60/bpm × 0,75 s, máx. 2 s) com realimentação min(0,75, delay × 0,8) por um passa-baixa de 3200 Hz, envio
// delay × 0,7. Sinal seco + efeitos. prepare() aloca; process() não.
class FxChain
{
public:
    static constexpr int maxChunk = 256;

    void prepare (double sampleRate);
    void reset();

    void setTargets (float reverbKnob, float delayKnob, double bpm) noexcept;

    // mono (até maxChunk amostras) → left/right (sobrescreve)
    void process (const float* mono, float* left, float* right, int numSamples) noexcept;

private:
    double sr = 48000.0;
    juce::Reverb reverb;
    std::vector<float> delayLine;
    int writePos = 0;

    float revSend = 0, revTarget = 0, delSend = 0, delTarget = 0, feedback = 0, fbTarget = 0;
    float delaySamples = 0, delayTarget = 0;
    float paramCoef = 0, timeCoef = 0;
    bool snapParams = true;

    // passa-baixa 3200 Hz (Q 1 dB) na volta do delay
    float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

    float revL[maxChunk] {}, revR[maxChunk] {};
};

} // namespace bb::inst
