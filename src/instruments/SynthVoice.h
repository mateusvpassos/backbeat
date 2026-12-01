#pragma once

#include "instruments/SampleLibrary.h"
#include "instruments/SynthPresets.h"

#include <array>
#include <cstdint>

namespace bb::inst
{

// Valores do bloco (vindos dos knobs e do MIDI) que todas as vozes leem ao renderizar.
struct VoiceControls
{
    float cutoffMul = 1;          // 2^((cutoff − 0,5) × 5)
    float qAddDb = 2.4f;          // reso × 16
    const float* pitch = nullptr; // por amostra: 2^((bend + vibrato) / 1200)
};

// Uma voz do Sons Backbeat (thread de áudio, sem alocação): osciladores com FM opcional (ou uma amostra
// reamostrada) → passa-baixa com envelope → ADSR do Overtone. Saída mono somada no buffer.
class SynthVoice
{
public:
    static constexpr int maxOsc = 6;

    void prepare (double sampleRate);

    // ataque × 2^((attack − 0,5) × 7) já aplicado em attackMul. Se a voz ainda soava (roubada), o último
    // valor some em 2 ms para não estalar. Com zone, toca a amostra (som gravado: preset.sample != "") no lugar
    // dos osciladores; a zona precisa viver enquanto a voz soar (ela é da SampleLibrary).
    void start (const Preset&, int note, int velocity, float attackMul, std::uint64_t age, const Zone* zone = nullptr);
    void release (float releaseMul);   // note-off
    void kill();

    void render (float* out, int numSamples, const VoiceControls&);

    bool isActive() const noexcept { return active || declick != 0.0f; }
    bool isSounding() const noexcept { return active; }
    bool isReleased() const noexcept { return stage == Stage::release || stage == Stage::fade; }
    int getNote() const noexcept { return note; }
    std::uint64_t getAge() const noexcept { return age; }

    bool sustained = false;   // note-off chegou com o pedal (CC64) apertado

private:
    enum class Stage { attack, decay, release, fade };

    void updateFilter (float cutoffHz, float qDb);

    double sr = 48000.0;
    const Preset* preset = nullptr;
    bool active = false;
    int note = 0;
    std::uint64_t age = 0;

    float freq = 0, force = 0, peak = 0;
    int numOsc = 0;
    std::array<double, maxOsc> phase {};
    std::array<float, maxOsc> oscFreq {}, oscGain {}, oscDetune {};
    std::array<Osc::Wave, maxOsc> oscWave {};

    // FM: modulador senoidal (Hz somados à frequência das portadoras)
    double modPhase = 0;
    float modFreq = 0, modDepth = 0, modTarget = 0, modCoef = 0;

    // amostra: posição em amostras do arquivo, passo por amostra do dispositivo (antes do pitch bend/vibrato)
    const float* sampleData = nullptr;
    double samplePos = 0, sampleStep = 0, loopStart = 0, loopEnd = 0;
    int sampleLength = 0;
    float sampleGain = 0;
    bool sampleLooping = false;
    bool sampleEnded = false;   // fim da gravação sem loop: segura o último valor e some pelo Stage::fade

    // passa-baixa (biquad RBJ, coeficientes recalculados a cada 16 amostras)
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    int filterCountdown = 0;
    float filterEnvAmount = 0, filterEnvShape = 0, filterEnvAttackInc = 0, filterEnvCoef = 0;
    bool filterEnvRising = false;

    // envelope de amplitude
    Stage stage = Stage::attack;
    float level = 0, attackInc = 0, sustainLevel = 0, decayCoef = 0;
    std::int64_t elapsed = 0, autoStopAt = -1;   // amostras desde o note-on; sustain 0 para sozinho
    float releaseFrom = 0, releaseExp = 1, releaseExpCoef = 1, releaseLin = 1, releaseLinStep = 0, fadeStep = 0;
    std::int64_t releaseHold = 0;   // amostras de decaimento puro antes da rampa final

    float lastOut = 0, declick = 0, declickStep = 0;
};

} // namespace bb::inst
