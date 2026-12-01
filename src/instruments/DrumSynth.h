#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <cstdint>

namespace bb::inst
{

// As 23 peças da Bateria Backbeat (DRUM_LIB do Overtone), na ordem do Overtone; o índice é o id numérico.
struct DrumInfo
{
    const char* id;
    const wchar_t* name;    // português, como o Overtone
    const wchar_t* group;
    int gmNote;             // nota GM da spec (ghost = 38, como a caixa)
    int fallback;           // DRUM_FALLBACK: índice da peça sintetizada que a substitui (-1 = a própria)
    float fallbackGain;     // ghost → caixa × 0,45
};

constexpr int numDrums = 23;
constexpr int drumKick = 0, drumSnare = 1, drumHat = 2, drumOpenHat = 3, drumGhost = 10, drumPedalHat = 11;

const std::array<DrumInfo, numDrums>& drumTable();
int drumIndexFor (const juce::String& id);   // -1 se não existe

// Filtro biquad RBJ (como o BiquadFilterNode: Q do passa-alto/baixa em dB, do passa-faixa linear).
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

    void highpass (double sr, double freq, double qDb) noexcept;
    void lowpass (double sr, double freq, double qDb) noexcept;
    void bandpass (double sr, double freq, double q) noexcept;
    void reset() noexcept { z1 = z2 = 0; }

    float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

private:
    void set (double a0, double nb0, double nb1, double nb2, double na1, double na2) noexcept;
};

struct DrumLayer;   // receita (DrumSynth.cpp)

// Uma peça sintetizada (receitas Eletrônico e 808 do Overtone). Sem alocação: start() só calcula
// coeficientes. Saída mono somada no buffer.
class DrumSynthVoice
{
public:
    void prepare (double sampleRate) noexcept { sr = sampleRate; active = false; }

    // drum = índice base (0..7: kick, snare, hat, openhat, clap, tom, cowbell, crash); a escolha do fallback é de quem chama.
    void start (bool kit808, int drum, float gain, std::uint32_t noiseSeed) noexcept;
    void render (float* out, int numSamples) noexcept;
    bool isActive() const noexcept { return active; }
    void kill() noexcept { active = false; }

private:
    static constexpr int maxLayers = 3;
    static constexpr int maxOsc = 6;

    struct LayerState
    {
        std::array<double, maxOsc> phase {};
        Biquad f1, f2;
        float env = 0, envCoef = 1;
        int age = 0, length = 0, sweepSamples = 0;
    };

    float noise() noexcept
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return (float) (std::int32_t) rng * (1.0f / 2147483648.0f);
    }

    double sr = 48000.0;
    bool active = false;
    float gain = 1;
    std::uint32_t rng = 1;
    int numLayers = 0;
    const DrumLayer* layers[maxLayers] {};
    std::array<LayerState, maxLayers> state {};
};

} // namespace bb::inst
